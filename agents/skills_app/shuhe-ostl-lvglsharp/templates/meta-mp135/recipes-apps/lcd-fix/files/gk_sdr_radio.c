// SPDX-License-Identifier: GPL-2.0
/*
 * GK MP135 simple SDR / antenna dashboard.
 *
 * Reads the mp135-adc-stream mmap ring, computes a 2048-point FFT, and draws
 * a 1280x720 RGB565 dashboard directly to /dev/fb0:
 *   - target frequency and CNR (big)
 *   - signal bar
 *   - spectrum 0.1..1.5 MHz
 *   - waterfall (last ~10 s)
 *   - peak / ADC status
 *
 * Designed to start from systemd before getty@tty1, so the HDMI display shows
 * the dashboard instead of a login prompt.  Serial login remains available.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <linux/input.h>
#include <time.h>
#include <unistd.h>

#include "mp135_adc_stream_uapi.h"
#include "font8x8_basic.h"

/* Small persistent phase log: if SDR ever hangs, the last line says where. */
static void trace(const char *msg)
{
    int fd = open("/root/sdr-trace.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    double t = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
    char buf[160];
    int n = snprintf(buf, sizeof(buf), "%.3f %s\n", t, msg);
    if (n > 0)
        (void)!write(fd, buf, (size_t)n);
    close(fd);
}

#define W 1280
#define H 720
/* The panel is mounted upside down: keep the vertical flip, mirror X only. */
#ifndef FLIP_X
#define FLIP_X 1
#endif
#define NFFT 2048
#define WF_ROWS 100
#define WF_COLS 600

#define C_BG      0x0861
#define C_BLACK   0x0000
#define C_PANEL   0x10A2
#define C_PANEL2  0x18E3
#define C_GRID    0x2945
#define C_WHITE   0xFFFF
#define C_GRAY    0x8410
#define C_CYAN    0x07FF
#define C_GREEN   0x07E0
#define C_YELLOW  0xFFE0
#define C_RED     0xF800
#define C_ORANGE  0xFD20

static inline uint16_t rgb565(int r, int g, int b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static uint16_t canvas[W * H];
static int fb_fd = -1;
static uint8_t *fb_mem;
static size_t fb_len;
static int fb_bpp = 16, fb_line = W * 2;
static int flip_x = FLIP_X, flip_y = 0;
static int fb_xres = W, fb_yres = H;

static volatile sig_atomic_t stop_req;
static int sdr_dirty = 1;

static void on_sig(int sig) {
    (void)sig;
    stop_req = 1;
}

/* ---------------- framebuffer ---------------- */
static int fb_open(void) {
    for (int i = 0; i < 300; i++) {
        fb_fd = open("/dev/fb0", O_RDWR);
        if (fb_fd >= 0)
            break;
        usleep(100000);
    }
    if (fb_fd < 0) {
        fprintf(stderr, "open /dev/fb0: %s\n", strerror(errno));
        return -1;
    }
    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &vi) < 0 ||
        ioctl(fb_fd, FBIOGET_FSCREENINFO, &fi) < 0) {
        fprintf(stderr, "FBIOGET: %s\n", strerror(errno));
        return -1;
    }
    fb_bpp = vi.bits_per_pixel;
    fb_line = fi.line_length;
    fb_xres = vi.xres;
    fb_yres = vi.yres;
    fb_len = fi.smem_len;
    if (fb_xres > W) fb_xres = W;
    if (fb_yres > H) fb_yres = H;
    fb_mem = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
    if (fb_mem == MAP_FAILED) {
        fprintf(stderr, "mmap fb: %s\n", strerror(errno));
        return -1;
    }
    fprintf(stderr, "fb: %dx%d %dbpp line=%d\n", vi.xres, vi.yres, fb_bpp, fb_line);

    int vt = open("/dev/tty1", O_RDWR);
    if (vt >= 0) {
        ioctl(vt, KDSETMODE, KD_GRAPHICS);
        (void)!write(vt, "\033[?25l", 6);
        close(vt);
    }
    int cfd = open("/sys/class/vtconsole/vtcon1/bind", O_WRONLY);
    if (cfd >= 0) {
        if (write(cfd, "0", 1) < 0) {
            /* already unbound is fine */
        }
        close(cfd);
    }
    return 0;
}

static int scale_x[W], scale_y[H];
static int scale_ready;

static void fb_build_maps(void) {
    if (scale_ready)
        return;
    for (int y = 0; y < fb_yres; y++) {
        int sy = flip_y ? (fb_yres - 1 - y) : y;
        scale_y[y] = (int)((long)sy * H / fb_yres);
    }
    for (int x = 0; x < fb_xres; x++) {
        int sx = flip_x ? (fb_xres - 1 - x) : x;
        scale_x[x] = (int)((long)sx * W / fb_xres);
    }
    scale_ready = 1;
}

static void fb_present(void) {
    if (fb_xres <= 0 || fb_yres <= 0)
        return;

    /* V10 has an 800x480 LCD while this dashboard was designed at 1280x720.
     * Scale on present using precomputed maps (no integer divide per pixel). */
    fb_build_maps();
    if (fb_bpp == 16) {
        uint16_t *dst = (uint16_t *)fb_mem;
        int stride = fb_line / 2;
        if ((fb_xres & 3) == 0 && (fb_line & 3) == 0) {
            /* 800x480 panel from the 1280x720 canvas: pack two 16-bit
               pixels per store; this is the hot path on the V10 panel. */
            for (int y = 0; y < fb_yres; y++) {
                const uint16_t *src = canvas + (size_t)scale_y[y] * W;
                uint16_t *d = dst + (size_t)y * stride;
                uint32_t *d32 = (uint32_t *)(void *)d;
                int x = 0;
                for (; x + 3 < fb_xres; x += 4) {
                    uint32_t p0 = (uint32_t)src[scale_x[x]] |
                                  ((uint32_t)src[scale_x[x + 1]] << 16);
                    uint32_t p1 = (uint32_t)src[scale_x[x + 2]] |
                                  ((uint32_t)src[scale_x[x + 3]] << 16);
                    d32[x >> 1] = p0;
                    d32[(x >> 1) + 1] = p1;
                }
                for (; x < fb_xres; x++)
                    d[x] = src[scale_x[x]];
            }
        } else {
            for (int y = 0; y < fb_yres; y++) {
                const uint16_t *src = canvas + (size_t)scale_y[y] * W;
                uint16_t *d = dst + (size_t)y * stride;
                for (int x = 0; x < fb_xres; x++)
                    d[x] = src[scale_x[x]];
            }
        }
    } else if (fb_bpp == 32) {
        uint32_t *dst = (uint32_t *)fb_mem;
        int stride = fb_line / 4;
        for (int y = 0; y < fb_yres; y++) {
            const uint16_t *src = canvas + (size_t)scale_y[y] * W;
            uint32_t *d = dst + (size_t)y * stride;
            for (int x = 0; x < fb_xres; x++) {
                uint16_t c = src[scale_x[x]];
                int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
                r = (r * 255 + 15) / 31;
                g = (g * 255 + 31) / 63;
                b = (b * 255 + 15) / 31;
                d[x] = (r << 16) | (g << 8) | b;
            }
        }
    }
}

/* ---------------- drawing ---------------- */
static inline void putpx(int x, int y, uint16_t c) {
    if (x >= 0 && x < W && y >= 0 && y < H)
        canvas[y * W + x] = c;
}

static void fill_rect(int x, int y, int w, int h, uint16_t c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    if (w <= 0 || h <= 0) return;
    uint16_t *p = &canvas[y * W + x];
    if ((x & 1) == 0 && (w & 1) == 0) {
        uint32_t c32 = (uint32_t)c | ((uint32_t)c << 16);
        uint32_t *p32 = (uint32_t *)(void *)p;
        int w32 = w / 2;
        for (int yy = 0; yy < h; yy++) {
            for (int xx = 0; xx < w32; xx++)
                p32[xx] = c32;
            p32 += W / 2;
        }
        return;
    }
    for (int yy = 0; yy < h; yy++) {
        for (int xx = 0; xx < w; xx++)
            p[xx] = c;
        p += W;
    }
}

