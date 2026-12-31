// SPDX-License-Identifier: GPL-2.0
/*
 * GK MP135 simple SDR / antenna dashboard.
 *
 * Reads the mp135-adc-stream mmap ring, computes a 2048-point FFT, and draws
 * a 1280x720 RGB565 dashboard directly to /dev/fb0:
 *   - target frequency and CNR (big)
 *   - signal bar
 *   - shortwave RF 5..15 MHz (5 MS/s baseband 0..2.5 MHz folded)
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
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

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
/* Shortwave mode: g_rf_hz is the real 5-15 MHz RF target shown to the user;
 * g_target_hz is the folded baseband frequency actually fed to the NCO.
 * The 5 MS/s ADC maps rf -> |rf - round(rf/fs)*fs| in 0..2.5 MHz. */
static double g_rf_hz = 6180000.0;
static double g_target_hz = 1180000.0;
static float g_peak_cnr;
static float g_rf_db, g_rf_base, g_rf_delta;
static int g_rf_have;
static float g_best_cnr = -200.0f;
static float g_target_base;
static int g_target_have;
static int g_lock_count, g_locked;
static int g_auto_search = 1;
static int g_tuned_once;
#define SEARCH_MAX_CAND 8
#define SEARCH_NFFT 32768
static int g_search_state; /* 0 idle, 1 delay, 2 avg, 3 settle, 4 measure, 5 done */
static int g_search_frames;
static float g_search_avg[SEARCH_NFFT / 2 + 1];
static float g_search_win[SEARCH_NFFT];
static double g_search_sumw2;
static int g_search_win_ready;
static float g_search_re[SEARCH_NFFT], g_search_im[SEARCH_NFFT];
static float g_search_cand_ratio[SEARCH_MAX_CAND];
static double g_search_prev_hz;
static double g_search_cands[SEARCH_MAX_CAND];
static int g_search_ncand, g_search_ci;
static double g_search_best_score, g_search_best_hz;
static int g_search_failed;
static int g_search_mute_out;
static int g_search_measure;
static double g_demod_ac2, g_demod_dcsum;
static double g_demod_re, g_demod_im, g_demod_phase;
static unsigned long g_demod_n;
static unsigned g_frames;
static double g_last_data_s;
static int g_have_data;

#define SW_LO_HZ   5000000.0
#define SW_HI_HZ  15000000.0
#define SW_STEP_HZ    5000.0

static double rf_alias_hz(double rf)
{
    double k = floor(rf / fs_cur + 0.5);
    double x = rf - k * fs_cur;
    return fabs(x);
}

/* 5-15 MHz is four 2.5 MHz Nyquist zones at fs=5 MS/s:
 * zone 1: 5.0-7.5 MHz -> base 0-2.5 (not inverted)
 * zone 2: 7.5-10.0    -> base 2.5-0 (inverted)
 * zone 3: 10.0-12.5   -> base 0-2.5 (not inverted)
 * zone 4: 12.5-15.0   -> base 2.5-0 (inverted) */
static int rf_zone_of(double rf)
{
    if (rf < 7500000.0) return 1;
    if (rf < 10000000.0) return 2;
    if (rf < 12500000.0) return 3;
    return 4;
}

static double rf_from_zone_alias(int zone, double fa)
{
    switch (zone) {
    case 1: return 5000000.0 + fa;
    case 2: return 10000000.0 - fa;
    case 3: return 10000000.0 + fa;
    default: return 15000000.0 - fa;
    }
}

