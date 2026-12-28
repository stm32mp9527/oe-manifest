/*
 * v10-bootanim - 数核智能 boot mark animation for MP13xSIP V10.
 *
 * Runs in the background from v10-early-init while systemd boots, so the
 * logo animation overlaps the real boot work instead of adding an idle
 * delay in front of the dashboard.  Ends on the assembled logo and leaves
 * /dev/v10-logo-done for mp13-dashboard (which performs the short fade-out
 * and replaces the frame with the dashboard).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include "logo_bits.h"

#define W 800
#define H 480
static inline uint16_t C(int r, int g, int b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
#define PAPER   C(237, 232, 220)
#define RED     C(216, 52, 42)
#define CYAN    C(33, 212, 212)
#define BLACK   C(0, 0, 0)

static uint16_t fb[W * H];
static int fbfd = -1;
static uint8_t *fbmem;
static size_t fblen;
static int fbbpp = 16, fbline = W * 2;
static int flip_x, flip_y;

static inline void putpx(int x, int y, uint16_t c) {
    if ((unsigned)x < W && (unsigned)y < H)
        fb[y * W + x] = c;
}
static void fill_rect(int x, int y, int w, int h, uint16_t c) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > W ? W : x + w;
    int y1 = y + h > H ? H : y + h;
    if (x1 <= x0 || y1 <= y0) return;
    for (int yy = y0; yy < y1; yy++) {
        uint16_t *p = &fb[yy * W + x0];
        for (int xx = x0; xx < x1; xx++) *p++ = c;
    }
}
static void line(int x0, int y0, int x1, int y1, uint16_t c, int t) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int r = t / 2;
    for (;;) {
        if (t <= 1) putpx(x0, y0, c);
        else fill_rect(x0 - r, y0 - r, t, t, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}
static void draw_logo_band_scaled(int x, int y, int y0, int y1, int scale, int dx, uint16_t color) {
    int stride = (LOGO_W + 7) / 8;
    if (y0 < 0) y0 = 0;
    if (y1 > LOGO_H) y1 = LOGO_H;
    for (int yy = y0; yy < y1; yy++) {
        for (int xx = 0; xx < LOGO_W; xx++) {
            if (logo_bits[yy * stride + (xx >> 3)] & (0x80 >> (xx & 7))) {
                int px = x + xx * scale + dx;
                int py = y + yy * scale;
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++)
                        putpx(px + sx, py + sy, color);
            }
        }
    }
}
static void fb_blit(void) {
    if (!fbmem) return;
    int arg = 0;
    ioctl(fbfd, FBIO_WAITFORVSYNC, &arg);
    if (fbbpp == 16) {
        for (int y = 0; y < H; y++) {
            int sy = flip_y ? (H - 1 - y) : y;
            uint16_t *dst = (uint16_t *)(fbmem + (size_t)y * fbline);
            const uint16_t *src = fb + (size_t)sy * W;
            if (flip_x) {
                for (int x = 0; x < W; x++) dst[x] = src[W - 1 - x];
            } else {
                memcpy(dst, src, (size_t)W * 2);
            }
        }
    } else if (fbbpp == 32) {
        uint32_t *dst32 = (uint32_t *)fbmem;
        int stride = fbline / 4;
        for (int y = 0; y < H; y++) {
            int sy = flip_y ? (H - 1 - y) : y;
            uint32_t *dst = dst32 + (size_t)y * stride;
            const uint16_t *src = fb + (size_t)sy * W;
            for (int x = 0; x < W; x++) {
                uint16_t c = src[flip_x ? (W - 1 - x) : x];
                int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
                r = (r * 255 + 15) / 31;
                g = (g * 255 + 31) / 63;
                b = (b * 255 + 15) / 31;
                dst[x] = (r << 16) | (g << 8) | b;
            }
        }
    }
}
static void touch(const char *path) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) close(fd);
}
static void touch_uptime(const char *path) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    int uf = open("/proc/uptime", O_RDONLY);
    if (uf >= 0) {
        char b[64];
        int n = read(uf, b, sizeof(b));
        if (n > 0) (void)!write(fd, b, (size_t)n);
        close(uf);
    }
    close(fd);
}
int main(void) {
    const char *e = getenv("GK_FLIP_X");
    if (e) flip_x = atoi(e) ? 1 : 0;
    e = getenv("GK_FLIP_Y");
    if (e) flip_y = atoi(e) ? 1 : 0;

    unlink("/dev/v10-logo-done");
    touch("/dev/v10-logo-running");

    fbfd = open("/dev/fb0", O_RDWR);
    if (fbfd < 0) goto out;
    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    if (ioctl(fbfd, FBIOGET_VSCREENINFO, &vi) < 0 ||
        ioctl(fbfd, FBIOGET_FSCREENINFO, &fi) < 0)
        goto out;
    fbbpp = vi.bits_per_pixel;
    fbline = fi.line_length;
    fblen = fi.smem_len;
    fbmem = mmap(NULL, fblen, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
    if (fbmem == MAP_FAILED) { fbmem = NULL; goto out; }

    const int scale = 2;
    const int lx = (W - LOGO_W * scale) / 2;
    const int ly = (H - LOGO_H * scale) / 2 - 12;
    const int bands = 4;
    for (int f = 0; f < 6; f++) {
        float p = f / 5.0f;
        float ease = 1.0f - (1.0f - p) * (1.0f - p);
        fill_rect(0, 0, W, H, BLACK);
        for (int b = 0; b < bands; b++) {
            int y0 = b * LOGO_H / bands;
            int y1 = (b + 1) * LOGO_H / bands;
            int dir = (b & 1) ? 1 : -1;
            int off = (int)(dir * (48.0f * (1.0f - ease)) * (1.0f + b * 0.18f));
            draw_logo_band_scaled(lx, ly, y0, y1, scale, off, PAPER);
        }
        int sx = (int)(-120.0f + ease * (W + 240.0f));
        line(sx, 0, sx - 120, H, RED, 2);
        fill_rect(lx, ly + LOGO_H * scale + 22, LOGO_W * scale, 2, CYAN);
        fill_rect(lx + LOGO_W * scale + 18, ly, 3, LOGO_H * scale, RED);
        fb_blit();
        /* VSYNC in fb_blit() paces frames at 60 Hz; no extra sleep */
    }
    usleep(5000);
    /* Leave the assembled logo on screen; dashboard will fade it out. */
    unlink("/dev/v10-logo-running");
    touch_uptime("/dev/v10-logo-done");
    munmap(fbmem, fblen);
out:
    if (!fbmem) {
        unlink("/dev/v10-logo-running");
        touch_uptime("/dev/v10-logo-done");
    }
    if (fbfd >= 0) close(fbfd);
    return 0;
}
