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
#include <dirent.h>
#include <sys/mman.h>
#include <sys/prctl.h>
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
        for (int y = 0; y < fb_yres; y++) {
            const uint16_t *src = canvas + (size_t)scale_y[y] * W;
            uint16_t *d = dst + (size_t)y * stride;
            for (int x = 0; x < fb_xres; x++)
                d[x] = src[scale_x[x]];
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
static double fs_cur = 5000000.0;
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
#define SEARCH_MAX_CAND 4
static int g_search_state; /* 0 idle, 1 delay, 2 avg, 3 settle, 4 measure, 5 done */
static int g_search_frames;
static float g_spec_avg[NFFT / 2 + 1];
static double g_search_cands[SEARCH_MAX_CAND];
static int g_search_ncand, g_search_ci;
static double g_search_best_score, g_search_best_hz;
static int g_search_mute_out;
static int g_search_measure;
static double g_demod_ac2, g_demod_dcsum;
static double g_demod_re, g_demod_im, g_demod_phase;
static unsigned long g_demod_n;
static unsigned g_frames;
static double g_last_data_s;
static int g_have_data;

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
static int audio_ok;
/* 5 MS/s is far more than the 4.5 kHz audio bandwidth needs.  Running the
 * NCO/IIR at 5 MS/s in double precision is what overloaded the A7; average
 * AUDIO_DECIM samples first, then run the detector at fs/AUDIO_DECIM. */
#ifndef AUDIO_DECIM
#define AUDIO_DECIM 16
#endif
static int audio_disabled;
#define NCO_TAB 2048
#define AUDIO_BATCH 256
static float nco_cos[NCO_TAB], nco_sin[NCO_TAB];
static int nco_ready;
static uint32_t nco_phase, nco_step;
static float i_acc, q_acc;
static int decim_n;
static double nco_last_target = -1.0;
static float lpf_i, lpf_q, lpf_i2, lpf_q2;
static float audio_acc, audio_dc;
static int16_t audio_out[AUDIO_BATCH * 2];
static int audio_out_n;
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
    int hi = (int)(1500e3 / fs_cur * NFFT);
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

    /* Signal search state machine: average spectrum, collect top candidate
       carriers, test each candidate's demodulated envelope for audio
       modulation, and tune the best modulated carrier (e.g. generator AM). */
    if (g_search_state == 0 && g_auto_search && !g_tuned_once) {
        g_search_state = 1;
        g_search_frames = 6;
    }
    if (g_search_state == 1) {
        if (--g_search_frames <= 0) {
            g_search_state = 2;
            g_search_frames = 0;
            for (int i = 0; i <= NFFT / 2; i++) g_spec_avg[i] = 0.0f;
        }
    } else if (g_search_state == 2) {
        if (g_search_frames == 0) {
            for (int i = 0; i <= NFFT / 2; i++) g_spec_avg[i] = psd[i];
        } else {
            for (int i = 0; i <= NFFT / 2; i++)
                g_spec_avg[i] = g_spec_avg[i] * 0.70f + psd[i] * 0.30f;
        }
        g_search_frames++;
        if (g_search_frames >= 6) {
            int cbins[SEARCH_MAX_CAND], nc = 0;
            for (int c = 0; c < SEARCH_MAX_CAND; c++) {
                int pk = -1; float pm = 0.0f;
                for (int i = lo; i <= hi; i++) {
                    int skip = 0;
                    for (int u = 0; u < nc; u++)
                        if (abs(i - cbins[u]) <= 8) skip = 1;
                    if (skip) continue;
                    if (g_spec_avg[i] > pm) { pm = g_spec_avg[i]; pk = i; }
                }
                if (pk < 0 || pm <= 0.0f) break;
                cbins[nc++] = pk;
            }
            g_search_ncand = 0;
            for (int c = 0; c < nc; c++) {
                int pk = cbins[c];
                double delta = 0.0;
                if (pk > lo && pk < hi) {
                    double y0 = 10.0 * log10(g_spec_avg[pk - 1] + 1e-30);
                    double y1 = 10.0 * log10(g_spec_avg[pk] + 1e-30);
                    double y2 = 10.0 * log10(g_spec_avg[pk + 1] + 1e-30);
                    double den = y0 - 2.0 * y1 + y2;
                    if (fabs(den) > 1e-6) {
                        delta = 0.5 * (y0 - y2) / den;
                        if (delta < -0.5) delta = -0.5;
                        if (delta > 0.5) delta = 0.5;
                    }
                }
                double f = ((double)pk + delta) * fs_cur / NFFT;
                if (f < 100e3) f = 100e3;
                if (f > 1500e3) f = 1500e3;
                g_search_cands[g_search_ncand++] = f;
            }
            if (g_search_ncand <= 0) {
                g_search_state = 1; g_search_frames = 8;
            } else {
                g_search_ci = 0;
                g_search_best_score = -1.0;
                g_search_best_hz = g_search_cands[0];
                g_target_hz = g_search_cands[0];
                g_target_have = 0; g_target_base = 0; g_best_cnr = -200.0f;
                g_lock_count = 0; g_locked = 0;
                g_search_state = 3; g_search_frames = 2;
                g_search_mute_out = 1; g_search_measure = 0;
            }
        }
    } else if (g_search_state == 3) {
        g_search_measure = 0;
        if (--g_search_frames <= 0) {
            g_demod_ac2 = 0.0; g_demod_dcsum = 0.0; g_demod_n = 0;
            g_demod_re = 0.0; g_demod_im = 0.0; g_demod_phase = 0.0;
            g_search_measure = 1;
            g_search_state = 4; g_search_frames = 4;
        }
    } else if (g_search_state == 4) {
        if (--g_search_frames <= 0) {
            g_search_measure = 0;
            double acr = g_demod_n ? sqrt(g_demod_ac2 / (double)g_demod_n) : 0.0;
            double dcm = g_demod_n ? g_demod_dcsum / (double)g_demod_n : 0.0;
            double tone = g_demod_n ?
                (2.0 * sqrt(g_demod_re * g_demod_re + g_demod_im * g_demod_im) /
                 (double)g_demod_n) : 0.0;
            {
                char tb[128];
                snprintf(tb, sizeof(tb), "cand %.1f Hz acr %.3f dcm %.3f tone %.3f",
                         g_target_hz, acr, dcm, tone);
                trace(tb);
            }
            double score = tone * (acr + 0.02); /* coherent 1k tone weighted by modulation AC */
            if (score > g_search_best_score) {
                g_search_best_score = score;
                g_search_best_hz = g_target_hz;
            }
            g_search_ci++;
            if (g_search_ci < g_search_ncand) {
                g_target_hz = g_search_cands[g_search_ci];
                g_target_have = 0; g_target_base = 0; g_best_cnr = -200.0f;
                g_lock_count = 0; g_locked = 0;
                g_search_state = 3; g_search_frames = 2;
                g_search_mute_out = 1; g_search_measure = 0;
            } else {
                char tb[160];
                g_target_hz = g_search_best_hz;
                g_target_have = 0; g_target_base = 0; g_best_cnr = -200.0f;
                g_lock_count = 0; g_locked = 0;
                g_search_state = 5;
                g_search_mute_out = 0; g_search_measure = 0;
                g_tuned_once = 1; g_auto_search = 0;
                snprintf(tb, sizeof(tb), "search tuned %.1f Hz tone %.3f",
                         g_target_hz, g_search_best_score);
                trace(tb);
            }
        }
    }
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
    static uint16_t pal[256];
    static int pal_ready;
    if (!pal_ready) {
        for (int i = 0; i < 256; i++)
            pal[i] = wf_color((uint8_t)i);
        pal_ready = 1;
    }
    int h = y1 - y0;
    int rh = h / WF_ROWS;
    if (rh < 1) rh = 1;
    for (int r = 0; r < WF_ROWS; r++) {
        int y = y0 + r * rh;
        for (int x = 0; x < WF_COLS; x++) {
            int px = x0 + x * (x1 - x0) / WF_COLS;
            int px2 = x0 + (x + 1) * (x1 - x0) / WF_COLS;
            uint16_t c = pal[wf[r][x]];
            for (int yy = y; yy < y + rh && yy < H; yy++) {
                uint16_t *row = canvas + (size_t)yy * W;
                for (int xx = px; xx < px2 && xx < W; xx++)
                    row[xx] = c;
            }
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
#define AUDIO_RATE 48000

static void audio_flush(void) {
    if (!audio_out_n)
        return;
    if (audio_ok && audio_fd >= 0) {
        ssize_t w = write(audio_fd, audio_out,
                          (size_t)audio_out_n * sizeof(int16_t) * 2);
        if (w < 0 && errno != EAGAIN && errno != EINTR)
            audio_ok = 0;
    }
    audio_out_n = 0;
}

static void audio_close(void) {
    audio_out_n = 0;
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
              "-f", "S16_LE", "-r", "48000", "-c", "2",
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
    audio_fd = fd;
    audio_pid = pid;
    audio_ok = 1;
    fprintf(stderr, "audio: %s -> aplay hw:PWMDAC,0 48k stereo\n", AUDIO_FIFO);
    return 0;
}

static void nco_init(void) {
    if (nco_ready)
        return;
    for (int i = 0; i < NCO_TAB; i++) {
        float ang = 2.0f * (float)M_PI * (float)i / (float)NCO_TAB;
        nco_cos[i] = cosf(ang);
        nco_sin[i] = sinf(ang);
    }
    nco_ready = 1;
}

/* Product detector at g_target_hz, low-pass, fractional decimation to 48 kHz.
 * ADC input is 5 MS/s unsigned 12-bit codes on PF12/ADC1_INP6.
 * Fast path: 2048-entry sin/cos LUT + single-precision accumulators; the old
 * per-sample double-precision phase recurrence was a large A7 load. */
static void audio_process_raw(const uint8_t *buf, int bytes) {
    if (audio_disabled || !audio_ok || audio_fd < 0 || bytes < 2)
        return;
    nco_init();
    float fs_dec = (float)(fs_cur / AUDIO_DECIM);
    if (fs_dec < 1.0f)
        fs_dec = 1.0f;
    float alpha = 1.0f - expf(-2.0f * (float)M_PI * 4500.0f / fs_dec);
    float out_inc = (float)AUDIO_RATE / fs_dec;
    if (g_target_hz != nco_last_target) {
        nco_step = (uint32_t)llround((double)g_target_hz / fs_cur * 4294967296.0);
        nco_last_target = g_target_hz;
        nco_phase = 0;
        lpf_i = lpf_q = lpf_i2 = lpf_q2 = 0.0f;
        audio_acc = 0.0f;
        audio_dc = 0.0f;
        i_acc = q_acc = 0.0f;
        decim_n = 0;
    }

    /* Keep the per-sample state in locals and consume whole 16-sample
     * decimation groups; the previous global-variable loop cost ~34% of the
     * single A7 core at 5 MS/s. */
    int ns = bytes >> 1;
    const int16_t *s = (const int16_t *)(const void *)buf;
    const uint32_t step = nco_step;
    uint32_t phase = nco_phase;
    float ia = (float)i_acc, qa = (float)q_acc;
    float li = lpf_i, lq = lpf_q, li2 = lpf_i2, lq2 = lpf_q2;
    float acc = audio_acc, dc = audio_dc;
    int dn = decim_n;
    int outn = audio_out_n;
    const float inv_dec = 1.0f / (float)AUDIO_DECIM;
    const float agc_scale = 18000.0f * ((float)g_audio_vol / 60.0f);
    const int mute = g_mute;
    int idx_s = 0;

    while (idx_s < ns) {
        int run = AUDIO_DECIM - dn;
        if (run > ns - idx_s)
            run = ns - idx_s;
        for (int k = 0; k < run; k++) {
            float x = (float)s[idx_s + k] - 2048.0f;
            unsigned idx = (phase >> 21) & (NCO_TAB - 1);
            phase += step;
            ia += x * nco_cos[idx];
            qa += x * nco_sin[idx];
        }
        idx_s += run;
        dn += run;
        if (dn < AUDIO_DECIM)
            break;
        dn = 0;

        float xi = ia * inv_dec;
        float xq = qa * inv_dec;
        ia = qa = 0.0f;
        li += alpha * (xi - li);
        lq += alpha * (xq - lq);
        li2 += alpha * (li - li2);
        lq2 += alpha * (lq - lq2);
        acc += out_inc;
        if (acc < 1.0f)
            continue;
        acc -= 1.0f;
        float env = sqrtf(li2 * li2 + lq2 * lq2);
        dc += (env - dc) * 0.0008f;
        if (dc < 0.01f)
            dc = env;
        /* AM envelope normalized by carrier level so weak ADC5 signals
           become audible without changing the volume behaviour. */
        float ac = env - dc;
        if (g_search_measure) {
            double ph = g_demod_phase;
            g_demod_ac2 += (double)ac * ac;
            g_demod_dcsum += dc;
            g_demod_re += (double)ac * cos(ph);
            g_demod_im += (double)ac * sin(ph);
            g_demod_n++;
            g_demod_phase += 2.0 * M_PI * 1000.0 / (double)AUDIO_RATE;
            if (g_demod_phase >= 2.0 * M_PI) g_demod_phase -= 2.0 * M_PI;
        }
        float gain = agc_scale / (dc + 0.75f);
        if (gain > 30000.0f) gain = 30000.0f;
        int v = (int)(ac * gain);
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
    nco_phase = phase;
    i_acc = ia;
    q_acc = qa;
    lpf_i = li;
    lpf_q = lq;
    lpf_i2 = li2;
    lpf_q2 = lq2;
    audio_acc = acc;
    audio_dc = dc;
    decim_n = dn;
    audio_out_n = outn;
    audio_flush();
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
              "-s", "3600", ADC_FIFO, (char *)NULL);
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
    adc.fifo_fd = fd;
    adc.child = pid;
    adc.ok = 1;
    adc.err[0] = 0;
    adc.rate = 5000000;
    fs_cur = 5000000.0;
    trace("adc ok");
    fprintf(stderr, "adc: fifo %s, child %d (adc_capture DTB channel -s 3600)\n",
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
        audio_process_raw(adc_rbuf, (int)rn);
        int ns = (int)(rn / 2);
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
    const char *tname = (g_target_hz >= 900e3 && g_target_hz <= 1100e3)
                            ? "GENERATOR / TEST" : "Hubei Voice";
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
        g_search_frames = 0;
        g_target_hz += step[id];
        if (g_target_hz < 100000) g_target_hz = 100000;
        if (g_target_hz > 1500000) g_target_hz = 1500000;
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
        g_auto_search = 1;
        g_tuned_once = 0;
        g_search_state = 1;
        g_search_frames = 2;
        g_search_mute_out = 0;
        g_search_measure = 0;
        g_search_ncand = 0;
        g_search_ci = 0;
        g_search_best_score = -1.0;
        g_target_have = 0;
        g_target_base = 0;
        g_best_cnr = -200.0f;
        g_lock_count = 0;
        g_locked = 0;
        trace("search requested");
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
        if (!strcmp(argv[i], "--target") && i + 1 < argc)
            g_target_hz = atof(argv[++i]);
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
        adc.ok = 1; adc.rate = 5000000; audio_ok = 1;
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
                sdr_dirty = 1;
            }
            time_t now = time(NULL);
            if (now != last_second) {
                waterfall_push();
                last_second = now;
                sdr_dirty = 1;
            }
        }
        /* Drain the 5 MS/s FIFO continuously.  A fixed sleep here backs up
           the 64 KB pipe and makes the effective ADC rate fall (audio pitch
           drops and ALSA underruns); only idle when the FIFO is empty.
           Rendering stays at ~10 Hz (or immediately on input). */
        if (sdr_dirty || now_s - last_draw >= 0.12) {
            draw_dashboard();
            fb_present();
            last_draw = now_s;
            sdr_dirty = 0;
        }
        if (!had)
            usleep(2000);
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