static void set_rf_target(double rf)
{
    if (rf < SW_LO_HZ) rf = SW_LO_HZ;
    if (rf > SW_HI_HZ) rf = SW_HI_HZ;
    rf = floor(rf / SW_STEP_HZ + 0.5) * SW_STEP_HZ;
    if (rf < SW_LO_HZ) rf = SW_LO_HZ;
    if (rf > SW_HI_HZ) rf = SW_HI_HZ;
    g_rf_hz = rf;
    g_target_hz = rf_alias_hz(rf);
    g_target_have = 0;
    g_target_base = 0;
    g_best_cnr = -200.0f;
    g_lock_count = 0;
    g_locked = 0;
}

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
#define NSDRBTN 10
struct sdr_button {
    int x, y, w, h;
    const char *label;
    int id;
};
static struct sdr_button sdrbtns[NSDRBTN] = {
    {   40, 632, 112, 48, "-100k",  0 },
    {  160, 632, 112, 48, "-5k",    1 },
    {  280, 632, 112, 48, "+5k",    2 },
    {  400, 632, 112, 48, "+100k",  3 },
    {  520, 632, 112, 48, "VOL-",   4 },
    {  640, 632, 112, 48, "VOL+",   5 },
    {  760, 632, 112, 48, "MUTE",   6 },
    {  880, 632, 112, 48, "ZONE",   7 },
    { 1000, 632, 112, 48, "SEARCH", 8 },
    { 1120, 632, 112, 48, "EXIT",   9 },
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
/* 5 MS/s -> 250 kHz 2nd-order CIC (R=20), then 64-tap anti-alias FIR
 * decimated by 5 to 50 kHz, then an 81-tap steep channel FIR (~3.5 kHz).
 * This keeps the old 5 MS/s ADC and 48 kHz PWMDAC path, but removes the
 * old 16-sample boxcar decimator whose weak alias rejection made a strong
 * 774 kHz station appear at 445 kHz. */
#ifndef AUDIO_DECIM
#define AUDIO_DECIM 16
#endif
static int audio_disabled;
#define NCO_TAB 2048
#define AUDIO_BATCH 256
#define CIC_R 20
#define FIR_DEC 5
static int16_t nco_cos_i[NCO_TAB], nco_sin_i[NCO_TAB];
static int nco_ready;
static int16_t audio_out[AUDIO_BATCH * 2];
static int audio_out_n;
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
    float resamp_phase, prev_env;
    int have_prev;
    float dc;
    int out_started;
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

static int snap_mw_hz(double f, double *out) {
    long k = lround(f / 9000.0);
    double c = (double)k * 9000.0;
    if (c < 531000.0 || c > 1602000.0)
        return 0;
    if (fabs(c - f) > 2500.0)
        return 0;
    *out = c;
    return 1;
}

/* High-resolution (32768-point, 153 Hz/bin) search FFT, accumulated only
 * while a search is in progress.  The 2048-point live spectrum gives false
 * 9 kHz-raster candidates because its bins are 2.44 kHz wide; this separates
 * real MW carriers (within ~100 Hz of n*9 kHz) from off-raster board spurs
 * such as 1.000 MHz (1 kHz away from 999 kHz) and 1496.4 kHz. */
static void search_fft_add(const int16_t *s) {
    if (!g_search_win_ready) {
        g_search_sumw2 = 0.0;
        for (int i = 0; i < SEARCH_NFFT; i++) {
            g_search_win[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * i /
                                                  (SEARCH_NFFT - 1));
            g_search_sumw2 += (double)g_search_win[i] * g_search_win[i];
        }
        g_search_win_ready = 1;
    }
    double mean = 0;
    for (int i = 0; i < SEARCH_NFFT; i++) mean += s[i];
    mean /= SEARCH_NFFT;
    for (int i = 0; i < SEARCH_NFFT; i++) {
        g_search_re[i] = (float)((double)s[i] - mean) * g_search_win[i];
        g_search_im[i] = 0.0f;
    }
    fft(g_search_re, g_search_im, SEARCH_NFFT);
    double norm = 1.0 / ((double)SEARCH_NFFT * g_search_sumw2);
    for (int i = 0; i <= SEARCH_NFFT / 2; i++) {
        double p = ((double)g_search_re[i] * g_search_re[i] +
                    (double)g_search_im[i] * g_search_im[i]) * norm;
        g_search_avg[i] += (float)p;
    }
}

static float search_local_floor(int k0)
{
    float v[16];
    int n = 0;
    for (int o = -10; o <= -3; o++) {
        int k = k0 + o;
        if (k >= 0 && k <= SEARCH_NFFT / 2) v[n++] = g_search_avg[k];
    }
    for (int o = 3; o <= 10; o++) {
        int k = k0 + o;
        if (k >= 0 && k <= SEARCH_NFFT / 2) v[n++] = g_search_avg[k];
    }
    if (n <= 0) return 1e-30f;
    for (int i = 1; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (v[j] < v[i]) { float t = v[i]; v[i] = v[j]; v[j] = t; }
    return v[n / 2] + 1e-30f;
}

static void spectrum_update(const int16_t *s, int n, const int16_t *search_buf) {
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
    int lo = (int)(20e3 / fs_cur * NFFT);
    int hi = (int)(2490e3 / fs_cur * NFFT);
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
        g_search_prev_hz = g_rf_hz;
        g_search_failed = 0;
        g_search_state = 1;
        g_search_frames = 6;
    }
    if (g_search_state == 1) {
        if (--g_search_frames <= 0) {
            g_search_state = 2;
            g_search_frames = 0;
            for (int i = 0; i <= SEARCH_NFFT / 2; i++) g_search_avg[i] = 0.0f;
        }
    } else if (g_search_state == 2) {
        if (search_buf)
            search_fft_add(search_buf);
        g_search_frames++;
        if (g_search_frames >= 6) {
            struct sc { float ratio; double hz; } top[SEARCH_MAX_CAND];
            int ntop = 0;
            /* Scan the current 2.5 MHz Nyquist zone in 5 kHz shortwave
               steps.  The baseband image of each RF channel is checked for
               a narrow carrier; rank by local carrier/noise. */
            int zone = rf_zone_of(g_rf_hz);
            double rf_lo = 5000000.0 + (double)(zone - 1) * 2500000.0;
            double rf_hi = rf_lo + 2500000.0;
            /* Only standard SW broadcast meter bands inside the current
               2.5 MHz Nyquist zone.  This avoids mapping an alias of a
               station from another zone (e.g. 9.595 MHz -> 405 kHz) onto
               a non-broadcast RF frequency such as 5.405 MHz in zone 1. */
            static const double bands[][2] = {
                { 5000000.0,  5060000.0 },   /* 60 m edge */
                { 5900000.0,  6200000.0 },   /* 49 m */
                { 7200000.0,  7600000.0 },   /* 41 m */
                { 9400000.0,  9900000.0 },   /* 31 m */
                {11600000.0, 12100000.0 },   /* 25 m */
                {13600000.0, 13800000.0 },   /* 21 m */
                {15100000.0, 15800000.0 },   /* 19 m band edge (SW mode stops at 15 MHz) */
            };
            for (unsigned bi = 0; bi < sizeof(bands) / sizeof(bands[0]); bi++) {
                double lo = bands[bi][0] > rf_lo ? bands[bi][0] : rf_lo;
                double hi = bands[bi][1] < rf_hi ? bands[bi][1] : rf_hi;
                if (hi < lo)
                    continue;
                double rf = ceil(lo / SW_STEP_HZ) * SW_STEP_HZ;
                for (; rf <= hi + 1.0; rf += SW_STEP_HZ) {
                    double fa = rf_alias_hz(rf);
                    if (fa < 30e3 || fa > fs_cur / 2.0 - 30e3)
                        continue;
                    /* Ignore the permanent board spurs at 1.000/2.000 MHz
                       (with 15 kHz margin covers the 1.008 MHz spur too). */
                    if (fabs(fa - 1000000.0) < 15000.0 ||
                        fabs(fa - 2000000.0) < 15000.0)
                        continue;
                    int k0 = (int)lround(fa / fs_cur * SEARCH_NFFT);
                    if (k0 < 1 || k0 >= SEARCH_NFFT / 2)
                        continue;
                    float pbest = 0.0f;
                    for (int k = k0 - 2; k <= k0 + 2; k++) {
                        if (k < 0 || k > SEARCH_NFFT / 2) continue;
                        if (g_search_avg[k] > pbest) pbest = g_search_avg[k];
                    }
                    float floor = search_local_floor(k0);
                    float ratio = pbest / floor;
                    if (ratio < 3.0f)
                        continue;
                    int pos = ntop;
                    for (int i = 0; i < ntop; i++)
                        if (ratio > top[i].ratio) { pos = i; break; }
                    if (pos >= SEARCH_MAX_CAND) continue;
                    if (ntop < SEARCH_MAX_CAND) ntop++;
                    for (int i = ntop - 1; i > pos; i--) top[i] = top[i - 1];
                    top[pos].ratio = ratio;
                    top[pos].hz = rf;
                }
            }
            g_search_ncand = 0;
            for (int i = 0; i < ntop; i++) {
                g_search_cands[g_search_ncand] = top[i].hz;
                g_search_cand_ratio[g_search_ncand] = top[i].ratio;
                g_search_ncand++;
                {
                    char tb[128];
                    snprintf(tb, sizeof(tb), "peak RF %.0f Hz ratio %.1f",
                             top[i].hz, top[i].ratio);
                    trace(tb);
                }
            }
            if (g_search_ncand <= 0) {
                set_rf_target(g_search_prev_hz);
                g_search_state = 5;
                g_search_mute_out = 0; g_search_measure = 0;
                g_tuned_once = 1; g_auto_search = 0;
                g_search_failed = 1;
                trace("search no carrier, kept target");
            } else {
                g_search_ci = 0;
                g_search_best_score = -1.0;
                g_search_best_hz = g_search_cands[0];
                set_rf_target(g_search_cands[0]);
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
                snprintf(tb, sizeof(tb), "cand RF %.0f Hz acr %.3f dcm %.3f tone %.3f",
                         g_rf_hz, acr, dcm, tone);
                trace(tb);
            }
            double score = (dcm > 0.02) ? acr : 0.0; /* prefer modulated SW stations */
            if (score > g_search_best_score) {
                g_search_best_score = score;
                g_search_best_hz = g_rf_hz;
            }
            g_search_ci++;
            if (g_search_ci < g_search_ncand) {
                set_rf_target(g_search_cands[g_search_ci]);
                g_search_state = 3; g_search_frames = 2;
                g_search_mute_out = 1; g_search_measure = 0;
            } else {
                char tb[160];
                double need = 0.12;
                if (g_search_best_score < need) {
                    set_rf_target(g_search_prev_hz);
                    g_search_failed = 1;
                    snprintf(tb, sizeof(tb),
                             "search weak %.3f (need %.2f), kept RF %.0f Hz",
                             g_search_best_score, need, g_rf_hz);
                } else {
                    set_rf_target(g_search_best_hz);
                    g_search_failed = 0;
                    snprintf(tb, sizeof(tb), "search tuned RF %.0f Hz score %.3f",
                             g_rf_hz, g_search_best_score);
                }
                g_search_state = 5;
                g_search_mute_out = 0; g_search_measure = 0;
                g_tuned_once = 1; g_auto_search = 0;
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
        double f = (double)x / (WF_COLS - 1) * 2500e3;
        int b = (int)lround(f / fs_cur * NFFT);
        int b2 = (int)lround((f + 2500e3 / WF_COLS) / fs_cur * NFFT);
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
        double a = 2.0 * M_PI * (double)i / (double)NCO_TAB;
        nco_cos_i[i] = (int16_t)lround(cos(a) * 2048.0);
        nco_sin_i[i] = (int16_t)lround(sin(a) * 2048.0);
    }
    nco_ready = 1;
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
        b = vrev64q_f32(b); b = vextq_f32(b, b, 2);
        float32x4_t c = vaddq_f32(a, b);
        float32x4_t h = vld1q_f32(s1_coef + k);
        ai = vmlaq_f32(ai, c, h);
        a = vld1q_f32(rq + p + k);
        b = vld1q_f32(rq + p + 60 - k);
        b = vrev64q_f32(b); b = vextq_f32(b, b, 2);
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
        b = vrev64q_f32(b); b = vextq_f32(b, b, 2);
        float32x4_t c = vaddq_f32(a, b);
        float32x4_t h = vld1q_f32(s2_coef + k);
        ai = vmlaq_f32(ai, c, h);
        a = vld1q_f32(rq + p + k);
        b = vld1q_f32(rq + p + 77 - k);
        b = vrev64q_f32(b); b = vextq_f32(b, b, 2);
        c = vaddq_f32(a, b);
        aq = vmlaq_f32(aq, c, h);
    }
    float m = s2_coef[40];
    *yi = hsum4_f32(ai) + m * ri[p + 40];
    *yq = hsum4_f32(aq) + m * rq[p + 40];
}
#endif

static void audio_dsp_reset(double target_hz) {
    memset(&adsp, 0, sizeof(adsp));
    adsp.step = (uint32_t)llround(target_hz / fs_cur * 4294967296.0);
    adsp_target = target_hz;
}

static void audio_process_raw(const uint8_t *buf, int bytes) {
    if (audio_disabled || !audio_ok || audio_fd < 0 || bytes < 2)
        return;
    if (g_target_hz != adsp_target)
        audio_dsp_reset(g_target_hz);
    nco_init();
    audio_dsp_t *d = &adsp;
    const int16_t *s = (const int16_t *)(const void *)buf;
    const int16_t *cost = nco_cos_i, *sint = nco_sin_i;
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
        for (int k = 0; k < take; k++) {
            int32_t x = (int32_t)s[si + k] - 2048;
            uint32_t idx = phase >> 21;
            phase += step;
            int32_t mi = x * (int32_t)cost[idx];
            int32_t mq = -x * (int32_t)sint[idx];
            ci1 += (uint32_t)mi; ci2 += ci1;
            cq1 += (uint32_t)mq; cq2 += cq1;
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
        float I = (float)(int32_t)d2i * (1.0f / (400.0f * 2048.0f));
        float Q = (float)(int32_t)d2q * (1.0f / (400.0f * 2048.0f));
        int p = d->s1pos - 1;
        if (p < 0) p = 63;
        d->s1pos = p;
        d->s1i[p] = d->s1i[p + 64] = I;
        d->s1q[p] = d->s1q[p + 64] = Q;
        if (++d->s1dec < FIR_DEC)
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
                d->dc += (out - d->dc) * 0.0008f;
            }
            if (d->dc < 0.01f)
                d->dc = out;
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
            float gain = agc_scale / (d->dc + 0.75f);
            if (gain > 30000.0f) gain = 30000.0f;
            float vf = ac * gain;
            int v = (int)vf;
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
            d->resamp_phase += (float)(fs_cur / ((double)CIC_R * FIR_DEC) / (double)AUDIO_RATE);
        }
        d->resamp_phase -= 1.0f;
        d->prev_env = env;
    }
    d->phase = phase; d->step = step;
    d->ci1 = ci1; d->ci2 = ci2; d->cq1 = cq1; d->cq2 = cq2;
    d->pi2 = pi2; d->pd1i = pd1i; d->pq2 = pq2; d->pd1q = pd1q;
    d->cic_cnt = cic_cnt;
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
    double t = f / 2500e3;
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
    text(20, 14, "V10 SDR / SW 5-15 MHz", C_WHITE, 3);
    textf(W - 300, 20, C_CYAN, 2, "ADC %.3f MS/s", fs_cur / 1e6);
    textf(W - 300, 38, adc.ok ? C_GREEN : C_RED, 1, "%s",
          adc.ok ? "ADC RUN" : "ADC WAIT");

