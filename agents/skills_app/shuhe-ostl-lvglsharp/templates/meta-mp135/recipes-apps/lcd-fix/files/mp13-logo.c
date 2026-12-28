/*
 * mp13-logo - write the V10 boot logo to /dev/fb0 with correct stride and
 * optional runtime X/Y flip.
 *
 * usage: mp13-logo <rgb565|xrgb8888 file>
 *
 * Environment:
 *   GK_FLIP_X=0|1   mirror left/right
 *   GK_FLIP_Y=0|1   mirror top/bottom (V10 7" panel is mounted upside down)
 *
 * The logo file is stored in logical (upright) orientation and is expected to
 * be 800x480 in native RGB565 or xRGB8888.  The framebuffer stride
 * (finfo.line_length) can be larger than width*bpp/8 (1664 bytes on V10), so
 * rows must be written one by one instead of a single cat.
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

#define W 800
#define H 480

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s logo.rgb565|logo.xrgb8888\n", argv[0]);
        return 1;
    }

    int flip_x = 0, flip_y = 0;
    const char *e = getenv("GK_FLIP_X");
    if (e) flip_x = atoi(e) ? 1 : 0;
    e = getenv("GK_FLIP_Y");
    if (e) flip_y = atoi(e) ? 1 : 0;

    int fbfd = open("/dev/fb0", O_RDWR);
    if (fbfd < 0) {
        perror("open /dev/fb0");
        return 1;
    }
    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    if (ioctl(fbfd, FBIOGET_VSCREENINFO, &vi) < 0 ||
        ioctl(fbfd, FBIOGET_FSCREENINFO, &fi) < 0) {
        perror("fb ioctl");
        close(fbfd);
        return 1;
    }
    int w = (int)vi.xres ? (int)vi.xres : W;
    int h = (int)vi.yres ? (int)vi.yres : H;
    int bpp = (int)vi.bits_per_pixel;
    if (w <= 0 || h <= 0 || (bpp != 16 && bpp != 32)) {
        fprintf(stderr, "mp13-logo: unsupported fb %dx%d %dbpp\n", w, h, bpp);
        close(fbfd);
        return 1;
    }
    size_t bpp_bytes = (size_t)bpp / 8;
    size_t row_bytes = (size_t)w * bpp_bytes;
    size_t need = row_bytes * (size_t)h;
    size_t line = fi.line_length ? fi.line_length : row_bytes;
    size_t map_len = line * (size_t)h;
    if (fi.smem_len > map_len)
        map_len = fi.smem_len;

    FILE *f = fopen(argv[1], "rb");
    if (!f) {
        perror(argv[1]);
        close(fbfd);
        return 1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        close(fbfd);
        return 1;
    }
    long fsz = ftell(f);
    rewind(f);
    if (fsz != (long)need) {
        fprintf(stderr, "mp13-logo: %s is %ld bytes, expected %zu for %dx%d %dbpp\n",
                argv[1], fsz, need, w, h, bpp);
        fclose(f);
        close(fbfd);
        return 1;
    }
    uint8_t *src = malloc(need);
    if (!src) {
        fclose(f);
        close(fbfd);
        return 1;
    }
    if (fread(src, 1, need, f) != need) {
        fprintf(stderr, "mp13-logo: short read\n");
        free(src);
        fclose(f);
        close(fbfd);
        return 1;
    }
    fclose(f);

    uint8_t *fbmem = mmap(NULL, map_len, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
    if (fbmem == MAP_FAILED) {
        perror("mmap fb");
        free(src);
        close(fbfd);
        return 1;
    }

    memset(fbmem, 0, map_len);
    for (int y = 0; y < h; y++) {
        int sy = flip_y ? (h - 1 - y) : y;
        const uint8_t *srow = src + (size_t)sy * row_bytes;
        uint8_t *drow = fbmem + (size_t)y * line;
        if (!flip_x) {
            memcpy(drow, srow, row_bytes);
        } else if (bpp == 16) {
            const uint16_t *s16 = (const uint16_t *)srow;
            uint16_t *d16 = (uint16_t *)drow;
            for (int x = 0; x < w; x++)
                d16[x] = s16[w - 1 - x];
        } else {
            const uint32_t *s32 = (const uint32_t *)srow;
            uint32_t *d32 = (uint32_t *)drow;
            for (int x = 0; x < w; x++)
                d32[x] = s32[w - 1 - x];
        }
    }

    munmap(fbmem, map_len);
    free(src);
    close(fbfd);
    return 0;
}