static void line(int x0, int y0, int x1, int y1, uint16_t c, int t) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        fill_rect(x0, y0, t, t, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void glyph(int x, int y, unsigned char ch, uint16_t c, int s) {
    if (ch < 32 || ch > 127) ch = '?';
    const unsigned char *g = (const unsigned char *)font8x8_basic[(int)ch];
    if (x >= 0 && y >= 0 && x + 8 * s <= W && y + 8 * s <= H) {
        for (int yy = 0; yy < 8; yy++) {
            unsigned bits = g[yy];
            if (!bits)
                continue;
            int y0 = y + yy * s;
            for (int xx = 0; xx < 8; xx++) {
                if (!(bits & (1u << xx)))
                    continue;
                int x0 = x + xx * s;
                for (int py = 0; py < s; py++) {
                    uint16_t *row = canvas + (size_t)(y0 + py) * W + x0;
                    for (int px = 0; px < s; px++)
                        row[px] = c;
                }
            }
        }
        return;
    }
    for (int yy = 0; yy < 8; yy++) {
        unsigned bits = g[yy];
        if (!bits)
            continue;
        int py0 = y + yy * s;
        if (py0 + s <= 0 || py0 >= H)
            continue;
        for (int xx = 0; xx < 8; xx++) {
            if (!(bits & (1u << xx)))
                continue;
            int px0 = x + xx * s;
            if (px0 + s <= 0 || px0 >= W)
                continue;
            int xa = px0 < 0 ? 0 : px0;
            int xb = px0 + s > W ? W : px0 + s;
            int ya = py0 < 0 ? 0 : py0;
            int yb = py0 + s > H ? H : py0 + s;
            for (int py = ya; py < yb; py++) {
                uint16_t *row = canvas + (size_t)py * W;
                for (int px = xa; px < xb; px++)
                    row[px] = c;
            }
        }
    }
}
static void text(int x, int y, const char *s, uint16_t c, int scale) {
    while (*s) {
        glyph(x, y, (unsigned char)*s, c, scale);
        x += 8 * scale;
        s++;
    }
}

static void textf(int x, int y, uint16_t c, int scale, const char *fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    text(x, y, buf, c, scale);
}

/* ---------------- FFT / spectrum ---------------- */
static float win[NFFT];
static float psd[NFFT / 2 + 1];
static float spec_db[NFFT / 2 + 1];
static int spec_ready;
static double fs_cur = 3947368.4210526316;
static float disp_min = -100, disp_max = 0;
static float g_cnr;
static float g_peak_db;
static double g_peak_hz;
static double g_target_hz = 1000000.0;
static float g_peak_cnr;
static float g_rf_db, g_rf_base, g_rf_delta;
static int g_rf_have;
static float g_best_cnr = -200.0f;
static float g_target_base;
static int g_target_have;
static int g_lock_count, g_locked;
static int g_auto_search = 1;
static int g_tuned_once;
static int g_search_state; /* 0 idle, 1 collect, 2 process, 3 gen tone, 4 broadcast verify */
static int g_search_mute_out;
static int g_search_measure;
static double g_demod_ac2, g_demod_dcsum;
static double g_demod_re, g_demod_im, g_demod_phase;
static unsigned long g_demod_n;
static unsigned g_frames;
static double g_last_data_s;
static int g_have_data;
static double g_first_data_s;

static int dt_adc_channel(const char *prop, int fallback)
{
    char path[192];
    snprintf(path, sizeof(path),
             "/sys/firmware/devicetree/base/soc/bus@5c007000/adc-stream@48003000/%s",
             prop);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return fallback;
    unsigned char b[4];
    int n = (int)read(fd, b, 4);
    close(fd);
    if (n != 4)
        return fallback;
    return (b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3];
}

/* ---------------- radio controls / audio ---------------- */
#define NSDRBTN 9
struct sdr_button {
    int x, y, w, h;
    const char *label;
    int id;
};
static struct sdr_button sdrbtns[NSDRBTN] = {
    {   40, 632, 124, 48, "-10k",   0 },
    {  174, 632, 124, 48, "-1k",    1 },
    {  308, 632, 124, 48, "+1k",    2 },
    {  442, 632, 124, 48, "+10k",   3 },
    {  576, 632, 124, 48, "VOL-",   4 },
    {  710, 632, 124, 48, "VOL+",   5 },
    {  844, 632, 124, 48, "MUTE",   6 },
    {  978, 632, 124, 48, "SEARCH", 7 },
    { 1112, 632, 128, 48, "EXIT",   8 },
};

static int sdr_twidth(const char *s, int scale) {
    return (int)strlen(s) * 8 * scale;
}

static void draw_sdr_button(const struct sdr_button *b, int hover, int active) {
    uint16_t border = hover ? C_CYAN : (active ? C_RED : C_GRAY);
    uint16_t fill = active ? C_PANEL2 : (hover ? C_PANEL : C_BG);
    fill_rect(b->x, b->y, b->w, b->h, border);
    fill_rect(b->x + 2, b->y + 2, b->w - 4, b->h - 4, fill);
    int tw = sdr_twidth(b->label, 2);
    text(b->x + (b->w - tw) / 2, b->y + 16, b->label, hover ? C_CYAN : C_WHITE, 2);
}
static int g_audio_vol = 60;
static int g_mute;
static int audio_fd = -1;
static int audio_pid = -1;
static int audio_dump_fd = -1;
static int audio_ok;
static int audio_disabled;
#define NCO_TAB 2048
#define AUDIO_BATCH 256
#define AUDIO_RATE 16000
/* ADC sample rate: 75 MHz / (2.5 + 0.5 + 12 = 15? no: SMP=1 6.5 + 0.5 + 12 = 19) */
#define ADC_RATE_HZ 3947368.4210526316
#define CIC_R 16
#define FIR_DEC 5
static int16_t nco_cos_i[NCO_TAB], nco_sin_i[NCO_TAB];
static int nco_ready;
static int16_t audio_out[AUDIO_BATCH * 2];
static int audio_out_n;
/* 4-second stereo ring buffer: never drop samples when the ALSA/pipe
 * consumer is momentarily slower than the ADC DSP burst. */
#define AUDIO_RING_FRAMES (AUDIO_RATE * 4)
static int16_t audio_ring[AUDIO_RING_FRAMES * 2];
static int ar_head, ar_tail, ar_count;
static double audio_silence_acc;
/* lightweight health counters (logged every 10 s to sdr-trace.log) */
static unsigned long long h_adc_bytes, h_audio_frames, h_audio_drops;
static unsigned long long h_audio_eagain, h_audio_maxfill, h_loops;
static double h_last_log, h_loop_last, h_loop_max;

static void audio_ring_reset(void) {
    ar_head = ar_tail = ar_count = 0;
}

static void audio_ring_drain(void) {
    if (!audio_ok || audio_fd < 0)
        return;
    while (ar_count > 0) {
        int chunk = ar_count;
        int cont = AUDIO_RING_FRAMES - ar_head;
        if (chunk > cont) chunk = cont;
        if (chunk > 1024) chunk = 1024;  /* <= PIPE_BUF: atomic, whole frames */
        ssize_t w = write(audio_fd, &audio_ring[ar_head * 2],
                          (size_t)chunk * 2 * sizeof(int16_t));
        if (w > 0) {
            int frames = (int)(w / (ssize_t)(2 * sizeof(int16_t)));
            ar_head += frames;
            if (ar_head >= AUDIO_RING_FRAMES) ar_head -= AUDIO_RING_FRAMES;
            ar_count -= frames;
            if (frames < chunk)
                break;
        } else if (w < 0 && (errno == EAGAIN || errno == EINTR)) {
            if (errno == EAGAIN) h_audio_eagain++;
            break;
        } else {
            audio_ok = 0;
            break;
        }
    }
}

static void audio_ring_push(const int16_t *frames, int n) {
    if (n <= 0 || !audio_ok || audio_fd < 0)
        return;
    if (audio_dump_fd >= 0) {
        const uint8_t *dp = (const uint8_t *)frames;
        size_t left = (size_t)n * 2 * sizeof(int16_t);
        while (left > 0) {
            ssize_t w = write(audio_dump_fd, dp, left);
            if (w > 0) { dp += w; left -= (size_t)w; }
            else if (w < 0 && errno == EINTR) continue;
            else break;
        }
    }
    if (n > AUDIO_RING_FRAMES) {
        frames += (size_t)(n - AUDIO_RING_FRAMES) * 2;
        n = AUDIO_RING_FRAMES;
    }
    if (ar_count + n > AUDIO_RING_FRAMES) {
        int drop = ar_count + n - AUDIO_RING_FRAMES;
        h_audio_drops += (unsigned long long)drop;
        ar_head += drop;
        if (ar_head >= AUDIO_RING_FRAMES) ar_head -= AUDIO_RING_FRAMES;
        ar_count -= drop;
    }
    int first = AUDIO_RING_FRAMES - ar_tail;
    if (first > n) first = n;
    memcpy(&audio_ring[ar_tail * 2], frames, (size_t)first * 2 * sizeof(int16_t));
    if (first < n)
        memcpy(&audio_ring[0], frames + (size_t)first * 2,
               (size_t)(n - first) * 2 * sizeof(int16_t));
    ar_tail += n;
    if (ar_tail >= AUDIO_RING_FRAMES) ar_tail -= AUDIO_RING_FRAMES;
    ar_count += n;
    h_audio_frames += (unsigned long long)n;
    if ((unsigned long long)ar_count > h_audio_maxfill)
        h_audio_maxfill = (unsigned long long)ar_count;
    audio_ring_drain();
}

static void audio_ring_push_zeros(int n) {
    static const int16_t zeros[256 * 2] = {0};
    while (n > 0) {
        int chunk = n > 256 ? 256 : n;
        audio_ring_push(zeros, chunk);
        n -= chunk;
    }
}

/* 5 MS/s -> 250 kHz 2nd-order CIC (R=20), then 64-tap anti-alias FIR
 * decimated by 5 to 50 kHz, then an 81-tap steep channel FIR
 * (~3.5 kHz audio passband, >60 dB stopband by 5.5 kHz / 9 kHz adjacent
 * carrier).  The old 2-pole 4.5 kHz IIR leaked adjacent stations by only
 * -13 dB and aliased at 312.5 kHz multiples, producing the "mirror" of a
 * strong station on nearby frequencies. */
static const float s1_coef[64] = {
    -0.00014761883f, -0.00021577285f, -9.78946466e-05f, 0.000274714391f, 0.000752816015f, 0.000963047371f, 0.00051386833f, -0.000660480604f,
    -0.0020519286f, -0.00268772878f, -0.00167619511f, 0.00105423566f, 0.00432152299f, 0.00602285486f, 0.00428829161f, -0.00108176797f,
    -0.00783015958f, -0.0118958264f, -0.00954315068f, 5.97998832e-18f, 0.0130024092f, 0.0221415125f, 0.0200188678f, 0.00383207997f,
    -0.0213155146f, -0.0427584906f, -0.0449224449f, -0.0166295188f, 0.0423492961f, 0.119007326f, 0.190801976f, 0.234169674f,
    0.234169674f, 0.190801976f, 0.119007326f, 0.0423492961f, -0.0166295188f, -0.0449224449f, -0.0427584906f, -0.0213155146f,
    0.00383207997f, 0.0200188678f, 0.0221415125f, 0.0130024092f, 5.97998832e-18f, -0.00954315068f, -0.0118958264f, -0.00783015958f,
    -0.00108176797f, 0.00428829161f, 0.00602285486f, 0.00432152299f, 0.00105423566f, -0.00167619511f, -0.00268772878f, -0.0020519286f,
    -0.000660480604f, 0.00051386833f, 0.000963047371f, 0.000752816015f, 0.000274714391f, -9.78946466e-05f, -0.00021577285f, -0.00014761883f,
};
static const float s2_coef[81] = {
    4.3563638e-05f, 0.000144192868f, 0.000258663208f, 0.000324574085f, 0.000268209985f, 3.83834677e-05f, -0.000356031978f, -0.00082186538f,
    -0.00118739544f, -0.00124663766f, -0.000836157494f, 7.79835235e-05f, 0.00133708941f, 0.00258488177f, 0.00334129669f, 0.00314947267f,
    0.00175947911f, -0.00071217948f, -0.00371519578f, -0.00634072625f, -0.00754912557f, -0.00650622037f, -0.00293440546f, 0.00264205227f,
    0.00886798479f, 0.0138044431f, 0.0154309728f, 0.0122933105f, 0.00411871131f, -0.0078004654f, -0.0206155156f, -0.0303881157f,
    -0.0329523278f, -0.0249837356f, -0.00500398f, 0.0259630939f, 0.0642979217f, 0.104331608f, 0.139440675f, 0.163445219f,
    0.171972595f, 0.163445219f, 0.139440675f, 0.104331608f, 0.0642979217f, 0.0259630939f, -0.00500398f, -0.0249837356f,
    -0.0329523278f, -0.0303881157f, -0.0206155156f, -0.0078004654f, 0.00411871131f, 0.0122933105f, 0.0154309728f, 0.0138044431f,
    0.00886798479f, 0.00264205227f, -0.00293440546f, -0.00650622037f, -0.00754912557f, -0.00634072625f, -0.00371519578f, -0.00071217948f,
    0.00175947911f, 0.00314947267f, 0.00334129669f, 0.00258488177f, 0.00133708941f, 7.79835235e-05f, -0.000836157494f, -0.00124663766f,
    -0.00118739544f, -0.00082186538f, -0.000356031978f, 3.83834677e-05f, 0.000268209985f, 0.000324574085f, 0.000258663208f, 0.000144192868f,
    4.3563638e-05f,
};

typedef struct {
    uint32_t phase, step;
    uint32_t ci1, ci2, cq1, cq2, pi2, pd1i, pq2, pd1q;
    int cic_cnt;
    float s1i[128], s1q[128];
    int s1pos, s1dec;
    float s2i[162], s2q[162];
    int s2pos;
    float blk_i[2500], blk_q[2500];
    int blk_n;
    int blk_parity;
    double p_tot_sum;
    double p_dft_s, p_tot_s;
    double cnr_smooth;
    float resamp_phase, prev_env;
    int have_prev;
    float dc;
    int out_started;
    float hp_lp;
    float lp_s1, lp_s2;
} audio_dsp_t;
static audio_dsp_t adsp;
static double adsp_target = -1.0;
static int mouse_x = 400, mouse_y = 240;
/* The panel is mounted upside down.  The display is pre-mirrored so the
 * viewer sees a vertical flip only; by default a mouse must have Y inverted,
 * X unchanged.  Set GK_INVERT_X=1 for a 180-degree touch panel. */
static int invert_x = 0, invert_y = 1;
static void input_config(void) {
    const char *e;
    e = getenv("GK_INVERT_X");
    if (e) invert_x = atoi(e) ? 1 : 0;
    e = getenv("GK_INVERT_Y");
    if (e) invert_y = atoi(e) ? 1 : 0;
    e = getenv("GK_FLIP_X");
    if (e) flip_x = atoi(e) ? 1 : 0;
    e = getenv("GK_FLIP_Y");
    if (e) flip_y = atoi(e) ? 1 : 0;
}
static int ui_focus = -1;
static int in_fds[32], in_used[32], n_in;
static int abs_x_max[32], abs_y_max[32];

static double mono_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* Precomputed twiddles for the three FFT sizes used by the SDR.  The
 * iterative recurrence version did four extra multiplies per butterfly;
 * tables cut NR/search/spectrum FFT time substantially. */
static float tw256r[128], tw256i[128];
static float tw512r[256], tw512i[256];
static float tw16kr[8192], tw16ki[8192];
static float tw2048r[1024], tw2048i[1024];
static float tw32kr[16384], tw32ki[16384];
static int tw256ok, tw512ok, tw16kok, tw2048ok, tw32kok;

static void twiddle_init(float *wr, float *wi, int half, int n) {
    for (int i = 0; i < half; i++) {
        double a = -2.0 * M_PI * (double)i / (double)n;
        wr[i] = (float)cos(a);
        wi[i] = (float)sin(a);
    }
}

static void fft(float *re, float *im, int n) {
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    float *twr = NULL, *twi = NULL;
    if (n == 256) {
        if (!tw256ok) { twiddle_init(tw256r, tw256i, 128, 256); tw256ok = 1; }
        twr = tw256r; twi = tw256i;
    } else if (n == 512) {
        if (!tw512ok) { twiddle_init(tw512r, tw512i, 256, 512); tw512ok = 1; }
        twr = tw512r; twi = tw512i;
    } else if (n == 16384) {
        if (!tw16kok) { twiddle_init(tw16kr, tw16ki, 8192, 16384); tw16kok = 1; }
        twr = tw16kr; twi = tw16ki;
    } else if (n == 2048) {
        if (!tw2048ok) { twiddle_init(tw2048r, tw2048i, 1024, 2048); tw2048ok = 1; }
        twr = tw2048r; twi = tw2048i;
    } else if (n == 32768) {
        if (!tw32kok) { twiddle_init(tw32kr, tw32ki, 16384, 32768); tw32kok = 1; }
        twr = tw32kr; twi = tw32ki;
    }
    if (twr) {
        for (int len = 2; len <= n; len <<= 1) {
            int half = len >> 1;
            int step = n / len;
            for (int i = 0; i < n; i += len) {
                int ti = 0;
                for (int j = 0; j < half; j++, ti += step) {
                    int a = i + j, b = a + half;
                    float cr = twr[ti], ci = twi[ti];
                    float xr = re[b] * cr - im[b] * ci;
                    float xi = re[b] * ci + im[b] * cr;
                    re[b] = re[a] - xr;
                    im[b] = im[a] - xi;
                    re[a] += xr;
                    im[a] += xi;
                }
            }
        }
        return;
    }
    for (int len = 2; len <= n; len <<= 1) {
        double ang = -2.0 * M_PI / len;
        float wr = (float)cos(ang), wi = (float)sin(ang);
        for (int i = 0; i < n; i += len) {
            float cr = 1, ci = 0;
            for (int j = 0; j < len / 2; j++) {
                int a = i + j, b = i + j + len / 2;
                float xr = re[b] * cr - im[b] * ci;
                float xi = re[b] * ci + im[b] * cr;
                re[b] = re[a] - xr;
                im[b] = im[a] - xi;
                re[a] += xr;
                im[a] += xi;
                float nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
}

static void spectrum_update(const int16_t *s, int n) {
    static float re[NFFT], im[NFFT];
    static int init;
    static double sumw2;
    if (!init) {
        for (int i = 0; i < NFFT; i++) {
            win[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / (NFFT - 1));
            sumw2 += (double)win[i] * win[i];
        }
        init = 1;
    }
    double mean = 0;
    for (int i = 0; i < n; i++) mean += s[i];
    mean /= n;
    for (int i = 0; i < NFFT; i++) {
        re[i] = (float)(s[i] - mean) * win[i];
        im[i] = 0;
    }
    fft(re, im, NFFT);
    for (int i = 0; i <= NFFT / 2; i++) {
        double p = ((double)re[i] * re[i] + (double)im[i] * im[i]) /
                   ((double)NFFT * sumw2);
        psd[i] = (float)p;
        spec_db[i] = (float)(10.0 * log10(p + 1e-30));
    }
    int lo = (int)(100e3 / fs_cur * NFFT);
    int hi = (int)(1700e3 / fs_cur * NFFT);
    if (lo < 0) lo = 0;
    if (hi > NFFT / 2) hi = NFFT / 2;
    float peak = -200;
    int pk = lo;
    for (int i = lo; i <= hi; i++) {
        if (spec_db[i] > peak) { peak = spec_db[i]; pk = i; }
    }
    g_peak_db = peak;
    double delta = 0.0;
    if (pk > lo && pk < hi) {
        double y0 = spec_db[pk - 1], y1 = spec_db[pk], y2 = spec_db[pk + 1];
        double den = y0 - 2.0 * y1 + y2;
        if (fabs(den) > 1e-6) {
            delta = 0.5 * (y0 - y2) / den;
            if (delta < -0.5) delta = -0.5;
            if (delta > 0.5) delta = 0.5;
        }
    }
    g_peak_hz = ((double)pk + delta) * fs_cur / NFFT;
    disp_max = peak + 6.0f;
    disp_min = peak - 55.0f;
    if (disp_min < -120) disp_min = -120;

    /* wideband RF level (relative to the first frame) */
    double rf = 0;
    for (int i = lo; i <= hi; i++) rf += psd[i];
    g_rf_db = (float)(10.0 * log10(rf + 1e-30));
    if (!g_rf_have) { g_rf_base = g_rf_db; g_rf_have = 1; }
    g_rf_delta = g_rf_db - g_rf_base;

    /* peak local CNR */
    int pn0 = pk + (int)(10e3 / fs_cur * NFFT);
    int pn1 = pk + (int)(25e3 / fs_cur * NFFT);
    if (pn0 < 1) pn0 = 1;
    if (pn1 > NFFT / 2) pn1 = NFFT / 2;
    float tmp[64];
    int tm = 0;
    for (int i = pn0; i <= pn1 && tm < 64; i++) tmp[tm++] = spec_db[i];
    float pn = peak;
    if (tm > 2) {
        for (int i = 0; i < tm; i++)
            for (int j = i + 1; j < tm; j++)
                if (tmp[j] < tmp[i]) { float t = tmp[i]; tmp[i] = tmp[j]; tmp[j] = t; }
        pn = tmp[tm / 2];
    }
    g_peak_cnr = peak - pn;

    /* first-frame target baseline; success when improved by 3 dB or CNR>=6 */
    if (!g_target_have) { g_target_base = g_cnr; g_target_have = 1; }
    if (g_cnr > g_best_cnr) g_best_cnr = g_cnr;
    int ok = (g_cnr >= 6.0f) ||
             ((g_cnr - g_target_base) >= 3.0f && g_cnr > 0.0f);
    if (ok) g_lock_count++; else g_lock_count = 0;
    g_locked = (g_lock_count >= 3);
    g_last_data_s = mono_s();
    g_have_data = 1;
    spec_ready = 1;
}

/* ---------------- waterfall ---------------- */
static uint8_t wf[WF_ROWS][WF_COLS];
static int wf_count;
static int wf_cache_dirty = 1;

static uint16_t wf_color(uint8_t v) {
    int r, g, b;
    if (v < 85) {
        r = 0; g = v * 3; b = 80 + v * 2;
    } else if (v < 170) {
        r = (v - 85) * 3; g = 255; b = 255 - (v - 85) * 3;
    } else {
        r = 255; g = 255 - (v - 170) * 3; b = 0;
    }
    return rgb565(r, g, b);
}

static void waterfall_push(void) {
    if (!spec_ready) return;
    memmove(&wf[1][0], &wf[0][0], (WF_ROWS - 1) * WF_COLS);
    double span = disp_max - disp_min;
    if (span < 1) span = 1;
    for (int x = 0; x < WF_COLS; x++) {
        double f = 100e3 + (double)x / (WF_COLS - 1) * 1600e3;
        int b = (int)lround(f / fs_cur * NFFT);
        int b2 = (int)lround((f + 1600e3 / WF_COLS) / fs_cur * NFFT);
        if (b < 1) b = 1;
        if (b2 > NFFT / 2) b2 = NFFT / 2;
        float mx = -200;
        for (int i = b; i <= b2; i++)
            if (spec_db[i] > mx) mx = spec_db[i];
        float t = (mx - disp_min) / span;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        wf[0][x] = (uint8_t)(t * 255);
    }
    if (wf_count < WF_ROWS) wf_count++;
    wf_cache_dirty = 1;
}

#define WF_CACHE_W 1160
#define WF_CACHE_H 114
static uint16_t wf_cache[WF_CACHE_H][WF_CACHE_W];

static void waterfall_cache_render(void) {
    static uint16_t pal[256];
    static int pal_ready;
    if (!pal_ready) {
        for (int i = 0; i < 256; i++)
            pal[i] = wf_color((uint8_t)i);
        pal_ready = 1;
    }
    for (int y = 0; y < WF_CACHE_H; y++)
        for (int x = 0; x < WF_CACHE_W; x++)
            wf_cache[y][x] = C_PANEL;
    int rh = WF_CACHE_H / WF_ROWS;
    if (rh < 1) rh = 1;
    for (int r = 0; r < WF_ROWS; r++) {
        int y = r * rh;
        int ymax = y + rh;
        if (ymax > WF_CACHE_H) ymax = WF_CACHE_H;
        const uint8_t *wr = wf[r];
        for (int x = 0; x < WF_COLS; x++) {
            int a = x * WF_CACHE_W / WF_COLS;
            int b = (x + 1) * WF_CACHE_W / WF_COLS;
            uint16_t c = pal[wr[x]];
            for (int yy = y; yy < ymax; yy++)
                for (int xx = a; xx < b; xx++)
                    wf_cache[yy][xx] = c;
        }
    }
    wf_cache_dirty = 0;
}

static void waterfall_draw(int x0, int y0, int x1, int y1) {
    (void)x1; (void)y1;
    if (wf_cache_dirty)
        waterfall_cache_render();
    for (int y = 0; y < WF_CACHE_H; y++) {
        uint16_t *dst = canvas + (size_t)(y0 + y) * W + x0;
        const uint16_t *src = wf_cache[y];
        int n = WF_CACHE_W;
        if (x0 + n > W) n = W - x0;
        for (int x = 0; x < n; x++)
            dst[x] = src[x];
    }
}

/* ---------------- ADC via adc_capture FIFO ---------------- */
#define ADC_FIFO "/run/gk-adc.fifo"
#define ADC_CAPTURE "/root/adc/adc_capture"

struct adc_state {
    int ok;
    char err[160];
    uint64_t overruns;
    uint64_t lost;
    unsigned rate;
    int fifo_fd;
    pid_t child;
};

static struct adc_state adc = { .fifo_fd = -1, .child = -1 };
static uint8_t adc_rbuf[65536] __attribute__((aligned(16)));

static void wait_child(pid_t pid, const char *what) {
    if (pid <= 0)
        return;
    for (int i = 0; i < 400; i++) {         /* 2 s graceful, 5 ms poll */
        if (waitpid(pid, NULL, WNOHANG) == pid)
            return;
        usleep(5000);
    }
    kill(pid, SIGKILL);
    for (int i = 0; i < 200; i++) {         /* 1 s after SIGKILL, 5 ms poll */
        if (waitpid(pid, NULL, WNOHANG) == pid)
            return;
        usleep(5000);
    }
    fprintf(stderr, "%s: pid %d did not exit\n", what, (int)pid);
}

static void adc_close(void) {
    if (adc.fifo_fd >= 0)
        close(adc.fifo_fd);
    if (adc.child > 0) {
        kill(adc.child, SIGTERM);
        wait_child(adc.child, "adc_capture");
    }
    unlink(ADC_FIFO);
    memset(&adc, 0, sizeof(adc));
    adc.fifo_fd = -1;
    adc.child = -1;
}

/*
 * Let the known-good adc_capture tool own /dev/mp135-adc0 and write samples
 * into a FIFO.  The dashboard only reads the FIFO.  This avoids the driver's
 * broken mmap data-ring path (external abort) and the unstable direct
 * read()/poll path that could hang the board.
 */

/* ---------------- PWM audio / AM product detector ---------------- */
#define AUDIO_FIFO "/run/v10-sdr-audio.fifo"

static void audio_flush(void) {
    if (!audio_out_n)
        return;
    audio_ring_push(audio_out, audio_out_n);
    audio_out_n = 0;
}

static void audio_close(void) {
    audio_out_n = 0;
    if (audio_dump_fd >= 0) {
        close(audio_dump_fd);
        audio_dump_fd = -1;
    }
    if (audio_fd >= 0) {
        close(audio_fd);
        audio_fd = -1;
    }
    if (audio_pid > 0) {
        /* aplay takes ~100 ms to handle SIGTERM; a hard kill closes the
           PCM fd immediately and cuts SDR exit latency. */
        kill(audio_pid, SIGKILL);
        wait_child(audio_pid, "aplay");
        audio_pid = -1;
    }
    audio_ok = 0;
    unlink(AUDIO_FIFO);
}

static int file_has_str(const char *path, const char *needle)
{
    char buf[2048];
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    int n = (int)read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[n] = 0;
    return strstr(buf, needle) != NULL;
}

static void kill_audio_loops(void)
{
    DIR *d = opendir("/proc");
    if (!d)
        return;
    pid_t self = getpid();
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9')
            continue;
        pid_t pid = (pid_t)atoi(e->d_name);
        if (pid <= 1 || pid == self)
            continue;
        char path[64];
        snprintf(path, sizeof(path), "/proc/%s/cmdline", e->d_name);
        int fd = open(path, O_RDONLY);
        if (fd < 0)
            continue;
        char buf[512];
        int n = (int)read(fd, buf, sizeof(buf));
        close(fd);
        if (n <= 0)
            continue;
        /* cmdline is NUL separated; turn into text for substring checks */
        for (int i = 0; i < n; i++) if (!buf[i]) buf[i] = ' ';
        int match = 0;
        if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
        buf[n] = 0;
        if (strstr(buf, "/root/pwm_wav_loop.sh") ||
            strstr(buf, "/root/pwm_mp3_loop.sh") ||
            strstr(buf, "/usr/bin/aplay") ||
            strstr(buf, "/usr/bin/mpg123"))
            match = 1;
        if (match)
            kill(pid, SIGKILL);
    }
    closedir(d);
}

static int audio_open(void) {
    audio_close();
    if (!file_has_str("/proc/asound/cards", "PWMDAC"))
        system("/root/pwm-dac-load.sh >/dev/null 2>&1");
    kill_audio_loops();
    if (access("/usr/bin/aplay", X_OK) != 0)
        return -1;
    unlink(AUDIO_FIFO);
    if (mkfifo(AUDIO_FIFO, 0666) < 0)
        return -1;
    pid_t pid = fork();
    if (pid < 0) {
        unlink(AUDIO_FIFO);
        return -1;
    }
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        execl("/usr/bin/aplay", "aplay", "-q", "-D", "hw:PWMDAC,0",
              "-f", "S16_LE", "-r", "16000", "-c", "2", "-B", "500000",
              AUDIO_FIFO, (char *)NULL);
        _exit(127);
    }
    int fd = open(AUDIO_FIFO, O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        kill(pid, SIGTERM);
        wait_child(pid, "aplay");
        unlink(AUDIO_FIFO);
        return -1;
    }
    int psz = fcntl(fd, F_SETPIPE_SZ, 1 << 20);
    if (psz < 0)
        psz = fcntl(fd, F_SETPIPE_SZ, 64 << 10);
    setpriority(PRIO_PROCESS, pid, -10);
    fprintf(stderr, "audio: pipe %d bytes\n", psz);
    audio_fd = fd;
    audio_pid = pid;
    audio_ok = 1;
    audio_ring_reset();
    audio_silence_acc = 0.0;
    const char *dump_path = getenv("SDR_AUDIO_DUMP");
    if (dump_path && *dump_path) {
        audio_dump_fd = open(dump_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (audio_dump_fd >= 0)
            fprintf(stderr, "audio: dump -> %s\n", dump_path);
    }
    fprintf(stderr, "audio: %s -> aplay hw:PWMDAC,0 16k stereo\n", AUDIO_FIFO);
    return 0;
}

static void nco_init(void) {
    if (nco_ready)
        return;
    for (int i = 0; i < NCO_TAB; i++) {
        double a = 2.0 * M_PI * (double)i / (double)NCO_TAB;
        nco_cos_i[i] = (int16_t)lround(cos(a) * 2048.0);
        nco_sin_i[i] = (int16_t)lround(sin(a) * 2048.0);
    }
    nco_ready = 1;
}

/* Lightweight 512-point spectral noise reduction for weak AM stations.
 * 50% overlap, sqrt-Hann analysis/synthesis, slow noise-floor tracking and
 * gentle spectral subtraction.  Adds ~10 ms latency; all state is reset on
 * retune. */
#define NR_N 256
#define NR_HOP 128
static float nr_win[NR_N];
static int nr_win_ready;
static float nr_hist[NR_HOP];
static float nr_new[NR_HOP];
static int nr_fill;
static float nr_ola[NR_HOP];
static float nr_noise[NR_N / 2 + 1];
static float nr_prev_gain[NR_N / 2 + 1];
static int nr_started;

static void nr_reset(void) {
    memset(nr_hist, 0, sizeof(nr_hist));
    memset(nr_new, 0, sizeof(nr_new));
    memset(nr_ola, 0, sizeof(nr_ola));
    memset(nr_noise, 0, sizeof(nr_noise));
    for (int i = 0; i <= NR_N / 2; i++)
        nr_prev_gain[i] = 1.0f;
    nr_fill = 0;
    nr_started = 0;
}

static void nr_init(void) {
    if (nr_win_ready)
        return;
    for (int i = 0; i < NR_N; i++) {
        float h = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)i / (float)(NR_N - 1));
        nr_win[i] = sqrtf(h);
    }
    nr_win_ready = 1;
}

static void nr_process_frame(float *out) {
    static float re[NR_N], im[NR_N];
    nr_init();
    for (int i = 0; i < NR_HOP; i++) {
        re[i] = nr_hist[i] * nr_win[i];
        im[i] = 0.0f;
        re[i + NR_HOP] = nr_new[i] * nr_win[i + NR_HOP];
        im[i + NR_HOP] = 0.0f;
    }
    fft(re, im, NR_N);
    for (int k = 0; k <= NR_N / 2; k++) {
        float p = re[k] * re[k] + im[k] * im[k];
        float nz = nr_noise[k];
        if (!nr_started) {
            nz = p;
        } else if (p < nz) {
            nz += 0.10f * (p - nz);
        } else {
            nz += 0.0015f * (p - nz);
        }
        nr_noise[k] = nz;
        float nr_alpha = (g_cnr < 18.0f) ? 1.9f : 1.2f;
        float nr_floor = (g_cnr < 18.0f) ? 0.08f : 0.18f;
        float g = 1.0f - nr_alpha * nz / (p + 1e-12f);
        if (g < nr_floor) g = nr_floor;
        float gs = 0.65f * g + 0.35f * nr_prev_gain[k];
        nr_prev_gain[k] = gs;
        float gm = sqrtf(gs);
        re[k] *= gm;
        im[k] *= gm;
        if (k > 0 && k < NR_N / 2) {
            int kk = NR_N - k;
            re[kk] *= gm;
            im[kk] *= gm;
        }
    }
    nr_started = 1;
    for (int i = 0; i < NR_N; i++)
        im[i] = -im[i];
    fft(re, im, NR_N);
    const float inv = 1.0f / (float)NR_N;
    for (int i = 0; i < NR_HOP; i++) {
        float y = re[i] * inv * nr_win[i];
        out[i] = nr_ola[i] + y;
        nr_ola[i] = re[i + NR_HOP] * inv * nr_win[i + NR_HOP];
    }
    memcpy(nr_hist, nr_new, sizeof(nr_hist));
}

static void audio_dsp_reset(double target_hz) {
    memset(&adsp, 0, sizeof(adsp));
    adsp.step = (uint32_t)llround(target_hz / fs_cur * 4294967296.0);
    adsp_target = target_hz;
    g_cnr = -30.0f;
    nr_reset();
}

#ifdef __ARM_NEON
static inline float hsum4_f32(float32x4_t v) {
    float32x2_t s = vadd_f32(vget_low_f32(v), vget_high_f32(v));
    s = vpadd_f32(s, s);
    return vget_lane_f32(s, 0);
}
static inline void fir64_neon(const float *ri, const float *rq, int p, float *yi, float *yq) {
    float32x4_t ai = vdupq_n_f32(0.0f), aq = vdupq_n_f32(0.0f);
    for (int k = 0; k < 32; k += 4) {
        float32x4_t a = vld1q_f32(ri + p + k);
        float32x4_t b = vld1q_f32(ri + p + 60 - k);
        b = vrev64q_f32(b);
        b = vextq_f32(b, b, 2);
        float32x4_t c = vaddq_f32(a, b);
        float32x4_t h = vld1q_f32(s1_coef + k);
        ai = vmlaq_f32(ai, c, h);
        a = vld1q_f32(rq + p + k);
        b = vld1q_f32(rq + p + 60 - k);
        b = vrev64q_f32(b);
        b = vextq_f32(b, b, 2);
        c = vaddq_f32(a, b);
        aq = vmlaq_f32(aq, c, h);
    }
    *yi = hsum4_f32(ai);
    *yq = hsum4_f32(aq);
}
static inline void fir81_neon(const float *ri, const float *rq, int p, float *yi, float *yq) {
    float32x4_t ai = vdupq_n_f32(0.0f), aq = vdupq_n_f32(0.0f);
    for (int k = 0; k < 40; k += 4) {
        float32x4_t a = vld1q_f32(ri + p + k);
        float32x4_t b = vld1q_f32(ri + p + 77 - k);
        b = vrev64q_f32(b);
        b = vextq_f32(b, b, 2);
        float32x4_t c = vaddq_f32(a, b);
        float32x4_t h = vld1q_f32(s2_coef + k);
        ai = vmlaq_f32(ai, c, h);
        a = vld1q_f32(rq + p + k);
        b = vld1q_f32(rq + p + 77 - k);
        b = vrev64q_f32(b);
        b = vextq_f32(b, b, 2);
        c = vaddq_f32(a, b);
        aq = vmlaq_f32(aq, c, h);
    }
    float m = s2_coef[40];
    *yi = hsum4_f32(ai) + m * ri[p + 40];
    *yq = hsum4_f32(aq) + m * rq[p + 40];
}
#endif

/* High-quality AM broadcast audio chain.  All arithmetic is single
 * precision where possible; the CIC integrators use modulo-32-bit
 * arithmetic and the FIRs are symmetric windowed-sinc designs. */
static void audio_process_raw(const uint8_t *buf, int bytes) {
    if (bytes < 2)
        return;
    if (g_target_hz != adsp_target)
        audio_dsp_reset(g_target_hz);
    nco_init();

    audio_dsp_t *d = &adsp;
    const int16_t *s = (const int16_t *)(const void *)buf;
    const int16_t *cost = nco_cos_i;
    const int16_t *sint = nco_sin_i;
    int ns = bytes >> 1;
    const float agc_scale = 18000.0f * ((float)g_audio_vol / 60.0f);
    const int mute = g_mute;
    int outn = audio_out_n;

    uint32_t phase = d->phase, step = d->step;
    uint32_t ci1 = d->ci1, ci2 = d->ci2, cq1 = d->cq1, cq2 = d->cq2;
    uint32_t pi2 = d->pi2, pd1i = d->pd1i, pq2 = d->pq2, pd1q = d->pd1q;
    int cic_cnt = d->cic_cnt;

    int si = 0;
    while (si < ns) {
        int take = CIC_R - cic_cnt;
        if (take > ns - si) take = ns - si;
        if (take == CIC_R) {
            for (int k = 0; k < CIC_R; k++) {
                int32_t x = (int32_t)s[si + k] - 2048;
                uint32_t idx = (phase >> 21);
                phase += step;
                int32_t mi = x * (int32_t)cost[idx];
                int32_t mq = -x * (int32_t)sint[idx];
                ci1 += (uint32_t)mi; ci2 += ci1;
                cq1 += (uint32_t)mq; cq2 += cq1;
            }
        } else {
            for (int k = 0; k < take; k++) {
                int32_t x = (int32_t)s[si + k] - 2048;
                uint32_t idx = (phase >> 21);
                phase += step;
                int32_t mi = x * (int32_t)cost[idx];
                int32_t mq = -x * (int32_t)sint[idx];
                ci1 += (uint32_t)mi; ci2 += ci1;
                cq1 += (uint32_t)mq; cq2 += cq1;
            }
        }
        si += take;
        cic_cnt += take;
        if (cic_cnt < CIC_R)
            break;
        cic_cnt = 0;

        uint32_t d1i = ci2 - pi2; pi2 = ci2;
        uint32_t d2i = d1i - pd1i; pd1i = d1i;
        uint32_t d1q = cq2 - pq2; pq2 = cq2;
        uint32_t d2q = d1q - pd1q; pd1q = d1q;
        float I = (float)(int32_t)d2i * (1.0f / ((float)(CIC_R * CIC_R) * 2048.0f));
        float Q = (float)(int32_t)d2q * (1.0f / ((float)(CIC_R * CIC_R) * 2048.0f));

        int p = d->s1pos - 1;
        if (p < 0) p = 63;
        d->s1pos = p;
        d->s1i[p] = d->s1i[p + 64] = I;
        d->s1q[p] = d->s1q[p + 64] = Q;
        if (++d->s1dec < 5)
            continue;
        d->s1dec = 0;

        float ai, aq;
#ifdef __ARM_NEON
        fir64_neon(d->s1i, d->s1q, p, &ai, &aq);
#else
        ai = 0.0f; aq = 0.0f;
        for (int k = 0; k < 32; k++) {
            float c = s1_coef[k];
            ai += c * (d->s1i[p + k] + d->s1i[p + 63 - k]);
            aq += c * (d->s1q[p + k] + d->s1q[p + 63 - k]);
        }
#endif

        p = d->s2pos - 1;
        if (p < 0) p = 80;
        d->s2pos = p;
        d->s2i[p] = d->s2i[p + 81] = ai;
        d->s2q[p] = d->s2q[p + 81] = aq;
        float bi, bq;
#ifdef __ARM_NEON
        fir81_neon(d->s2i, d->s2q, p, &bi, &bq);
#else
        bi = 0.0f; bq = 0.0f;
        for (int k = 0; k < 40; k++) {
            float c = s2_coef[k];
            bi += c * (d->s2i[p + k] + d->s2i[p + 80 - k]);
            bq += c * (d->s2q[p + k] + d->s2q[p + 80 - k]);
        }
        bi += s2_coef[40] * d->s2i[p + 40];
        bq += s2_coef[40] * d->s2q[p + 40];
#endif

        /* Narrowband carrier CNR: 50 ms block DFT bank, 13 bins
         * -60..+60 Hz step 10 Hz, 20 Hz resolution.  This handles the
         * +/-40 Hz carrier offsets seen on real MW stations without the
         * nulls of a 3-bin 50 ms bank. */
        int bn = d->blk_n;
        d->blk_i[bn] = bi;
        d->blk_q[bn] = bq;
        d->p_tot_sum += (double)bi * bi + (double)bq * bq;
        d->blk_n = bn + 1;
        if (d->blk_n >= 2500) {
            int do_cnr = ((d->blk_parity & 1) == 0);
            d->blk_parity++;
            float pmax = 0.0f;
            if (do_cnr) {
            float fir_out_rate = (float)(fs_cur / ((double)CIC_R * FIR_DEC));
            for (int b = 0; b < 9; b++) {
                float fr = -40.0f + 10.0f * (float)b;
                float ang = -2.0f * (float)M_PI * fr / fir_out_rate;
                float sr = cosf(ang), si2 = sinf(ang);
                float pr = 1.0f, pi = 0.0f, ar = 0.0f, ai2 = 0.0f;
                for (int n = 0; n < 2500; n++) {
                    float zr = d->blk_i[n], zi = d->blk_q[n];
                    ar += zr * pr - zi * pi;
                    ai2 += zr * pi + zi * pr;
                    float nr = pr * sr - pi * si2;
                    pi = pr * si2 + pi * sr;
                    pr = nr;
                }
                float pw = ar * ar + ai2 * ai2;
                if (pw > pmax) pmax = pw;
            }
            }
            if (do_cnr) {
            double pdft = (double)pmax / (2500.0 * 2500.0);
            double ptot = d->p_tot_sum / 2500.0;
            if (d->p_tot_s <= 0.0) {
                d->p_tot_s = ptot;
                d->p_dft_s = pdft;
            } else {
                d->p_tot_s = d->p_tot_s * 0.7 + ptot * 0.3;
                d->p_dft_s = d->p_dft_s * 0.7 + pdft * 0.3;
            }
            double pn_tot = d->p_tot_s - d->p_dft_s;
            if (pn_tot < 0.0) pn_tot = 0.0;
            double pn_bin = pn_tot * (20.0 / 8654.639);
            double pcar = d->p_dft_s - pn_bin;
            if (pcar < 0.0) pcar = 0.0;
            /* Carrier-to-noise over the full channel bandwidth (not the
               ～20 Hz DFT bin).  The old bin-referred CNR was ~26 dB more
               optimistic and made SEARCH lock onto unmodulated spurs. */
            double cnr = pcar / (pn_tot + 1e-12);
            d->cnr_smooth = d->cnr_smooth <= 0.0 ? cnr : d->cnr_smooth * 0.7 + cnr * 0.3;
            float db = cnr > 1e-6 ? 10.0f * log10f((float)cnr) : -30.0f;
            if (db < -30.0f) db = -30.0f;
            if (db > 60.0f) db = 60.0f;
            g_cnr = db;
            }
            d->blk_n = 0;
            d->p_tot_sum = 0.0;
        }

        float env = sqrtf(bi * bi + bq * bq);
        if (!d->have_prev) {
            d->prev_env = env;
            d->have_prev = 1;
        }
        while (d->resamp_phase < 1.0f) {
            float out = d->prev_env + (env - d->prev_env) * d->resamp_phase;
            if (!d->out_started) {
                d->dc = out;
                d->out_started = 1;
            } else {
                d->dc += (out - d->dc) * 0.0024f;
            }
            float ac = out - d->dc;
            if (g_search_measure) {
                double ph = g_demod_phase;
                g_demod_ac2 += (double)ac * ac;
                g_demod_dcsum += d->dc;
                g_demod_re += (double)ac * cos(ph);
                g_demod_im += (double)ac * sin(ph);
                g_demod_n++;
                g_demod_phase += 2.0 * M_PI * 1000.0 / (double)AUDIO_RATE;
                if (g_demod_phase >= 2.0 * M_PI) g_demod_phase -= 2.0 * M_PI;
            }
            /* 150 Hz first-order high-pass removes rumble/low-frequency noise. */
            float hp_alpha = 0.0572f;
            d->hp_lp += hp_alpha * (ac - d->hp_lp);
            float ac_hp = ac - d->hp_lp;
            /* 3 kHz 2nd-order low-pass for weak stations; strong stations
               keep the full ~3.5 kHz channel bandwidth. */
            {
                const float b0 = 0.18669f, b1 = 0.37339f, b2 = 0.18669f;
                const float a1 = -0.46294f, a2 = 0.20972f;
                float x = ac_hp;
                float y = b0 * x + d->lp_s1;
                d->lp_s1 = b1 * x - a1 * y + d->lp_s2;
                d->lp_s2 = b2 * x - a2 * y;
                if (g_cnr < 20.0f)
                    ac_hp = y;
            }
            float gain = agc_scale / (d->dc + 0.75f);
            if (gain > 30000.0f) gain = 30000.0f;
            float vf = ac_hp * gain;
            if (vf > 30000.0f) vf = 30000.0f;
            if (vf < -30000.0f) vf = -30000.0f;
            nr_new[nr_fill++] = vf;
            if (nr_fill >= NR_HOP) {
                float nrout[NR_HOP];
                nr_process_frame(nrout);
                nr_fill = 0;
                for (int ni = 0; ni < NR_HOP; ni++) {
                    int v = (int)nrout[ni];
                    if (mute || g_search_mute_out)
                        v = 0;
                    if (v > 30000) v = 30000;
                    if (v < -30000) v = -30000;
                    audio_out[outn * 2] = (int16_t)v;
                    audio_out[outn * 2 + 1] = (int16_t)v;
                    if (++outn >= AUDIO_BATCH) {
                        audio_out_n = outn;
                        audio_flush();
                        outn = 0;
                    }
                }
            }
            d->resamp_phase += (float)(fs_cur / ((double)CIC_R * FIR_DEC) / (double)AUDIO_RATE);
        }
        d->resamp_phase -= 1.0f;
        d->prev_env = env;
    }
    d->phase = phase;
    d->step = step;
    d->ci1 = ci1; d->ci2 = ci2; d->cq1 = cq1; d->cq2 = cq2;
    d->pi2 = pi2; d->pd1i = pd1i; d->pq2 = pq2; d->pd1q = pd1q;
    d->cic_cnt = cic_cnt;
    audio_out_n = outn;
    audio_flush();
}

#define SEARCH_BLOCKS 4
#define SEARCH_N 99072
#define SEARCH_DEC 6
#define SEARCH_NFFT 16384
#define SEARCH_DISCARD 128
#define SEARCH_TOTAL (SEARCH_BLOCKS * SEARCH_N)
#define SEARCH_MAX_BC 40
#define SEARCH_MAX_GEN 8
#define SEARCH_GEN_TEST 3
#define SEARCH_VERIFY_TRY 12

static int16_t search_buf[SEARCH_TOTAL];
static uint32_t search_fill;
static int g_search_pair, g_search_half;
static int search_chunk_pos;
static uint32_t sdec_phase, sdec_step;
static uint64_t sdec_ci[8], sdec_cq[8], sdec_pi[8], sdec_pq[8];
static int sdec_decn, sdec_outn, sdec_cnt;
static float search_dec_i[SEARCH_NFFT], search_dec_q[SEARCH_NFFT];
static double search_pacc[SEARCH_NFFT];
static float search_win[SEARCH_NFFT];
static double search_sumw2;
static int search_win_ready;

static double g_bc_hz[SEARCH_MAX_BC], g_bc_cnr[SEARCH_MAX_BC];
static int g_bc_count;
static double g_gen_hz[SEARCH_MAX_GEN], g_gen_cnr[SEARCH_MAX_GEN];
static int g_gen_count;
static int g_bc_cycle;
static double g_bc_scan_time;
static int g_bc_results_valid;
static int g_search_gen_idx;
static int g_search_gen_found;
static double g_search_gen_found_hz;
static double g_search_phase_start;
static int g_search_verify_tries;
static double g_search_retry_after;

static int is_bc_channel(double f) {
    long k = lround(f / 9000.0);
    if (k < 59 || k > 178)
        return 0;
    return fabs(f - (double)k * 9000.0) <= 200.0;
}

static void search_win_init(void) {
    if (search_win_ready)
        return;
    search_sumw2 = 0.0;
    for (int i = 0; i < SEARCH_NFFT; i++) {
        double w = 0.5 - 0.5 * cos(2.0 * M_PI * (double)i / (double)(SEARCH_NFFT - 1));
        search_win[i] = (float)w;
        search_sumw2 += w * w;
    }
    search_win_ready = 1;
}

static void search_feed(const uint8_t *buf, int ns) {
    if (g_search_state != 1 || ns <= 0)
        return;
    int room = (int)SEARCH_TOTAL - (int)search_fill;
    if (room <= 0)
        return;
    int take = ns < room ? ns : room;
    memcpy(search_buf + search_fill, buf, (size_t)take * 2);
    search_fill += (uint32_t)take;
    if (search_fill >= SEARCH_TOTAL) {
        g_search_state = 2;
        g_search_pair = 0;
        g_search_half = 0;
    }
}

static void add_cand(double *hz, double *cnr, int *n, int max, double f, double c) {
    for (int i = 0; i < *n; i++) {
        if (fabs(hz[i] - f) < 1000.0) {
            if (c > cnr[i])
                cnr[i] = c;
            return;
        }
    }
    if (*n < max) {
        hz[*n] = f;
        cnr[*n] = c;
        (*n)++;
    } else {
        int min = 0;
        for (int i = 1; i < *n; i++)
            if (cnr[i] < cnr[min])
                min = i;
        if (c > cnr[min]) {
            hz[min] = f;
            cnr[min] = c;
        }
    }
}

static void sort_cands(double *hz, double *cnr, int n) {
    for (int i = 0; i < n; i++) {
        int best = i;
        for (int j = i + 1; j < n; j++)
            if (cnr[j] > cnr[best])
                best = j;
        if (best != i) {
            double t = hz[i]; hz[i] = hz[best]; hz[best] = t;
            t = cnr[i]; cnr[i] = cnr[best]; cnr[best] = t;
        }
    }
}

/* Decimate one 54 ms block of one MW sub-band (LO 800 kHz / 1400 kHz)
 * with an 8th-order CIC, R=8 -> 625 kS/s complex, then FFT 32768
 * (19.07 Hz bins).  The high-order CIC rejects the 500 kHz / 1 MHz /
 * 2 MHz board spurs that alias with a low-order decimator. */
static void search_decimate_init(int sub, int blk) {
    (void)blk;
    const double lo = sub ? 1400000.0 : 800000.0;
    sdec_phase = 0;
    sdec_step = (uint32_t)llround(lo / fs_cur * 4294967296.0);
    memset(sdec_ci, 0, sizeof(sdec_ci));
    memset(sdec_cq, 0, sizeof(sdec_cq));
    memset(sdec_pi, 0, sizeof(sdec_pi));
    memset(sdec_pq, 0, sizeof(sdec_pq));
    sdec_decn = 0;
    sdec_outn = 0;
    sdec_cnt = 0;
}

/* Process a chunk of one 54 ms search block.  Splitting the 8th-order CIC
 * into ~32k-sample chunks keeps each main-loop pause short enough that the
 * 1 MB ADC ring never overruns while SEARCH is running. */
static int search_decimate_chunk(int blk, int n) {
    const uint16_t *sb = (const uint16_t *)(const void *)(search_buf + (size_t)blk * SEARCH_N);
    int end = search_chunk_pos + n;
    if (end > SEARCH_N) end = SEARCH_N;
    /* 4th-order CIC R=6 with NCO amplitude 128 (table >> 4): max
       |x*cost|*6^4 = 2048*128*1296 = 3.4e8, safely inside int32. */
    const double scale = 1296.0 * 128.0;
    uint32_t ci0 = sdec_ci[0], ci1 = sdec_ci[1], ci2 = sdec_ci[2], ci3 = sdec_ci[3];
    uint32_t cq0 = sdec_cq[0], cq1 = sdec_cq[1], cq2 = sdec_cq[2], cq3 = sdec_cq[3];
    uint32_t phase = sdec_phase, step = sdec_step;
    int decn = sdec_decn, outn = sdec_outn, cnt = sdec_cnt;
    const int16_t *cost = nco_cos_i;
    const int16_t *sint = nco_sin_i;
    for (int pos = search_chunk_pos; pos < end; pos++) {
        int32_t x = (int32_t)sb[pos] - 2048;
        uint32_t idx = phase >> 21;
        phase += step;
        int32_t mi = x * ((int32_t)cost[idx] >> 4);
        int32_t mq = -x * ((int32_t)sint[idx] >> 4);
        ci0 += (uint32_t)mi; ci1 += ci0; ci2 += ci1; ci3 += ci2;
        cq0 += (uint32_t)mq; cq1 += cq0; cq2 += cq1; cq3 += cq2;
        if (++cnt >= SEARCH_DEC) {
            cnt = 0;
            uint32_t di = ci3, dq = cq3, p;
            p = sdec_pi[0]; sdec_pi[0] = di; di -= p;
            p = sdec_pi[1]; sdec_pi[1] = di; di -= p;
            p = sdec_pi[2]; sdec_pi[2] = di; di -= p;
            p = sdec_pi[3]; sdec_pi[3] = di; di -= p;
            p = sdec_pq[0]; sdec_pq[0] = dq; dq -= p;
            p = sdec_pq[1]; sdec_pq[1] = dq; dq -= p;
            p = sdec_pq[2]; sdec_pq[2] = dq; dq -= p;
            p = sdec_pq[3]; sdec_pq[3] = dq; dq -= p;
            decn++;
            if (decn > SEARCH_DISCARD && outn < SEARCH_NFFT) {
                search_dec_i[outn] = (float)((double)(int32_t)di / scale);
                search_dec_q[outn] = (float)((double)(int32_t)dq / scale);
                outn++;
            }
        }
    }
    sdec_phase = phase;
    sdec_decn = decn;
    sdec_outn = outn;
    sdec_cnt = cnt;
    sdec_ci[0]=ci0; sdec_ci[1]=ci1; sdec_ci[2]=ci2; sdec_ci[3]=ci3;
    sdec_cq[0]=cq0; sdec_cq[1]=cq1; sdec_cq[2]=cq2; sdec_cq[3]=cq3;
    search_chunk_pos = end;
    if (search_chunk_pos >= SEARCH_N) {
        while (outn < SEARCH_NFFT) {
            search_dec_i[outn] = 0.0f;
            search_dec_q[outn] = 0.0f;
            outn++;
        }
        sdec_outn = outn;
        return 1;
    }
    return 0;
}

static void search_fft_block(int sub, int blk) {
    (void)sub;
    search_win_init();
    if (blk == 0)
        memset(search_pacc, 0, sizeof(search_pacc));
    for (int i = 0; i < SEARCH_NFFT; i++) {
        search_dec_i[i] *= search_win[i];
        search_dec_q[i] *= search_win[i];
    }
    fft(search_dec_i, search_dec_q, SEARCH_NFFT);
    double denom = (double)SEARCH_NFFT * search_sumw2;
    for (int i = 0; i < SEARCH_NFFT; i++) {
        double p = ((double)search_dec_i[i] * search_dec_i[i] +
                    (double)search_dec_q[i] * search_dec_q[i]) / denom;
        search_pacc[i] += p;
    }
}

static void search_eval_subband(int sub) {
    const double lo = sub ? 1400000.0 : 800000.0;
    const double fsd = fs_cur / SEARCH_DEC;
    const double binw = fsd / SEARCH_NFFT;
    const double inv_blocks = 1.0 / (double)SEARCH_BLOCKS;
    for (int i = 0; i < SEARCH_NFFT; i++)
        search_pacc[i] *= inv_blocks;

    for (int fc = 531000; fc <= 1602000; fc += 9000) {
        double off = (double)fc - lo;
        if (fabs(off) > fsd / 2.0 - 20000.0)
            continue;
        int k = (int)llround(off / binw);
        double pk = 0.0;
        int best_d = 0;
        for (int d = -4; d <= 4; d++) {
            int idx = ((k + d) % SEARCH_NFFT + SEARCH_NFFT) % SEARCH_NFFT;
            double v = search_pacc[idx];
            if (v > pk) { pk = v; best_d = d; }
        }
        double fpk = lo + (double)(k + best_d) * binw;
        if (fabs(fpk - (double)fc) > 100.0)
            continue;
        double nv[64];
        int nn = 0;
        int b0 = (int)llround(2000.0 / binw);
        int b1 = (int)llround(6000.0 / binw);
        int stepb = (b1 - b0) / 31 + 1;
        for (int d = b0; d <= b1 && nn < 32; d += stepb) {
            int idx = ((k + d) % SEARCH_NFFT + SEARCH_NFFT) % SEARCH_NFFT;
            nv[nn++] = search_pacc[idx];
        }
        for (int d = -b1; d <= -b0 && nn < 64; d += stepb) {
            int idx = ((k + d) % SEARCH_NFFT + SEARCH_NFFT) % SEARCH_NFFT;
            nv[nn++] = search_pacc[idx];
        }
        for (int i = 1; i < nn; i++) {
            double v = nv[i];
            int j = i - 1;
            while (j >= 0 && nv[j] > v) { nv[j + 1] = nv[j]; j--; }
            nv[j + 1] = v;
        }
        double med = nn ? nv[nn / 2] : 1e-30;
        double cnr = 10.0 * log10((pk + 1e-30) / (med + 1e-30));
        if (cnr > 24.0)
            add_cand(g_bc_hz, g_bc_cnr, &g_bc_count, SEARCH_MAX_BC, (double)fc, cnr);
    }

    for (int i = 2; i < SEARCH_NFFT - 2; i++) {
        if (!(search_pacc[i] > search_pacc[i - 1] &&
              search_pacc[i] >= search_pacc[i + 1] &&
              search_pacc[i] > search_pacc[i - 2] &&
              search_pacc[i] > search_pacc[i + 2]))
            continue;
        double nv[32];
        int nn = 0;
        int b0 = (int)llround(2000.0 / binw);
        int b1 = (int)llround(6000.0 / binw);
        int stepb = (b1 - b0) / 15 + 1;
        for (int d = b0; d <= b1 && nn < 16; d += stepb) {
            int idx = ((i + d) % SEARCH_NFFT + SEARCH_NFFT) % SEARCH_NFFT;
            nv[nn++] = search_pacc[idx];
        }
        for (int d = -b1; d <= -b0 && nn < 32; d += stepb) {
            int idx = ((i + d) % SEARCH_NFFT + SEARCH_NFFT) % SEARCH_NFFT;
            nv[nn++] = search_pacc[idx];
        }
        for (int a = 1; a < nn; a++) {
            double v = nv[a];
            int j = a - 1;
            while (j >= 0 && nv[j] > v) { nv[j + 1] = nv[j]; j--; }
            nv[j + 1] = v;
        }
        double med = nn ? nv[nn / 2] : 1e-30;
        double cnr = 10.0 * log10((search_pacc[i] + 1e-30) / (med + 1e-30));
        if (cnr > 24.0) {
            int kk = (i + SEARCH_NFFT / 2) % SEARCH_NFFT - SEARCH_NFFT / 2;
            double f = lo + (double)kk * binw;
            if (f > 100000.0 && f < 1700000.0 && !is_bc_channel(f))
                add_cand(g_gen_hz, g_gen_cnr, &g_gen_count, SEARCH_MAX_GEN, f, cnr);
        }
    }
}

static void search_request_full(void) {
    g_search_state = 1;
    search_fill = 0;
    g_search_pair = 0;
    g_search_half = 0;
    search_chunk_pos = 0;
    g_bc_count = 0;
    g_gen_count = 0;
    g_bc_results_valid = 0;
    g_bc_cycle = 0;
    g_search_gen_idx = 0;
    g_search_gen_found = 0;
    g_search_verify_tries = 0;
    g_search_mute_out = 1;
    g_search_measure = 0;
    g_auto_search = 1;
    g_tuned_once = 0;
    g_search_retry_after = 0.0;
    g_target_have = 0;
    g_target_base = 0;
    g_best_cnr = -200.0f;
    g_lock_count = 0;
    g_locked = 0;
    trace("search requested");
}

static void search_finish(double hz, const char *why) {
    g_target_hz = hz;
    g_auto_search = 0;
    g_tuned_once = 1;
    g_search_mute_out = 0;
    g_search_measure = 0;
    g_search_state = 0;
    g_target_have = 0;
    g_target_base = 0;
    g_best_cnr = -200.0f;
    g_lock_count = 0;
    g_locked = 0;
    char tb[160];
    snprintf(tb, sizeof(tb), "search tuned %.1f Hz %s", hz, why ? why : "");
    trace(tb);
}

static void search_no_station(void) {
    g_search_state = 0;
    g_search_mute_out = 0;
    g_search_measure = 0;
    /* Do not auto-rescan in a loop: it mutes audio and stalls the UI every
       few seconds.  The user can press SEARCH again when desired. */
    g_auto_search = 0;
    g_tuned_once = 1;
    g_search_retry_after = 0.0;
    trace("search no station");
}

static void search_start_verify_candidate(void) {
    if (!g_bc_results_valid || g_bc_count <= 0) {
        search_no_station();
        return;
    }
    if (g_bc_cycle < 0 || g_bc_cycle >= g_bc_count)
        g_bc_cycle = 0;
    g_target_hz = g_bc_hz[g_bc_cycle];
    audio_dsp_reset(g_target_hz);
    g_demod_ac2 = 0.0;
    g_demod_dcsum = 0.0;
    g_demod_re = 0.0;
    g_demod_im = 0.0;
    g_demod_phase = 0.0;
    g_demod_n = 0;
    g_search_measure = 1;
    g_search_mute_out = 1;
    g_search_state = 4;
    g_search_phase_start = mono_s();
}

static void search_begin_verify(void) {
    g_search_verify_tries = 0;
    if (!g_bc_results_valid || g_bc_count <= 0) {
        search_no_station();
        return;
    }
    if (g_bc_cycle < 0 || g_bc_cycle >= g_bc_count)
        g_bc_cycle = 0;
    search_start_verify_candidate();
}

static void search_start_gen_candidate(void) {
    if (g_search_gen_idx >= g_gen_count || g_search_gen_idx >= SEARCH_GEN_TEST) {
        search_begin_verify();
        return;
    }
    g_target_hz = g_gen_hz[g_search_gen_idx];
    audio_dsp_reset(g_target_hz);
    g_demod_ac2 = 0.0;
    g_demod_dcsum = 0.0;
    g_demod_re = 0.0;
    g_demod_im = 0.0;
    g_demod_phase = 0.0;
    g_demod_n = 0;
    g_search_measure = 1;
    g_search_mute_out = 1;
    g_search_state = 3;
    g_search_phase_start = mono_s();
}

static void search_begin_gen(void) {
    g_search_gen_idx = 0;
    g_search_gen_found = 0;
    search_start_gen_candidate();
}

static void search_request_next(void) {
    if (g_search_state == 0 && g_bc_results_valid && g_bc_count > 0 &&
        mono_s() - g_bc_scan_time < 15.0) {
        g_search_verify_tries = 0;
        g_auto_search = 0;
        g_tuned_once = 1;
        search_start_verify_candidate();
        trace("search next");
    } else {
        search_request_full();
    }
}

static void search_poll(double now_s) {
    if (g_search_state == 0) {
        if (g_auto_search && !g_tuned_once && now_s >= g_search_retry_after &&
            g_first_data_s > 0.0 && now_s - g_first_data_s >= 0.4)
            search_request_full();
        return;
    }
    if (g_search_state == 1)
        return;
    if (g_search_state == 2) {
        int sub = g_search_pair / SEARCH_BLOCKS;
        int blk = g_search_pair % SEARCH_BLOCKS;
        if (g_search_half == 0) {
            if (search_chunk_pos == 0)
                search_decimate_init(sub, blk);
            if (search_decimate_chunk(blk, 32768))
                g_search_half = 1;
            return;
        } else {
            search_fft_block(sub, blk);
            if (blk == SEARCH_BLOCKS - 1)
                search_eval_subband(sub);
            g_search_half = 0;
            search_chunk_pos = 0;
            g_search_pair++;
            if (g_search_pair >= 2 * SEARCH_BLOCKS) {
                sort_cands(g_bc_hz, g_bc_cnr, g_bc_count);
                sort_cands(g_gen_hz, g_gen_cnr, g_gen_count);
                for (int i = 0; i < g_bc_count && i < 5; i++) {
                    char tb[128];
                    snprintf(tb, sizeof(tb), "scan bc %.1f kHz %.1f dB",
                             g_bc_hz[i] / 1e3, g_bc_cnr[i]);
                    trace(tb);
                }
                for (int i = 0; i < g_gen_count && i < 3; i++) {
                    char tb[128];
                    snprintf(tb, sizeof(tb), "scan gen %.1f kHz %.1f dB",
                             g_gen_hz[i] / 1e3, g_gen_cnr[i]);
                    trace(tb);
                }
                g_bc_results_valid = (g_bc_count > 0);
                g_bc_scan_time = mono_s();
                g_bc_cycle = 0;
                search_begin_gen();
            }
        }
        return;
    }
    if (g_search_state == 3) {
        if (now_s - g_search_phase_start >= 0.15) {
            g_search_measure = 0;
            double acr = g_demod_n ? sqrt(g_demod_ac2 / (double)g_demod_n) : 0.0;
            double dcm = g_demod_n ? g_demod_dcsum / (double)g_demod_n : 0.0;
            double tone = g_demod_n ?
                2.0 * sqrt(g_demod_re * g_demod_re + g_demod_im * g_demod_im) /
                (double)g_demod_n : 0.0;
            double trel = tone / (dcm + 1e-9);
            char tb[160];
            snprintf(tb, sizeof(tb), "gen cand %.1f Hz acr %.3f dcm %.3f tone %.3f",
                     g_target_hz, acr, dcm, trel);
            trace(tb);
            if (dcm > 0.2 && trel > 0.12) {
                g_search_gen_found = 1;
                g_search_gen_found_hz = g_target_hz;
                search_finish(g_target_hz, "GEN");
                return;
            }
            g_search_gen_idx++;
            search_start_gen_candidate();
        }
        return;
    }
    if (g_search_state == 4) {
        if (now_s - g_search_phase_start >= 0.35) {
            float cnr = g_cnr;
            g_search_measure = 0;
            double acr = g_demod_n ? sqrt(g_demod_ac2 / (double)g_demod_n) : 0.0;
            double dcm = g_demod_n ? g_demod_dcsum / (double)g_demod_n : 0.0;
            double tone = g_demod_n ?
                2.0 * sqrt(g_demod_re * g_demod_re + g_demod_im * g_demod_im) /
                (double)g_demod_n : 0.0;
            double trel = tone / (dcm + 1e-9);
            char tb[160];
            snprintf(tb, sizeof(tb), "verify %.1f Hz cnr %.1f acr %.3f dcm %.3f tone %.3f",
                     g_target_hz, cnr, acr, dcm, trel);
            trace(tb);
            if (cnr >= 6.0f && trel < 0.35) {
                if (g_bc_count > 0)
                    g_bc_cycle = (g_bc_cycle + 1) % g_bc_count;
                search_finish(g_target_hz, "BC");
            } else {
                g_search_verify_tries++;
                if (g_search_verify_tries >= SEARCH_VERIFY_TRY ||
                    g_search_verify_tries >= g_bc_count) {
                    search_no_station();
                } else {
                    if (g_bc_count > 0)
                        g_bc_cycle = (g_bc_cycle + 1) % g_bc_count;
                    search_start_verify_candidate();
                }
            }
        }
        return;
    }
}

static int adc_open(void) {
    trace("adc open");
    adc_close();
    unlink(ADC_FIFO);
    if (mkfifo(ADC_FIFO, 0666) < 0) {
        snprintf(adc.err, sizeof(adc.err), "mkfifo: %s", strerror(errno));
        return -1;
    }
    pid_t pid = fork();
    if (pid < 0) {
        snprintf(adc.err, sizeof(adc.err), "fork: %s", strerror(errno));
        unlink(ADC_FIFO);
        return -1;
    }
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        /* Use the DTB default channel: standard V10 = PF12/ch6,
           reworked ADC5 board = channel 5 differential (diff-mask 0x20). */
        execl(ADC_CAPTURE, "adc_capture",
              "-s", "3600", "-r", "3947368", ADC_FIFO, (char *)NULL);
        _exit(127);
    }
    int fd = open(ADC_FIFO, O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        snprintf(adc.err, sizeof(adc.err), "open fifo: %s", strerror(errno));
        kill(pid, SIGTERM);
        wait_child(pid, "adc_capture");
        unlink(ADC_FIFO);
        return -1;
    }
    /* Give the capture child and the pipe plenty of slack so UI/search
       bursts never block adc_capture and cause driver ring overruns. */
    int psz = fcntl(fd, F_SETPIPE_SZ, 4 << 20);
    if (psz < 0)
        psz = fcntl(fd, F_SETPIPE_SZ, 1 << 20);
    setpriority(PRIO_PROCESS, pid, -10);
    fprintf(stderr, "adc: pipe %d bytes\n", psz);
    adc.fifo_fd = fd;
    adc.child = pid;
    adc.ok = 1;
    adc.err[0] = 0;
    adc.rate = 3947368;
    fs_cur = ADC_RATE_HZ;
    trace("adc ok");
    fprintf(stderr, "adc: fifo %s, child %d (adc_capture DTB channel -r 3947368 -s 3600)\n",
            ADC_FIFO, (int)pid);
    return 0;
}

