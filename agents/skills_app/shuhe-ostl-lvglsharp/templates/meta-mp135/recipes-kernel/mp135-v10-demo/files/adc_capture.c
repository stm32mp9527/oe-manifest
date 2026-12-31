/*
 * adc_capture - zero-copy capture from the MP135 ADC stream ring.
 *
 * Usage:
 *   adc_capture [-d /dev/mp135-adc0] [-c channel] [-r rate_hz]
 *               [-b block_bytes] [-n n_blocks] [-s seconds] out.raw
 *
 * The output is raw little-endian uint16_t samples, in scan order.  A
 * human-readable sidecar (out.raw.txt) records caps/config/stats so the
 * capture can be reproduced and checked later.
 *
 * This reader intentionally does NOT use poll() on /dev/mp135-adc0: the
 * driver sets EPOLLERR permanently after the first hardware gap, which
 * makes poll() return immediately forever and busy-spin a full CPU core.
 * It polls the mmap'd producer head pointer with a short sleep instead.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>

#include "mp135_adc_stream_uapi.h"

static volatile sig_atomic_t stop_req;

static void on_signal(int sig)
{
	(void)sig;
	stop_req = 1;
}

static void install_signals(void)
{
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0; /* interrupt blocking write/usleep */
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
}

static double now_s(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void usage(const char *p)
{
	fprintf(stderr,
		"usage: %s [-d dev] [-c channel] [-r rate_hz] [-b block_bytes]\n"
		"          [-n n_blocks] [-s seconds] out.raw\n", p);
}

static int write_full(int fd, const uint8_t *p, size_t n)
{
	while (n > 0 && !stop_req) {
		ssize_t w = write(fd, p, n);
		if (w > 0) {
			p += w;
			n -= (size_t)w;
			continue;
		}
		if (w == 0)
			return -1;
		if (w < 0 && errno == EINTR) {
			if (stop_req)
				return -1;
			continue;
		}
		if (w < 0 && errno == EAGAIN) {
			struct timespec ts = { 0, 1000000 };
			nanosleep(&ts, NULL);
			continue;
		}
		return -1;
	}
	return stop_req ? -1 : 0;
}

int main(int argc, char **argv)
{
	const char *dev = "/dev/mp135-adc0";
	int channel = -1;
	unsigned int rate = 0, block = 0, n_blocks = 0;
	double seconds = 5.0;
	int opt;

	while ((opt = getopt(argc, argv, "d:c:r:b:n:s:h")) != -1) {
		switch (opt) {
		case 'd': dev = optarg; break;
		case 'c': channel = atoi(optarg); break;
		case 'r': rate = (unsigned int)strtoul(optarg, NULL, 0); break;
		case 'b': block = (unsigned int)strtoul(optarg, NULL, 0); break;
		case 'n': n_blocks = (unsigned int)strtoul(optarg, NULL, 0); break;
		case 's': seconds = atof(optarg); break;
		default: usage(argv[0]); return 2;
		}
	}
	if (optind >= argc) {
		usage(argv[0]);
		return 2;
	}
	const char *out = argv[optind];
	install_signals();

	int fd = open(dev, O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror(dev);
		return 2;
	}

	struct mp135_adc_caps caps;
	memset(&caps, 0, sizeof(caps));
	if (ioctl(fd, MP135_ADC_IOC_GET_CAPS, &caps) < 0) {
		perror("GET_CAPS");
		return 2;
	}

	struct mp135_adc_config cfg;
	memset(&cfg, 0, sizeof(cfg));
	if (ioctl(fd, MP135_ADC_IOC_GET_CONFIG, &cfg) < 0) {
		perror("GET_CONFIG");
		return 2;
	}
	if (channel >= 0) {
		cfg.n_channels = 1;
		cfg.channel[0] = (unsigned int)channel;
		cfg.smp_cycles[0] = 0xff;
	}
	cfg.rate_hz = rate;
	if (block)
		cfg.block_bytes = block;
	if (n_blocks)
		cfg.n_blocks = n_blocks;
	if (ioctl(fd, MP135_ADC_IOC_SET_CONFIG, &cfg) < 0) {
		perror("SET_CONFIG");
		return 2;
	}

	volatile struct mp135_adc_control *ctrl =
		mmap(NULL, MP135_ADC_CTRL_BYTES, PROT_READ | PROT_WRITE,
		     MAP_SHARED, fd, 0);
	if (ctrl == MAP_FAILED) {
		perror("mmap ctrl");
		return 2;
	}
	size_t ring_size = ctrl->ring_size ? (size_t)ctrl->ring_size
					      : (size_t)caps.max_ring_bytes;
	uint8_t *ring = mmap(NULL, ring_size, PROT_READ, MAP_SHARED, fd,
			     MP135_ADC_DATA_OFF);
	if (ring == MAP_FAILED) {
		perror("mmap ring");
		return 2;
	}

	int outfd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (outfd < 0) {
		perror(out);
		return 2;
	}
	struct stat ost;
	int is_fifo = (fstat(outfd, &ost) == 0 && S_ISFIFO(ost.st_mode));

	if (ioctl(fd, MP135_ADC_IOC_RESET_STATS, 0) < 0)
		perror("RESET_STATS");
	if (ioctl(fd, MP135_ADC_IOC_START, 0) < 0) {
		perror("START");
		return 2;
	}

	uint64_t bytes = 0, lost = 0, resync = 0;
	double t0 = now_s(), t1 = t0, last_log = t0;
	uint64_t tail = ctrl->read_offset;

	while (!stop_req && (t1 = now_s()) - t0 < seconds) {
		if (t1 - last_log >= 10.0) {
			last_log = t1;
			fprintf(stderr,
				"adc_capture: %.1fs %.2f MS/s lost=%llu resync=%llu drv_ovr=%llu drv_gaps=%llu\n",
				t1 - t0, bytes / 2.0 / (t1 - t0) / 1e6,
				(unsigned long long)lost,
				(unsigned long long)resync,
				(unsigned long long)ctrl->overruns,
				(unsigned long long)ctrl->gap_events);
		}
		uint64_t head = ctrl->write_offset;
		if (head == tail) {
			struct timespec ts = { 0, 500000 }; /* 0.5 ms */
			nanosleep(&ts, NULL);
			continue;
		}

		if (head - tail > ring_size) {
			uint64_t drop = head - tail - ring_size;
			lost += drop;
			resync++;
			tail = head - ring_size;
		}

		while (tail != head && !stop_req) {
			size_t off = (size_t)(tail % ring_size);
			size_t n = (size_t)(head - tail);
			if (n > ring_size - off)
				n = ring_size - off;
			/* 64 KB chunks keep pipe writes responsive to signals. */
			if (n > (64u << 10))
				n = 64u << 10;
			n &= ~(size_t)1;
			if (!n)
				break;
			if (write_full(outfd, ring + off, n) < 0) {
				if (!stop_req)
					perror("write");
				goto out;
			}
			bytes += n;
			tail += n;
			ctrl->read_offset = tail;
			__sync_synchronize();
		}
	}

out:
	ioctl(fd, MP135_ADC_IOC_STOP, 0);

	struct mp135_adc_stats st;
	memset(&st, 0, sizeof(st));
	ioctl(fd, MP135_ADC_IOC_STATS, &st);
	struct mp135_adc_position pos;
	memset(&pos, 0, sizeof(pos));
	ioctl(fd, MP135_ADC_IOC_GET_POSITION, &pos);

	t1 = now_s();
	double elapsed = t1 - t0;
	double actual = elapsed > 0 ? (bytes / 2) / elapsed : 0.0;
	if (!is_fifo) {
		fsync(outfd);
	}
	close(outfd);

	if (!is_fifo) {
		char side[4096];
		snprintf(side, sizeof(side), "%s.txt", out);
		FILE *s = fopen(side, "w");
		if (s) {
			fprintf(s, "api_version=%u\n", caps.api_version);
			fprintf(s, "sample_clock_hz=%u\n", caps.sample_clock_hz);
			fprintf(s, "max_rate_hz=%u\n", caps.max_rate_hz);
			fprintf(s, "channels=%u\n", cfg.n_channels);
			for (unsigned int i = 0; i < cfg.n_channels; i++)
				fprintf(s, "channel%u=%u smp%u=%u\n", i, cfg.channel[i],
					i, cfg.smp_cycles[i]);
			fprintf(s, "rate_hz=%u\n", cfg.rate_hz);
			fprintf(s, "block_bytes=%u\n", cfg.block_bytes);
			fprintf(s, "n_blocks=%u\n", cfg.n_blocks);
			fprintf(s, "seconds=%.3f\n", elapsed);
			fprintf(s, "bytes=%llu\n", (unsigned long long)bytes);
			fprintf(s, "samples=%llu\n", (unsigned long long)(bytes / 2));
			fprintf(s, "actual_rate_hz=%.0f\n", actual);
			fprintf(s, "reader_lost_bytes=%llu\n", (unsigned long long)lost);
			fprintf(s, "reader_resyncs=%llu\n", (unsigned long long)resync);
			fprintf(s, "overruns=%u\n", st.overruns);
			fprintf(s, "gap_events=%llu\n", (unsigned long long)st.gap_events);
			fprintf(s, "samples_lost=%llu\n", (unsigned long long)st.samples_lost);
			fprintf(s, "blocks_published=%llu\n",
				(unsigned long long)st.blocks_published);
			fprintf(s, "blocks_discarded=%llu\n",
				(unsigned long long)st.blocks_discarded);
			fprintf(s, "max_isr_gap_us=%u\n", st.max_isr_gap_us);
			fprintf(s, "state=%u\n", pos.state);
			fclose(s);
		}
	}

	printf("capture: %s  %.3f s  %llu bytes  %.0f samples/s\n",
	       out, elapsed, (unsigned long long)bytes, actual);
	printf("reader: lost=%llu resyncs=%llu | driver: overruns=%u gaps=%llu lost=%llu\n",
	       (unsigned long long)lost, (unsigned long long)resync,
	       st.overruns, (unsigned long long)st.gap_events,
	       (unsigned long long)st.samples_lost);

	munmap(ring, ring_size);
	munmap((void *)ctrl, MP135_ADC_CTRL_BYTES);
	close(fd);
	return (bytes && !st.overruns && !st.samples_lost) ? 0 : 1;
}
