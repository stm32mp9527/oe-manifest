/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note OR MIT */
/*
 * mp135_adc_stream_uapi.h - UAPI for the STM32MP135 ADC high-rate stream device.
 *
 * Kernel side : driver/mp135_adc_stream.c
 * User side   : tools/adc_capture.c, tools/adc_selftest.c, source-plugin/mp135_adc_source.cpp
 *
 * ABI policy
 * ----------
 * v1 (kernel/mp135_adc_stream.h, patch draft) had a 88-byte control page with
 * monotonic byte counters only.  v2 keeps those 88 bytes byte-for-byte so that
 * existing user space keeps working, and appends block metadata + caps.
 * api_version is therefore bumped to 2; a v1 consumer that checks the field
 * must accept >= 2 (the source plugin only compares against this macro).
 *
 * Usage
 * -----
 *   fd = open("/dev/mp135-adc0", O_RDONLY | O_CLOEXEC);
 *   ioctl(fd, MP135_ADC_IOC_GET_CAPS,  &caps);
 *   ioctl(fd, MP135_ADC_IOC_SET_CONFIG, &cfg);   (IDLE only)
 *   ctrl = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0);
 *   ring = mmap(NULL, ctrl->ring_size, PROT_READ, MAP_SHARED, fd, 4096);
 *   ioctl(fd, MP135_ADC_IOC_START, 0);
 *   ... poll(fd) -> read head, consume [tail, head) from ring, advance tail ...
 *   ioctl(fd, MP135_ADC_IOC_STOP, 0);
 *
 * Samples are little-endian uint16_t, right-aligned (0..4095 for 12-bit).
 * For a multi-channel configuration the samples are interleaved in the order
 * given by cfg.channel[]; one "scan frame" is n_channels samples.
 */

#ifndef MP135_ADC_STREAM_UAPI_H
#define MP135_ADC_STREAM_UAPI_H

#ifdef __KERNEL__
#include <linux/ioctl.h>
#include <linux/types.h>
#else
#include <sys/ioctl.h>
#include <stdint.h>
typedef uint8_t  __u8;
typedef uint16_t __u16;
typedef uint32_t __u32;
typedef uint64_t __u64;
#endif

#define MP135_ADC_IOC_MAGIC	'S'
#define MP135_ADC_API_VERSION	2

/* Hard limits, also reported in caps. */
#define MP135_ADC_MAX_CH	8
#define MP135_ADC_MAX_META	32
#define MP135_ADC_CTRL_BYTES	4096ULL
#define MP135_ADC_CTRL_OFF	0ULL
#define MP135_ADC_DATA_OFF	MP135_ADC_CTRL_BYTES

/* Control page state field. */
#define MP135_ADC_STATE_STOPPED	0
#define MP135_ADC_STATE_RUNNING	1
#define MP135_ADC_STATE_ERROR	2

/* Control page flags field. */
#define MP135_ADC_F_CLOCK_CHANGED	(1U << 0)	/* adc_ker_ck moved since START */
#define MP135_ADC_F_DEGRADED		(1U << 1)	/* running below requested rate */
#define MP135_ADC_F_FIRST_BLOCK		(1U << 2)	/* no block published yet */

/* Per-block flags (meta[].flags). */
#define MP135_ADC_BF_DISCONT	(1U << 0)	/* known gap before this block */
#define MP135_ADC_BF_DMA_ERR	(1U << 1)	/* DMA error was recovered */
#define MP135_ADC_BF_FIRST	(1U << 2)
#define MP135_ADC_BF_LAST	(1U << 3)
#define MP135_ADC_BF_SHORT	(1U << 4)	/* samples < nominal */

/*
 * Per-block metadata, mirrored into the control page ring by the producer.
 * seq is the integrity witness: a gap in seq, or a DISCONT flag, is the only
 * way user space can distinguish "clean stream" from "silently lost data".
 */
struct mp135_adc_block_meta {
	__u64 seq;		/* 0-based, monotonic per START */
	__u64 t_first_ns;	/* t0 + seq*block_samples/fs (logical) */
	__u64 t_done_ns;	/* ktime at DMA completion (observed) */
	__u32 samples;		/* samples in this block */
	__u16 ovr_delta;	/* OVR count inside this block */
	__u16 flags;		/* MP135_ADC_BF_* */
};

/*
 * Control page, mapped read-only at offset 0.
 *
 * Offsets 0x00..0x57 are frozen (v1 ABI).  Everything after that is v2.
 * write_offset / read_offset are monotonic byte counters; wrap is free.
 */
struct mp135_adc_control {
	/* ---- v1 area (frozen) ---- */
	__u32 api_version;	/* MP135_ADC_API_VERSION */
	__u32 sample_size;	/* bytes per sample, 2 */
	__u32 resolution_bits;	/* 12 */
	__u32 sample_rate_hz;	/* achieved, not requested */
	__u64 ring_size;	/* data ring size in bytes, multiple of block_size */
	__u64 write_offset;	/* producer, monotonic bytes */
	__u64 read_offset;	/* consumer, monotonic bytes (written by user) */
	__u64 overruns;		/* ADC OVR events since START */
	__u64 lost_bytes;	/* bytes overwritten before being read */
	__u32 state;		/* MP135_ADC_STATE_* */
	__u32 reserved0[7];