static void adc_check_child(void) {
    if (!adc.ok || adc.child <= 0)
        return;
    int st = 0;
    pid_t r = waitpid(adc.child, &st, WNOHANG);
    if (r != adc.child)
        return;
    adc.child = -1;
    adc.ok = 0;
    if (WIFEXITED(st))
        snprintf(adc.err, sizeof(adc.err), "adc_capture exit %d", WEXITSTATUS(st));
    else if (WIFSIGNALED(st))
        snprintf(adc.err, sizeof(adc.err), "adc_capture signal %d", WTERMSIG(st));
    else
        snprintf(adc.err, sizeof(adc.err), "adc_capture stopped");
}

static void audio_feed_silence(int ns) {
    if (!audio_ok || audio_fd < 0 || ns <= 0)
        return;
    audio_silence_acc += (double)ns * (double)AUDIO_RATE / ADC_RATE_HZ;
    int frames = (int)audio_silence_acc;
    audio_silence_acc -= (double)frames;
    if (frames > 0)
        audio_ring_push_zeros(frames);
}

static int adc_latest(int16_t *out, int n) {
    if (!adc.ok || adc.fifo_fd < 0)
        return 0;
    int got = 0;
    for (int k = 0; k < 16; k++) {
        struct pollfd pfd = { .fd = adc.fifo_fd, .events = POLLIN };
        int pr = poll(&pfd, 1, 0);
        if (pr <= 0)
            break;
        ssize_t rn = read(adc.fifo_fd, adc_rbuf, sizeof(adc_rbuf));
        if (rn < 0) {
            if (errno == EAGAIN || errno == EINTR)
                break;
            snprintf(adc.err, sizeof(adc.err), "fifo read: %s", strerror(errno));
            break;
        }
        if (rn == 0)
            break;
        h_adc_bytes += (unsigned long long)rn;
        int ns = (int)(rn / 2);
        int search_busy = (g_search_state == 1 || g_search_state == 2);
        if (g_search_state == 1)
            search_feed(adc_rbuf, ns);
        if (!search_busy)
            audio_process_raw(adc_rbuf, (int)rn);
        else
            audio_feed_silence(ns);
        if (ns >= n) {
            memcpy(out, adc_rbuf + (size_t)(ns - n) * 2, (size_t)n * 2);
        } else {
            memmove(out, out + ns, (size_t)(n - ns) * 2);
            memcpy(out + (n - ns), adc_rbuf, (size_t)rn);
        }
        got = 1;
    }
    if (got) {
        static int traced_first;
        if (!traced_first) {
            traced_first = 1;
            g_first_data_s = mono_s();
            trace("first data");
        }
    }
    return got;
}