    /* target / CNR panel */
    fill_rect(20, 64, W - 40, 136, C_PANEL2);
    int zone = rf_zone_of(g_rf_hz);
    double zone_lo = 5.0 + 2.5 * (zone - 1);
    double zone_hi = zone_lo + 2.5;
    double peak_rf = rf_from_zone_alias(zone, g_peak_hz);
    textf(36, 76, C_WHITE, 3, "RF TARGET  %.3f MHz", g_rf_hz / 1e6);
    textf(560, 76, C_GRAY, 1, "SW BAND ZONE %d (%.1f-%.1f MHz)",
          zone, zone_lo, zone_hi);
    textf(36, 108, cnr_color(g_cnr), 6, "CNR %5.1f dB", g_cnr);
    textf(760, 96, C_GRAY, 1,
          "BASE PEAK %.3f MHz -> RF %.3f MHz  CNR %.1f dB",
          g_peak_hz / 1e6, peak_rf / 1e6, g_peak_cnr);
    textf(760, 112, C_GRAY, 2, "BEST CNR %5.1f dB", g_best_cnr);
    uint16_t rfc = g_rf_delta > 1.0f ? C_GREEN :
                   (g_rf_delta < -1.0f ? C_RED : C_GRAY);
    textf(760, 136, rfc, 2, "RF delta %+5.1f dB", g_rf_delta);
    textf(760, 160, C_CYAN, 1, "TUNE ANTENNA TO %.3f MHz",
          g_rf_hz / 1e6);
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