	/* ---- v2 area ---- */
	__u32 block_bytes;	/* DMA period == software block */
	__u32 n_channels;	/* 1..MP135_ADC_MAX_CH */
	__u32 channel[MP135_ADC_MAX_CH];	/* scan order, ADC channel numbers */
	__u32 smp_cycles[MP135_ADC_MAX_CH];	/* SMP register index 0..7 per slot */
	__u32 sample_clock_hz;	/* adc_ker_ck, as measured */
	__u32 flags;		/* MP135_ADC_F_* */
	__u32 reserved1[2];
	__u64 blocks_published;
	__u64 gap_events;
	__u64 t0_mono_ns;	/* CLOCK_MONOTONIC at START */
	__u64 dropped_blocks;
	struct mp135_adc_block_meta meta[MP135_ADC_MAX_META];
};

/* GET_CAPS - static capabilities, valid before START. */
struct mp135_adc_caps {
	__u32 api_version;
	__u32 sample_size;
	__u32 max_channels;
	__u32 resolution_bits;	/* 12 */
	__u32 fast_mask;	/* channels 0..5 are "fast" (5 MS/s class) */
	__u32 sample_clock_hz;	/* current adc_ker_ck */
	__u32 max_rate_hz;	/* achievable now, with the DT SMP defaults */
	__u32 min_block_bytes;
	__u32 max_block_bytes;
	__u32 max_ring_bytes;
	__u32 max_meta;		/* MP135_ADC_MAX_META */
	__u32 reserved[5];
};

/* SET_CONFIG / GET_CONFIG.  A zeroed struct on SET_CONFIG keeps DT defaults. */
struct mp135_adc_config {
	__u32 n_channels;	/* 0 = keep current */
	__u32 channel[MP135_ADC_MAX_CH];
	__u32 smp_cycles[MP135_ADC_MAX_CH];	/* 0xff = auto (from DT min-sample-time) */
	__u32 resolution_bits;	/* 12 (only 12 supported for now) */
	__u32 block_bytes;	/* 0 = DT default */
	__u32 n_blocks;		/* 0 = ring_bytes / block_bytes */
	__u32 rate_hz;		/* 0 = max; otherwise upper bound */
	__u32 reserved[8];
};

/* GET_POSITION - authoritative stream position. */
struct mp135_adc_position {
	__u64 write_offset;
	__u64 read_offset;
	__u64 block_seq;	/* seq of the newest published block + 1 */
	__u64 lost_bytes;
	__u64 gap_events;
	__u32 state;
	__u32 flags;
};

/* Stats.  First six fields are the frozen v1 layout. */
struct mp135_adc_stats {
	__u64 samples_total;
	__u64 samples_lost;
	__u32 overruns;
	__u32 sample_rate_hz;
	__u32 resolution_bits;
	__u32 state;
	/* v2 */
	__u64 blocks_published;
	__u64 blocks_discarded;
	__u64 gap_events;
	__u32 max_isr_gap_us;
	__u32 sample_clock_hz;
	__u32 reserved;
};

/* ioctl numbers 1..5 are frozen (v1). */
#define MP135_ADC_IOC_START		_IO(MP135_ADC_IOC_MAGIC, 1)
#define MP135_ADC_IOC_STOP		_IO(MP135_ADC_IOC_MAGIC, 2)
#define MP135_ADC_IOC_SET_RATE		_IOW(MP135_ADC_IOC_MAGIC, 3, __u32)
#define MP135_ADC_IOC_STATS		_IOR(MP135_ADC_IOC_MAGIC, 4, struct mp135_adc_stats)
#define MP135_ADC_IOC_FLUSH		_IO(MP135_ADC_IOC_MAGIC, 5)
#define MP135_ADC_IOC_GET_CAPS		_IOR(MP135_ADC_IOC_MAGIC, 6, struct mp135_adc_caps)
#define MP135_ADC_IOC_GET_CONFIG	_IOR(MP135_ADC_IOC_MAGIC, 7, struct mp135_adc_config)
#define MP135_ADC_IOC_SET_CONFIG	_IOWR(MP135_ADC_IOC_MAGIC, 8, struct mp135_adc_config)
#define MP135_ADC_IOC_GET_POSITION	_IOR(MP135_ADC_IOC_MAGIC, 9, struct mp135_adc_position)
#define MP135_ADC_IOC_RESET_STATS	_IO(MP135_ADC_IOC_MAGIC, 10)

/* Defaults used by the driver when the DT does not override them. */
#define MP135_ADC_DEFAULT_RING_BYTES	(1U << 20)
#define MP135_ADC_DEFAULT_BLOCK_BYTES	(64U << 10)
#define MP135_ADC_DEFAULT_RATE_HZ	5000000U

#endif /* MP135_ADC_STREAM_UAPI_H */