/* ---------------- dashboard ---------------- */
static int db_to_y(float db, int y0, int y1) {
    float span = disp_max - disp_min;
    if (span < 1) span = 1;
    float t = (db - disp_min) / span;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return y1 - (int)(t * (y1 - y0));
}

static int freq_to_x(double f, int x0, int x1) {
    double t = (f - 100e3) / 1600e3;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return x0 + (int)(t * (x1 - x0));
}

static uint16_t cnr_color(float c) {
    if (c >= 15) return C_GREEN;
    if (c >= 8) return C_YELLOW;
    if (c >= 3) return C_ORANGE;
    return C_RED;
}

static void draw_dashboard(void) {
    fill_rect(0, 0, W, H, C_BG);

    /* header */
    fill_rect(0, 0, W, 54, C_PANEL);
    static int sdr_adc_ch = -1;
    if (sdr_adc_ch < 0)
        sdr_adc_ch = dt_adc_channel("shuhe,channels", 6);
    text(20, 14, sdr_adc_ch == 5 ? "V10 SDR  /  PB1 ADC5 ANTENNA" :
                                   "V10 SDR  /  PF12 ANTENNA", C_WHITE, 3);
    textf(W - 300, 20, C_CYAN, 2, "ADC %.3f MS/s", fs_cur / 1e6);
    textf(W - 300, 38, adc.ok ? C_GREEN : C_RED, 1, "%s",
          adc.ok ? "ADC RUN" : "ADC WAIT");

    /* target / CNR panel */
    fill_rect(20, 64, W - 40, 136, C_PANEL2);
    const char *tname = is_bc_channel(g_target_hz)
                            ? "AM BROADCAST" : "GENERATOR / TEST";
    textf(36, 76, C_WHITE, 3, "TARGET  %.1f kHz", g_target_hz / 1e3);
    textf(500, 82, C_GRAY, 1, "%s", tname);
    textf(36, 108, cnr_color(g_cnr), 6, "CNR %5.1f dB", g_cnr);
    textf(760, 92, C_GRAY, 2, "PEAK %.1f kHz  CNR %.1f dB",
          g_peak_hz / 1e3, g_peak_cnr);
    textf(760, 120, C_GRAY, 2, "BEST CNR %5.1f dB", g_best_cnr);
    uint16_t rfc = g_rf_delta > 1.0f ? C_GREEN :
                   (g_rf_delta < -1.0f ? C_RED : C_GRAY);
    textf(760, 148, rfc, 2, "RF delta %+5.1f dB", g_rf_delta);
    /* target bar with success threshold at 6 dB */
    int bx = 36, by = 168, bw = W - 72, bh = 14;
    fill_rect(bx, by, bw, bh, C_GRID);
    float cf = g_cnr / 40.0f;
    if (cf < 0) cf = 0;
    if (cf > 1) cf = 1;
    fill_rect(bx, by, (int)(bw * cf), bh, cnr_color(g_cnr));
    int thr = bx + bw * 6 / 40;
    line(thr, by - 4, thr, by + bh + 3, C_GREEN, 2);
    textf(thr - 3, by + bh + 4, C_GREEN, 1, "6");
    textf(bx + bw - 90, by - 2, C_WHITE, 1, "%3.1f dB", g_cnr);

    /* success banner */
    fill_rect(20, 204, W - 40, 24, g_locked ? C_GREEN : C_PANEL);
    textf(36, 208, g_locked ? C_BLACK : C_WHITE, 2,
          g_locked ? "SUCCESS / TUNED  %.1f kHz  CNR %.1f dB  (+%.1f dB vs baseline)" :
                     "SEARCHING... %s  (SEARCH button / +/- tune, CNR >= 6 dB locks)",
          g_target_hz / 1e3, g_cnr, g_cnr - g_target_base,
          g_auto_search ? "AUTO" : "MANUAL");

    /* spectrum panel */
    fill_rect(20, 234, W - 40, 216, C_PANEL);
    text(36, 240, "SPECTRUM  0.1 - 1.7 MHz", C_WHITE, 2);
    int x0 = 80, x1 = 1240, y0 = 268, y1 = 430;
    for (int f = 200; f <= 1600; f += 200) {
        int x = freq_to_x((double)f * 1e3, x0, x1);
        line(x, y0, x, y1, C_GRID, 1);
        textf(x - 24, y1 + 6, C_GRAY, 1, "%d", f);
    }
    for (int d = -100; d <= -20; d += 20) {
        int y = db_to_y((float)d, y0, y1);
        line(x0, y, x1, y, C_GRID, 1);
        textf(24, y - 4, C_GRAY, 1, "%d", d);
    }
    static int sp_lo[1161], sp_hi[1161];
    static double sp_fs = -1.0;
    static int sp_x0 = -1, sp_x1 = -1;
    if (sp_fs != fs_cur || sp_x0 != x0 || sp_x1 != x1) {
        sp_fs = fs_cur; sp_x0 = x0; sp_x1 = x1;
        for (int x = x0; x <= x1; x++) {
            double f = 100e3 + (double)(x - x0) / (x1 - x0) * 1600e3;
            int b = (int)lround(f / fs_cur * NFFT);
            int b2 = (int)lround((f + 1600e3 / (x1 - x0)) / fs_cur * NFFT);
            if (b < 1) b = 1;
            if (b2 > NFFT / 2) b2 = NFFT / 2;
            sp_lo[x - x0] = b;
            sp_hi[x - x0] = b2;
        }
    }
    int lx = -1, ly = -1;
    for (int x = x0; x <= x1; x++) {
        int b = sp_lo[x - x0], b2 = sp_hi[x - x0];
        float mx = -200;
        for (int i = b; i <= b2; i++)
            if (spec_db[i] > mx) mx = spec_db[i];
        int y = db_to_y(mx, y0, y1);
        if (lx >= 0) {
            int ya = ly < y ? ly : y;
            int yb = ly < y ? y : ly;
            for (int yy = ya; yy <= yb; yy++)
                canvas[(size_t)yy * W + x] = C_CYAN;
        } else {
            canvas[(size_t)y * W + x] = C_CYAN;
        }
        lx = x; ly = y;
    }
    int tx = freq_to_x(g_target_hz, x0, x1);
    line(tx, y0, tx, y1, C_RED, 2);
    textf(tx + 4, y0 + 4, C_RED, 1, "TARGET");
    int px = freq_to_x(g_peak_hz, x0, x1);
    line(px, y0, px, y1, C_YELLOW, 1);
    textf(px + 4, y0 + 18, C_YELLOW, 1, "PEAK");

    /* waterfall panel (shrunk to make room for radio controls) */
    fill_rect(20, 460, W - 40, 160, C_PANEL);
    text(36, 468, "WATERFALL  last 10 s", C_WHITE, 2);
    waterfall_draw(80, 496, 1240, 610);
    int wx = freq_to_x(g_target_hz, 80, 1240);
    line(wx, 496, wx, 610, C_RED, 1);

    /* radio control bar */
    fill_rect(20, 625, W - 40, 74, C_PANEL);
    for (int i = 0; i < NSDRBTN; i++)
        draw_sdr_button(&sdrbtns[i], ui_focus == i,
                        (i == 6 && g_mute) || (i == 7 && g_auto_search));
    textf(40, 684, C_GRAY, 1,
          "VOL %3d%% %s  |  AUDIO %s  |  STEP 1/10 kHz  |  AUTO %s  |  ESC EXIT",
          g_audio_vol, g_mute ? "MUTE" : "", audio_ok ? "PWM" : "OFF",
          g_auto_search ? "ON" : "OFF");

    /* mouse/touch cursor (canvas coordinates) */
    int cx = mouse_x * W / (fb_xres > 0 ? fb_xres : W);
    int cy = mouse_y * H / (fb_yres > 0 ? fb_yres : H);
    line(cx - 7, cy, cx + 7, cy, C_CYAN, 1);
    line(cx, cy - 7, cx, cy + 7, C_CYAN, 1);
    fill_rect(cx - 2, cy - 2, 5, 5, C_RED);

    /* footer */
    fill_rect(0, 704, W, 16, C_PANEL);
    double age = g_have_data ? mono_s() - g_last_data_s : 999.0;
    textf(20, 706, age > 2.0 ? C_RED : C_GRAY, 1,
          "F%06u  DATA %.1fs  |  target %.1f kHz  |  peak %.1f kHz  |  %s",
          g_frames, age, g_target_hz / 1e3, g_peak_hz / 1e3,
          adc.ok ? "adc_capture FIFO" : adc.err);
    if (!spec_ready) {
        fill_rect(400, 300, 480, 80, C_PANEL2);
        text(430, 320, "WAITING FOR ADC DATA", C_YELLOW, 3);
    }
}


