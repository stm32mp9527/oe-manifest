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
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "mp135_adc_stream_uapi.h"
#include "font8x8_basic.h"

#define W 1280
#define H 720
/* V10 LCD is 800x480 and mounted upside down: scale + mirror X only. */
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
static int fb_xres = W, fb_yres = H;

static volatile sig_atomic_t stop_req;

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

static void fb_present(void) {
    if (!fb_mem || fb_xres <= 0 || fb_yres <= 0)
        return;

    /* The canvas is 1280x720; V10's LCD is 800x480.  Scale the whole
     * canvas on present (nearest neighbour) so nothing is cropped.  The
     * panel is mounted upside down, so mirror X while scaling; the vertical
     * direction is left as-is. */
    if (fb_bpp == 16) {
        uint16_t *dst = (uint16_t *)fb_mem;
        int stride = fb_line / 2;
        for (int y = 0; y < fb_yres; y++) {
            int sy = (int)((long)y * H / fb_yres);
            for (int x = 0; x < fb_xres; x++) {
#if FLIP_X
                int sx = (int)((long)(fb_xres - 1 - x) * W / fb_xres);
#else
                int sx = (int)((long)x * W / fb_xres);
#endif
                dst[(size_t)y * stride + x] = canvas[(size_t)sy * W + sx];
            }
        }
    } else if (fb_bpp == 32) {
        uint32_t *dst = (uint32_t *)fb_mem;
        int stride = fb_line / 4;
        for (int y = 0; y < fb_yres; y++) {
            int sy = (int)((long)y * H / fb_yres);
            for (int x = 0; x < fb_xres; x++) {
#if FLIP_X
                int sx = (int)((long)(fb_xres - 1 - x) * W / fb_xres);
#else
                int sx = (int)((long)x * W / fb_xres);
#endif
                uint16_t c = canvas[(size_t)sy * W + sx];
                int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
                r = (r * 255 + 15) / 31;
                g = (g * 255 + 31) / 63;
                b = (b * 255 + 15) / 31;
                dst[(size_t)y * stride + x] = (r << 16) | (g << 8) | b;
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
    for (int yy = 0; yy < 8; yy++)
        for (int xx = 0; xx < 8; xx++)
            if (g[yy] & (1u << xx))
                fill_rect(x + xx * s, y + yy * s, s, s, c);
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
static double fs_cur = 3046153.0;
static float disp_min = -100, disp_max = 0;
static float g_cnr;
static float g_peak_db;
static double g_peak_hz;
static double g_target_hz = 774000.0;
static float g_peak_cnr;
static float g_rf_db, g_rf_base, g_rf_delta;
static int g_rf_have;
static float g_best_cnr = -200.0f;
static float g_target_base;
static int g_target_have;
static int g_lock_count, g_locked;
static unsigned g_frames;
static double g_last_data_s;
static int g_have_data;

static double mono_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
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
    if (!init) {
        for (int i = 0; i < NFFT; i++)
            win[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / (NFFT - 1));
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
    double sumw2 = 0;
    for (int i = 0; i < NFFT; i++) sumw2 += (double)win[i] * win[i];
    for (int i = 0; i <= NFFT / 2; i++) {
        double p = ((double)re[i] * re[i] + (double)im[i] * im[i]) /
                   ((double)NFFT * sumw2);
        psd[i] = (float)p;
        spec_db[i] = (float)(10.0 * log10(p + 1e-30));
    }
    int lo = (int)(100e3 / fs_cur * NFFT);
    int hi = (int)(1500e3 / fs_cur * NFFT);
    if (lo < 0) lo = 0;
    if (hi > NFFT / 2) hi = NFFT / 2;
    float peak = -200;
    int pk = lo;
    for (int i = lo; i <= hi; i++) {
        if (spec_db[i] > peak) { peak = spec_db[i]; pk = i; }
    }
    g_peak_db = peak;
    g_peak_hz = (double)pk * fs_cur / NFFT;
    disp_max = peak + 6.0f;
    disp_min = peak - 55.0f;
    if (disp_min < -120) disp_min = -120;

    int tb = (int)lround(g_target_hz / fs_cur * NFFT);
    int b0 = tb - 2, b1 = tb + 2;
    if (b0 < 1) b0 = 1;
    if (b1 > NFFT / 2) b1 = NFFT / 2;
    double tp = 0;
    for (int i = b0; i <= b1; i++) tp += psd[i];
    tp /= (b1 - b0 + 1);
    int n0 = tb + (int)(10e3 / fs_cur * NFFT);
    int n1 = tb + (int)(25e3 / fs_cur * NFFT);
    if (n1 > NFFT / 2) n1 = NFFT / 2;
    double np = 0;
    int nn = 0;
    for (int i = n0; i <= n1; i++) { np += psd[i]; nn++; }
    if (nn == 0) { np = 1e-12; nn = 1; }
    np /= nn;
    g_cnr = (float)(10.0 * log10((tp + 1e-30) / (np + 1e-30)));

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
        double f = 100e3 + (double)x / (WF_COLS - 1) * 1400e3;
        int b = (int)lround(f / fs_cur * NFFT);
        int b2 = (int)lround((f + 1400e3 / WF_COLS) / fs_cur * NFFT);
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
}

static void waterfall_draw(int x0, int y0, int x1, int y1) {
    int h = y1 - y0;
    int rh = h / WF_ROWS;
    if (rh < 1) rh = 1;
    for (int r = 0; r < WF_ROWS; r++) {
        int y = y0 + r * rh;
        for (int x = 0; x < WF_COLS; x++) {
            int px = x0 + x * (x1 - x0) / WF_COLS;
            int px2 = x0 + (x + 1) * (x1 - x0) / WF_COLS;
            fill_rect(px, y, px2 - px, rh, wf_color(wf[r][x]));
        }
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
static uint8_t adc_rbuf[65536];

static void adc_close(void) {
    if (adc.fifo_fd >= 0)
        close(adc.fifo_fd);
    if (adc.child > 0) {
        kill(adc.child, SIGTERM);
        waitpid(adc.child, NULL, 0);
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
static int adc_open(void) {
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
        execl(ADC_CAPTURE, "adc_capture", "-s", "3600",
              ADC_FIFO, (char *)NULL);
        _exit(127);
    }
    int fd = open(ADC_FIFO, O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        snprintf(adc.err, sizeof(adc.err), "open fifo: %s", strerror(errno));
        kill(pid, SIGTERM);
        waitpid(pid, NULL, 0);
        unlink(ADC_FIFO);
        return -1;
    }
    adc.fifo_fd = fd;
    adc.child = pid;
    adc.ok = 1;
    adc.rate = 3046153;
    fs_cur = 3046153.0;
    fprintf(stderr, "adc: fifo %s, child %d (adc_capture -s 3600)\n",
            ADC_FIFO, (int)pid);
    return 0;
}

static int adc_latest(int16_t *out, int n) {
    if (!adc.ok || adc.fifo_fd < 0)
        return 0;
    int got = 0;
    for (int k = 0; k < 32; k++) {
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
        int ns = (int)(rn / 2);
        if (ns >= n) {
            memcpy(out, adc_rbuf + (size_t)(ns - n) * 2, (size_t)n * 2);
        } else {
            memmove(out, out + ns, (size_t)(n - ns) * 2);
            memcpy(out + (n - ns), adc_rbuf, (size_t)rn);
        }
        got = 1;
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
    double t = (f - 100e3) / 1400e3;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return x0 + (int)(t * (x1 - x0));
}

static uint16_t cnr_color(float c) {
    if (c >= 20) return C_GREEN;
    if (c >= 10) return C_YELLOW;
    if (c >= 3) return C_ORANGE;
    return C_RED;
}

static void draw_dashboard(void) {
    fill_rect(0, 0, W, H, C_BG);

    /* header */
    fill_rect(0, 0, W, 54, C_PANEL);
    text(20, 14, "GK SDR  /  ANTENNA TUNER", C_WHITE, 3);
    textf(W - 300, 20, C_CYAN, 2, "ADC %.3f MS/s", fs_cur / 1e6);
    textf(W - 300, 38, adc.ok ? C_GREEN : C_RED, 1, "%s",
          adc.ok ? "ADC RUN" : "ADC WAIT");

    /* target / CNR panel */
    fill_rect(20, 64, W - 40, 136, C_PANEL2);
    const char *tname = (g_target_hz >= 900e3 && g_target_hz <= 1100e3)
                            ? "GENERATOR / TEST" : "Hubei Voice";
    textf(36, 76, C_WHITE, 3, "TARGET  %.1f kHz  %s",
          g_target_hz / 1e3, tname);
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
                     "SEARCHING... turn the knob  (need +3 dB vs baseline or CNR >= 6 dB)",
          g_target_hz / 1e3, g_cnr, g_cnr - g_target_base);

    /* spectrum panel */
    fill_rect(20, 234, W - 40, 216, C_PANEL);
    text(36, 240, "SPECTRUM  0.1 - 1.5 MHz", C_WHITE, 2);
    int x0 = 80, x1 = 1240, y0 = 268, y1 = 430;
    for (int f = 200; f <= 1400; f += 200) {
        int x = freq_to_x((double)f * 1e3, x0, x1);
        line(x, y0, x, y1, C_GRID, 1);
        textf(x - 24, y1 + 6, C_GRAY, 1, "%d", f);
    }
    for (int d = -100; d <= -20; d += 20) {
        int y = db_to_y((float)d, y0, y1);
        line(x0, y, x1, y, C_GRID, 1);
        textf(24, y - 4, C_GRAY, 1, "%d", d);
    }
    int lx = -1, ly = -1;
    for (int x = x0; x <= x1; x++) {
        double f = 100e3 + (double)(x - x0) / (x1 - x0) * 1400e3;
        int b = (int)lround(f / fs_cur * NFFT);
        int b2 = (int)lround((f + 1400e3 / (x1 - x0)) / fs_cur * NFFT);
        if (b < 1) b = 1;
        if (b2 > NFFT / 2) b2 = NFFT / 2;
        float mx = -200;
        for (int i = b; i <= b2; i++)
            if (spec_db[i] > mx) mx = spec_db[i];
        int y = db_to_y(mx, y0, y1);
        if (lx >= 0) line(lx, ly, x, y, C_CYAN, 1);
        lx = x; ly = y;
    }
    int tx = freq_to_x(g_target_hz, x0, x1);
    line(tx, y0, tx, y1, C_RED, 2);
    textf(tx + 4, y0 + 4, C_RED, 1, "TARGET");
    int px = freq_to_x(g_peak_hz, x0, x1);
    line(px, y0, px, y1, C_YELLOW, 1);
    textf(px + 4, y0 + 18, C_YELLOW, 1, "PEAK");

    /* waterfall panel */
    fill_rect(20, 460, W - 40, 240, C_PANEL);
    text(36, 468, "WATERFALL  last 10 s", C_WHITE, 2);
    waterfall_draw(80, 496, 1240, 688);
    int wx = freq_to_x(g_target_hz, 80, 1240);
    line(wx, 496, wx, 688, C_RED, 1);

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

static void usage(const char *p) {
    fprintf(stderr, "usage: %s [--target Hz]\n", p);
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--target") && i + 1 < argc)
            g_target_hz = atof(argv[++i]);
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        } else {
            usage(argv[0]);
            return 1;
        }
    }
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    if (fb_open() < 0)
        return 1;

    int16_t samples[NFFT];
    time_t last_try = 0;
    int last_second = -1;
    while (!stop_req) {
        g_frames++;
        if (!adc.ok) {
            time_t now = time(NULL);
            if (now != last_try) {
                last_try = now;
                adc_open();
            }
            draw_dashboard();
            fb_present();
            sleep(1);
            continue;
        }
        if (adc_latest(samples, NFFT)) {
            spectrum_update(samples, NFFT);
            time_t now = time(NULL);
            if (now != last_second) {
                waterfall_push();
                last_second = now;
            }
            draw_dashboard();
            fb_present();
        } else {
            draw_dashboard();
            fb_present();
        }
        usleep(100000);
    }
    adc_close();
    return 0;
}
