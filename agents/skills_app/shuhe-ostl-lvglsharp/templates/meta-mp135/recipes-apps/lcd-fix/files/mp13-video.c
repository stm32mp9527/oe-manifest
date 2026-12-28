/*
 * mp13-video - raw RGB565 frame player for the MP13xSIP V10 800x480 LCD.
 *
 * The source MP4 is HEVC 960x720; the A7 cannot decode that in real time,
 * so it is pre-rendered to 800x480 RGB565 at 15fps and paired with a WAV.
 *
 * usage: mp13-video /root/video.rgb565 [fps]
 * Exit: end of clip, or any key / mouse click.
 *
 * Runtime display orientation:
 *   GK_FLIP_X=0|1   mirror left/right
 *   GK_FLIP_Y=0|1   mirror top/bottom (V10 7" panel: only Y flip)
 * Defaults are 0/0 (5" panel).  The 7" service environment sets
 * GK_FLIP_X=0 GK_FLIP_Y=1, matching dashboard/SDR/terminal/logo.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <linux/input.h>

#define W 800
#define H 480
#define FRAME_BYTES (W * H * 2)

static int in_fds[32];
static int n_in;

static void input_open(void)
{
    char path[32];
    for (int i = 0; i < 32; i++) {
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd >= 0)
            in_fds[n_in++] = fd;
    }
}

static int input_exit(void)
{
    struct input_event ev;
    for (int i = 0; i < n_in; i++) {
        while (read(in_fds[i], &ev, sizeof(ev)) == sizeof(ev)) {
            if (ev.type == EV_KEY && ev.value == 1)
                return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s raw_rgb565 [fps]\n", argv[0]);
        return 1;
    }
    int fps = argc > 2 ? atoi(argv[2]) : 15;
    if (fps <= 0)
        fps = 15;

    int flip_x = 0, flip_y = 0;
    const char *e = getenv("GK_FLIP_X");
    if (e) flip_x = atoi(e) ? 1 : 0;
    e = getenv("GK_FLIP_Y");
    if (e) flip_y = atoi(e) ? 1 : 0;

    int fbfd = open("/dev/fb0", O_RDWR);
    if (fbfd < 0) { perror("open /dev/fb0"); return 1; }
    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    if (ioctl(fbfd, FBIOGET_VSCREENINFO, &vi) < 0 ||
        ioctl(fbfd, FBIOGET_FSCREENINFO, &fi) < 0) {
        perror("fb ioctl");
        return 1;
    }
    size_t fblen = fi.smem_len;
    uint8_t *fbmem = mmap(NULL, fblen, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
    if (fbmem == MAP_FAILED) { perror("mmap fb"); return 1; }

    FILE *vf = fopen(argv[1], "rb");
    if (!vf) { perror(argv[1]); return 1; }
    uint8_t *frame = malloc(FRAME_BYTES);
    if (!frame) { perror("malloc"); return 1; }

    input_open();

    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);

    int i = 0;
    while (fread(frame, 1, FRAME_BYTES, vf) == FRAME_BYTES) {
        uint64_t ns = (uint64_t)i * 1000000000ULL / (uint64_t)fps;
        struct timespec ts = start;
        ts.tv_sec += ns / 1000000000ULL;
        ts.tv_nsec += (long)(ns % 1000000000ULL);
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR)
            ;

        int arg = 0;
        ioctl(fbfd, FBIO_WAITFORVSYNC, &arg);

        if (vi.bits_per_pixel == 16) {
            for (int y = 0; y < H; y++) {
                int sy = flip_y ? (H - 1 - y) : y;
                const uint16_t *src = (const uint16_t *)(frame + (size_t)sy * W * 2);
                uint16_t *dst = (uint16_t *)(fbmem + (size_t)y * fi.line_length);
                if (!flip_x) {
                    memcpy(dst, src, W * 2);
                } else {
                    for (int x = 0; x < W; x++)
                        dst[x] = src[W - 1 - x];
                }
            }
        } else if (vi.bits_per_pixel == 32) {
            uint32_t *dst32 = (uint32_t *)fbmem;
            int stride = fi.line_length / 4;
            for (int y = 0; y < H; y++) {
                int sy = flip_y ? (H - 1 - y) : y;
                const uint16_t *src = (const uint16_t *)(frame + (size_t)sy * W * 2);
                uint32_t *dst = dst32 + (size_t)y * stride;
                for (int x = 0; x < W; x++) {
                    int sx = flip_x ? (W - 1 - x) : x;
                    uint16_t c = src[sx];
                    int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
                    r = (r * 255 + 15) / 31;
                    g = (g * 255 + 31) / 63;
                    b = (b * 255 + 15) / 31;
                    dst[x] = (r << 16) | (g << 8) | b;
                }
            }
        }
        i++;

        if (input_exit())
            break;
    }

    free(frame);
    fclose(vf);
    munmap(fbmem, fblen);
    close(fbfd);
    return 0;
}