static void write_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint16_t c = canvas[y * W + x];
            int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
            unsigned char px[3] = {
                (unsigned char)((r * 255 + 15) / 31),
                (unsigned char)((g * 255 + 31) / 63),
                (unsigned char)((b * 255 + 15) / 31)
            };
            fwrite(px, 1, 3, f);
        }
    }
    fclose(f);
}

static void usage(const char *p) {
    fprintf(stderr, "usage: %s [--target Hz]\n", p);
}


/* ---------------- module switch / input ---------------- */
static void sdr_adc_enter(void) {
    system("systemctl stop mp135-pf12-adc.service 2>/dev/null");
    system("/sbin/rmmod mp135_pf12_wave 2>/dev/null");
    system("/sbin/rmmod mp135_adc_stream 2>/dev/null");
    system("echo > /sys/bus/platform/devices/48003000.adc-stream/driver_override 2>/dev/null");
    system("/sbin/insmod /root/adc/mp135_adc_stream_5ms.ko 2>/dev/null");
}

static void sdr_adc_leave(void) {
    system("/sbin/rmmod mp135_adc_stream 2>/dev/null");
    system("systemctl start mp135-pf12-adc.service 2>/dev/null");
}

static void input_rescan(void) {
    input_config();
    for (int i = 0; i < 32; i++) {
        if (in_used[i])
            continue;
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0)
            continue;
        in_fds[i] = fd;
        in_used[i] = 1;
        n_in++;
        struct input_absinfo ai;
        abs_x_max[i] = 32767;
        abs_y_max[i] = 32767;
        if (ioctl(fd, EVIOCGABS(ABS_X), &ai) == 0 && ai.maximum > 0)
            abs_x_max[i] = ai.maximum;
        if (ioctl(fd, EVIOCGABS(ABS_Y), &ai) == 0 && ai.maximum > 0)
            abs_y_max[i] = ai.maximum;
    }
}