    /* status banner: make it explicit when SEARCH refuses weak/aliased input */
    fill_rect(20, 204, W - 40, 24, g_locked ? C_GREEN : C_PANEL);
    if (g_locked) {
        textf(36, 208, C_BLACK, 2,
              "SUCCESS / TUNED RF %.3f MHz  CNR %.1f dB  (+%.1f dB)",
              g_rf_hz / 1e6, g_cnr, g_cnr - g_target_base);
    } else if (g_auto_search || (g_search_state >= 1 && g_search_state <= 4)) {
        textf(36, 208, C_WHITE, 2,
              "SEARCHING SW IN ZONE %d (5 kHz raster; base %.3f MHz)",
              zone, g_target_hz / 1e6);
    } else if (g_search_failed) {
        textf(36, 208, C_YELLOW, 2,
              "NO AUDIBLE SW AT %.3f MHz - TUNE ANTENNA; KEPT TARGET",
              g_rf_hz / 1e6);
    } else {
        textf(36, 208, C_WHITE, 2,
              "MANUAL RF %.3f MHz - TUNE ANTENNA TO THIS FREQUENCY",
              g_rf_hz / 1e6);
    }

    /* spectrum panel */
    fill_rect(20, 234, W - 40, 216, C_PANEL);
    textf(36, 240, C_WHITE, 2,
          "BASEBAND 0 - 2.5 MHz  (5 MS/s fold; RF %.3f MHz)",
          g_rf_hz / 1e6);
    int x0 = 80, x1 = 1240, y0 = 268, y1 = 430;
    for (int f = 0; f <= 2500; f += 500) {
        int x = freq_to_x((double)f * 1e3, x0, x1);
        line(x, y0, x, y1, C_GRID, 1);
        textf(x - 12, y1 + 6, C_GRAY, 1, "%.1f", f / 1000.0);
    }
    for (int d = -100; d <= -20; d += 20) {
        int y = db_to_y((float)d, y0, y1);
        line(x0, y, x1, y, C_GRID, 1);
        textf(24, y - 4, C_GRAY, 1, "%d", d);
    }
    int lx = -1, ly = -1;
    for (int x = x0; x <= x1; x++) {
        double f = (double)(x - x0) / (x1 - x0) * 2500e3;
        int b = (int)lround(f / fs_cur * NFFT);
        int b2 = (int)lround((f + 2500e3 / (x1 - x0)) / fs_cur * NFFT);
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
    text(36, 468, "WATERFALL  0-2.5 MHz baseband (last 10 s)", C_WHITE, 2);
    waterfall_draw(80, 496, 1240, 610);
    int wx = freq_to_x(g_target_hz, 80, 1240);
    line(wx, 496, wx, 610, C_RED, 1);

    /* radio control bar */
    fill_rect(20, 625, W - 40, 74, C_PANEL);
    for (int i = 0; i < NSDRBTN; i++)
        draw_sdr_button(&sdrbtns[i], ui_focus == i,
                        (i == 6 && g_mute) || (i == 8 && g_auto_search));
    textf(40, 684, C_GRAY, 1,
          "VOL %3d%% %s | AUDIO %s | STEP 5/100k | ZONE %d/4 | AUTO %s | ESC EXIT",
          g_audio_vol, g_mute ? "MUTE" : "", audio_ok ? "PWM" : "OFF",
          zone, g_auto_search ? "ON" : "OFF");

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
          "F%06u  DATA %.1fs  |  RF %.3f MHz  |  base %.3f MHz  |  %s",
          g_frames, age, g_rf_hz / 1e6, g_target_hz / 1e6,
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
        /* Shortwave: 5.0-15.0 MHz in 5 kHz raster, matching the 5-15 MHz shortwave band.
           The NCO tunes the folded baseband image; display stays real RF. */
        static const double step[4] = { -100000, -5000, 5000, 100000 };
        g_auto_search = 0;
        g_search_failed = 0;
        g_tuned_once = 1;
        g_search_state = 0;
        g_search_mute_out = 0;
        g_search_measure = 0;
        g_search_frames = 0;
        set_rf_target(g_rf_hz + step[id]);
        break;
    }
    case 4: if (g_audio_vol > 0) g_audio_vol -= 5; break;
    case 5: if (g_audio_vol < 100) g_audio_vol += 5; break;
    case 6: g_mute = !g_mute; break;
    case 7: {
        /* Four 2.5 MHz zones fold to the same 0-2.5 MHz baseband.  Cycle the
           RF interpretation of the current baseband target so the display
           can be matched to the RF the antenna loop is actually tuned to. */
        int z = rf_zone_of(g_rf_hz);
        int nz = (z % 4) + 1;
        double fa = g_target_hz;
        double rf = rf_from_zone_alias(nz, fa);
        g_auto_search = 0;
        g_search_failed = 0;
        g_tuned_once = 1;
        g_search_state = 0;
        g_search_mute_out = 0;
        g_search_measure = 0;
        g_search_frames = 0;
        set_rf_target(rf);
        trace("zone cycle");
        break;
    }
    case 8:
        g_auto_search = 1;
        g_search_failed = 0;
        g_tuned_once = 0;
        g_search_prev_hz = g_rf_hz;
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
    case 9: stop_req = 1; break;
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
                    case KEY_Z: sdr_action(7); break;
                    case KEY_S: sdr_action(8); break;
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
            set_rf_target(atof(argv[++i]));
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

    int16_t samples[SEARCH_NFFT];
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
        int had = adc_latest(samples, SEARCH_NFFT);
        if (had) {
            if (now_s - last_spec >= 0.10) {
                spectrum_update(samples + SEARCH_NFFT - NFFT, NFFT, samples);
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