static int sdr_hit(void) {
    int cx = mouse_x * W / (fb_xres > 0 ? fb_xres : W);
    int cy = mouse_y * H / (fb_yres > 0 ? fb_yres : H);
    for (int i = 0; i < NSDRBTN; i++) {
        struct sdr_button *b = &sdrbtns[i];
        if (cx >= b->x && cx < b->x + b->w &&
            cy >= b->y && cy < b->y + b->h)
            return i;
    }
    return -1;
}

static void sdr_action(int id) {
    switch (id) {
    case 0:
    case 1:
    case 2:
    case 3: {
        static const double step[4] = { -10000, -1000, 1000, 10000 };
        g_auto_search = 0;
        g_tuned_once = 1;
        g_search_state = 0;
        g_search_mute_out = 0;
        g_search_measure = 0;
        g_target_hz += step[id];
        if (g_target_hz < 100000) g_target_hz = 100000;
        if (g_target_hz > 1700000) g_target_hz = 1700000;
        g_target_have = 0;
        g_target_base = 0;
        g_best_cnr = -200.0f;
        g_lock_count = 0;
        g_locked = 0;
        break;
    }
    case 4: if (g_audio_vol > 0) g_audio_vol -= 5; break;
    case 5: if (g_audio_vol < 100) g_audio_vol += 5; break;
    case 6: g_mute = !g_mute; break;
    case 7:
        g_target_have = 0;
        g_target_base = 0;
        g_best_cnr = -200.0f;
        g_lock_count = 0;
        g_locked = 0;
        search_request_next();
        break;
    case 8: stop_req = 1; break;
    }
}

static void input_poll(void) {
    struct input_event ev;
    for (int i = 0; i < 32; i++) {
        if (!in_used[i])
            continue;
        int fd = in_fds[i];
        errno = 0;
        while (read(fd, &ev, sizeof(ev)) == sizeof(ev)) {
            sdr_dirty = 1;
            if (ev.type == EV_REL) {
                if (ev.code == REL_X)
                    mouse_x += invert_x ? -ev.value : ev.value;
                if (ev.code == REL_Y)
                    mouse_y += ev.value; /* USB mouse: REL_Y += down, no invert */
                if (mouse_x < 0) mouse_x = 0;
                if (mouse_x >= fb_xres) mouse_x = fb_xres - 1;
                if (mouse_y < 0) mouse_y = 0;
                if (mouse_y >= fb_yres) mouse_y = fb_yres - 1;
                ui_focus = sdr_hit();
            } else if (ev.type == EV_ABS) {
                if (ev.code == ABS_X && abs_x_max[i] > 0) {
                    int v = ev.value * (fb_xres - 1) / abs_x_max[i];
                    mouse_x = invert_x ? (fb_xres - 1 - v) : v;
                }
                if (ev.code == ABS_Y && abs_y_max[i] > 0) {
                    int v = ev.value * (fb_yres - 1) / abs_y_max[i];
                    mouse_y = invert_y ? (fb_yres - 1 - v) : v;
                }
                if (mouse_x < 0) mouse_x = 0;
                if (mouse_x >= fb_xres) mouse_x = fb_xres - 1;
                if (mouse_y < 0) mouse_y = 0;
                if (mouse_y >= fb_yres) mouse_y = fb_yres - 1;
                ui_focus = sdr_hit();
            } else if (ev.type == EV_KEY && ev.value == 1) {
                if (ev.code == BTN_LEFT || ev.code == BTN_TOUCH) {
                    int id = sdr_hit();
                    if (id >= 0)
                        sdr_action(id);
                } else {
                    switch (ev.code) {
                    case KEY_LEFT: sdr_action(1); break;
                    case KEY_RIGHT: sdr_action(2); break;
                    case KEY_UP: sdr_action(5); break;
                    case KEY_DOWN: sdr_action(4); break;
                    case KEY_M: sdr_action(6); break;
                    case KEY_S: sdr_action(7); break;
                    case KEY_ESC:
                    case KEY_Q: stop_req = 1; break;
                    }
                }
            }
            errno = 0;
        }
        if (errno == ENODEV) {
            close(fd);
            in_used[i] = 0;
            n_in--;
        }
    }
}

static void draw_exit_screen(void) {
    fill_rect(0, 0, W, H, C_BG);
    fill_rect(0, 0, 10, H, C_RED);
    const char *t = "SDR / EXITING";
    int tw = (int)strlen(t) * 8 * 4;
    text((W - tw) / 2, 300, t, C_WHITE, 4);
    const char *s = "RETURNING TO DASHBOARD...";
    int sw = (int)strlen(s) * 8 * 2;
    text((W - sw) / 2, 370, s, C_CYAN, 2);
    fb_present();
}

int main(int argc, char **argv) {
    int preview = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--target") && i + 1 < argc) {
            g_target_hz = atof(argv[++i]);
            g_auto_search = 0;
            g_tuned_once = 1;
        }
        else if (!strcmp(argv[i], "--preview"))
            preview = 1;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        } else {
            usage(argv[0]);
            return 1;
        }
    }
    if (preview) {
        for (int i = 0; i <= NFFT / 2; i++) {
            double f = (double)i * fs_cur / NFFT;
            spec_db[i] = -100.0f + 8.0f * sinf((float)i * 0.05f);
            if (fabs(f - 1001000.0) < 3000.0) spec_db[i] = -9.0f;
        }
        disp_min = -100; disp_max = 0; spec_ready = 1;
        for (int r = 0; r < WF_ROWS; r++)
            for (int c = 0; c < WF_COLS; c++)
                wf[r][c] = (uint8_t)((r + c) & 0xFF);
        adc.ok = 1; adc.rate = 3947368; audio_ok = 1;
        g_cnr = 22.5f; g_peak_hz = 1001000.0; g_peak_cnr = 26.0f;
        g_best_cnr = 22.5f; g_locked = 1; g_target_base = 0;
        g_have_data = 1; g_last_data_s = mono_s(); g_frames = 1234;
        draw_dashboard();
        write_ppm("/tmp/sdr-radio.ppm");
        return 0;
    }
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);
    input_config();
    trace("app start");
#ifndef NO_ADC_ENTER
    sdr_adc_enter();
#endif
    if (fb_open() < 0) {
#ifndef NO_ADC_ENTER
        sdr_adc_leave();
#endif
        trace("fb fail");
        return 1;
    }
    trace("fb ok");
    audio_disabled = getenv("SDR_NO_AUDIO") != NULL;
    if (!audio_disabled)
        audio_open();
    trace("audio ok");
    input_rescan();
    trace("input ok");

    int16_t samples[NFFT];
    time_t last_try = 0;
    int last_second = -1;
    double last_spec = -10.0;
    double last_draw = -1.0;
    while (!stop_req) {
        g_frames++;
        adc_check_child();
        input_poll();
        double now_s = mono_s();
        if (!adc.ok) {
            time_t now = time(NULL);
            if (now != last_try) {
                last_try = now;
                adc_open();
            }
            if (!adc.ok) {
                if (sdr_dirty || now_s - last_draw >= 0.2) {
                    draw_dashboard();
                    fb_present();
                    last_draw = now_s;
                    sdr_dirty = 0;
                }
                usleep(20000);
                continue;
            }
        }
        int had = adc_latest(samples, NFFT);
        if (had) {
            if (now_s - last_spec >= 0.10) {
                spectrum_update(samples, NFFT);
                last_spec = now_s;
            }
            time_t now = time(NULL);
            if (now != last_second) {
                waterfall_push();
                last_second = now;
                sdr_dirty = 1;
            }
        }
        search_poll(mono_s());
        /* Drain the 5 MS/s FIFO continuously.  A fixed sleep here backs up
           the 64 KB pipe and makes the effective ADC rate fall (audio pitch
           drops and ALSA underruns); only idle when the FIFO is empty.
           Rendering stays at ~10 Hz (or immediately on input). */
        if (sdr_dirty || now_s - last_draw >= 0.10) {
            draw_dashboard();
            fb_present();
            last_draw = now_s;
            sdr_dirty = 0;
        }
        if (!had)
            usleep(2000);
        h_loops++;
        double hnow = mono_s();
        if (h_loop_last > 0.0) {
            double dloop = hnow - h_loop_last;
            if (dloop > h_loop_max) h_loop_max = dloop;
        }
        h_loop_last = hnow;
        if (hnow - h_last_log >= 10.0) {
            double span = h_last_log > 0.0 ? hnow - h_last_log : 10.0;
            int avail = 0;
            if (audio_fd >= 0) ioctl(audio_fd, FIONREAD, &avail);
            char hb[240];
            snprintf(hb, sizeof(hb),
                     "health %.1fs adc %.2f MS/s cnr %.1f audio %.0f fps ringmax %llu pipe %llu eagain %llu drops %llu loopmax %.1fms loops %llu",
                     span, h_adc_bytes / 2.0 / span / 1e6, g_cnr,
                     h_audio_frames / span, h_audio_maxfill,
                     (unsigned long long)(avail / 4), h_audio_eagain,
                     h_audio_drops, h_loop_max * 1000.0, h_loops);
            trace(hb);
            h_last_log = hnow;
            h_adc_bytes = h_audio_frames = h_audio_drops = 0;
            h_audio_eagain = h_audio_maxfill = h_loops = 0;
            h_loop_max = 0.0;
        }
    }
    trace("loop exit");
    draw_exit_screen();
    trace("exit screen");
    /* Stop the ADC stream first: audio_close may wait up to 2 s for aplay,
       during which the unread 5 MS/s ring would overflow. */
    trace("adc close");
    adc_close();
    trace("adc closed");
    trace("audio close");
    audio_close();
    trace("audio closed");
#ifndef NO_ADC_ENTER
    sdr_adc_leave();
#endif
    trace("app exit");
    _exit(0);
}
