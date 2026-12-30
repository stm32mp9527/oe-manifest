/*
 * MP13xSIP V10 deconstructivist dashboard.
 * Direct framebuffer renderer for 800x480 RGB565 (also works on 32bpp).
 *
 * Build host preview:
 *   gcc -O2 -DHOST_PREVIEW -o dashboard_host dashboard.c -lm
 *   ./dashboard_host --shot /tmp/dash.ppm
 *
 * Build ARM static:
 *   arm-linux-gnueabihf-gcc -static -O2 -o mp13-dashboard dashboard.c -lm
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <math.h>
#include <time.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <linux/input.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "font8x8_basic.h"
#include "logo_bits.h"

#define W 800
#define H 480
/* The panel is mounted upside down: keep the vertical flip, mirror X only. */
#ifndef FLIP_X
#define FLIP_X 1
#endif
#define PI 3.14159265358979323846

/* ---------- palette ---------- */
static inline uint16_t C(int r, int g, int b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
#define BG      C(8, 8, 8)
#define PANEL   C(13, 13, 13)
#define PAPER   C(237, 232, 220)
#define RED     C(216, 52, 42)
#define RED2    C(150, 28, 22)
#define CYAN    C(33, 212, 212)
#define YELLOW  C(242, 193, 78)
#define GRAY    C(110, 106, 99)
#define DIM     C(42, 42, 42)
#define DIM2    C(24, 24, 24)
#define WHITE   C(255, 255, 255)
#define BLACK   C(0, 0, 0)

/* ---------- global buffer ---------- */
static uint16_t fb[W * H];
static volatile sig_atomic_t shot_req = 0;
static volatile sig_atomic_t stop_req = 0;

/* ---------- interactive UI ---------- */
#define NBTN 4
struct ui_button {
    int x, y, w, h;
    const char *label;
    int id;
};

static struct ui_button buttons[NBTN] = {
    {  70, 432, 170, 38, "01  PLAY MUSIC", 0 },
    { 250, 432, 170, 38, "02  TERMINAL",   1 },
    { 430, 432, 170, 38, "03  VIDEO",      2 },
    { 610, 432, 170, 38, "04  SCOPE",      3 },
};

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
}
static int ui_focus = -1;
static int music_on = 0;
static int scope_on = 0;
static int scope_trig_mode = 0; /* 0 auto, 1 normal, 2 single */
static int scope_edge = 0;      /* 0 rise, 1 fall */
static int scope_level = -1;    /* -1 auto, else raw code */
static int scope_view = 200;    /* samples, derived from T/div and fs */
static int scope_auto = 1;      /* auto timebase */
static int scope_tdiv_idx = 9;  /* 400 us/div default */
static int scope_smp = -1;      /* ADC SMP code currently loaded */
static double scope_fs = 5000000.0;
static double scope_auto_last = -10.0;
static const double scope_tdivs[13] = {
    0.5e-6, 1e-6, 2e-6, 4e-6, 10e-6, 20e-6, 50e-6,
    100e-6, 200e-6, 400e-6, 800e-6, 1600e-6, 3200e-6
};
static const int scope_tsmp[13] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 4, 6 };
static void scope_apply_timebase(void);
static int scope_gain = 0;      /* 0 auto, 1..7 V/div index */
static const double scope_vdivs[7] = { 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0 };
static int scope_center = 2048; /* raw code at screen center */
static int scope_trig_pos = 25; /* trigger position, percent from left */
static int scope_run = 1;
static int scope_ac = 0;
static int scope_interp = 1;
static int scope_inv = 0;
static int scope_cur_on = 0;
static int scope_fft = 0;
static int scope_pos = 0;
static int scope_freeze = 0;
static int scope_start = 2;
static int scope_c1 = 60, scope_c2 = 140;
static char ui_status[64] = "READY";

static int in_fds[32];
static int in_used[32];
static int n_in = 0;
static double last_scan = -10.0;

/* ---------- drawing primitives ---------- */
static inline void putpx(int x, int y, uint16_t c) {
    if ((unsigned)x < W && (unsigned)y < H) fb[y * W + x] = c;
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

static void rect(int x, int y, int w, int h, uint16_t c, int t) {
    fill_rect(x, y, w, t, c);
    fill_rect(x, y + h - t, w, t, c);
    fill_rect(x, y, t, h, c);
    fill_rect(x + w - t, y, t, h, c);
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

static void fill_tri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) {
    int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
    int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= W) maxx = W - 1;
    if (maxy >= H) maxy = H - 1;
    long d = (long)(y1 - y2) * (x0 - x2) + (long)(x2 - x1) * (y0 - y2);
    if (d == 0) return;
    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            long a = (long)(y1 - y2) * (x - x2) + (long)(x2 - x1) * (y - y2);
            long b = (long)(y2 - y0) * (x - x2) + (long)(x0 - x2) * (y - y2);
            long e = (long)(y0 - y1) * (x - x2) + (long)(x1 - x0) * (y - y2);
            if ((a >= 0 && b >= 0 && e >= 0) || (a <= 0 && b <= 0 && e <= 0))
                fb[y * W + x] = c;
        }
    }
}

/* ---------- text ---------- */
static void glyph(int x, int y, unsigned char ch, uint16_t c, int s) {
    ch &= 0x7F;
    for (int row = 0; row < 8; row++) {
        unsigned char bits = (unsigned char)font8x8_basic[ch][row];
        for (int col = 0; col < 8; col++) {
            if (bits & (1u << col))
                fill_rect(x + col * s, y + row * s, s, s, c);
        }
    }
}

static int text(int x, int y, const char *str, uint16_t c, int s, int track) {
    int cx = x;
    for (; *str; str++) {
        glyph(cx, y, (unsigned char)*str, c, s);
        cx += 8 * s + track;
    }
    return cx;
}

static int twidth(const char *str, int s, int track) {
    return (int)strlen(str) * (8 * s + track) - (strlen(str) ? track : 0);
}

static void draw_button(const struct ui_button *b, int hover, int active,
                        const char *label) {
    uint16_t border = hover ? CYAN : (active ? RED : GRAY);
    uint16_t fill = active ? RED2 : (hover ? DIM : BLACK);
    uint16_t fg = active ? PAPER : (hover ? CYAN : PAPER);
    rect(b->x, b->y, b->w, b->h, border, 1);
    fill_rect(b->x + 1, b->y + 1, b->w - 2, b->h - 2, fill);
    int tw = twidth(label, 1, 1);
    text(b->x + (b->w - tw) / 2, b->y + 14, label, fg, 1, 1);
}

/* rotate 90 deg clockwise: glyph top-to-bottom, then advance downward */
static void glyph_r90(int x, int y, unsigned char ch, uint16_t c, int s) {
    ch &= 0x7F;
    for (int row = 0; row < 8; row++) {
        unsigned char bits = (unsigned char)font8x8_basic[ch][row];
        for (int col = 0; col < 8; col++) {
            if (bits & (1u << col))
                fill_rect(x + (7 - row) * s, y + col * s, s, s, c);
        }
    }
}

static int text_r90(int x, int y, const char *str, uint16_t c, int s, int track) {
    int cy = y;
    for (; *str; str++) {
        glyph_r90(x, cy, (unsigned char)*str, c, s);
        cy += 8 * s + track;
    }
    return cy;
}

/* ---------- interactive UI / actions ---------- */
static int music_running(void) {
    /* The bracket prevents pgrep from matching the shell that runs pgrep. */
    return system("pgrep -f '/root/[p]wm_mp3_loop.sh' >/dev/null 2>&1") == 0 ||
           system("pgrep -f '/root/[p]wm_wav_loop.sh' >/dev/null 2>&1") == 0;
}

static void action_music(void) {
    system("/root/pwm-dac-load.sh");
    if (music_on || music_running()) {
        system("/root/pwm_mp3_loop_stop.sh >/dev/null 2>&1");
        system("/root/pwm_wav_loop_stop.sh >/dev/null 2>&1");
        /* STOP MUSIC returns the three main scope modes to AUTO.  Do not
           touch edge, coupling, invert, cursors, trigger level/position,
           vertical center or RUN state. */
        scope_trig_mode = 0;
        scope_freeze = 0;
        scope_auto = 1;
        scope_tdiv_idx = 9;
        scope_gain = 0;
        scope_auto_last = -10.0;
        scope_apply_timebase();
        music_on = 0;
        snprintf(ui_status, sizeof(ui_status), "MUSIC STOPPED");
    } else {
        system("/root/pwm_mp3_loop_stop.sh >/dev/null 2>&1");
        system("/root/pwm_wav_loop_stop.sh >/dev/null 2>&1");
        system("setsid /root/pwm_wav_loop.sh /root/demo_chime.wav "
               ">/tmp/pwm_wav_loop.log 2>&1 </dev/null &");
        /* Music preset: only the two requested scope ranges.  Trigger,
           coupling, invert, cursors, level, position and RUN state are
           deliberately left untouched. */
        scope_tdiv_idx = 12;   /* 3.20 ms/div */
        scope_gain = 4;        /* 200 mV/div */
        scope_auto = 0;
        scope_apply_timebase();
        music_on = 1;
        snprintf(ui_status, sizeof(ui_status), "MUSIC PLAYING");
    }
}

static void action_terminal(void) {
    if (music_on || music_running())
        action_music();
    snprintf(ui_status, sizeof(ui_status), "TERMINAL / exit RETURNS");
    system("systemctl start mp13-terminal.service");
    snprintf(ui_status, sizeof(ui_status), "READY");
}

static void action_video(void) {
    system("/root/pwm-dac-load.sh");
    if (music_on || music_running())
        action_music();
    snprintf(ui_status, sizeof(ui_status), "VIDEO / ESC OR CLICK");
    system("/root/mp13-video-play.sh");
    music_on = 0;
    snprintf(ui_status, sizeof(ui_status), "READY");
}

static void action(int id) {
    if (scope_on) {
        switch (id) {
        case 0: scope_trig_mode = (scope_trig_mode + 1) % 3; scope_freeze = 0; scope_run = 1; break;
        case 1:
            if (scope_auto) {
                scope_auto = 0;
                scope_tdiv_idx = 0;
            } else if (scope_tdiv_idx < 12) {
                scope_tdiv_idx++;
            } else {
                scope_auto = 1;
                scope_tdiv_idx = 9;
            }
            scope_apply_timebase();
            if (scope_view < 2) scope_view = 2;
            if (scope_c1 >= scope_view) scope_c1 = scope_view - 1;
            if (scope_c2 >= scope_view) scope_c2 = scope_view - 1;
            break;
        case 2: scope_gain = (scope_gain + 1) % 8; break;
        case 3: scope_on = 0; snprintf(ui_status, sizeof(ui_status), "SCOPE OFF"); break;
        default: break;
        }
        return;
    }
    switch (id) {
    case 0: action_music(); break;
    case 1: action_terminal(); break;
    case 2: action_video(); break;
    case 3:
        scope_on = !scope_on;
        snprintf(ui_status, sizeof(ui_status), scope_on ? "SCOPE ON" : "SCOPE OFF");
        break;
    default: break;
    }
}

static int hit_test(int x, int y) {
    for (int i = 0; i < NBTN; i++) {
        struct ui_button *b = &buttons[i];
        if (x >= b->x && x < b->x + b->w &&
            y >= b->y && y < b->y + b->h)
            return i;
    }
    return -1;
}

static int abs_x_max[32], abs_y_max[32];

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

static void scope_autoset(void);
static int scope_header_hit(int x, int y);
static void scope_header_action(int id);

static int scope_key(int code) {
    switch (code) {
    case KEY_1: action(0); return 1;
    case KEY_2: action(1); return 1;
    case KEY_3: action(2); return 1;
    case KEY_4: action(3); return 1;
    case KEY_T: scope_trig_mode = (scope_trig_mode + 1) % 3; scope_freeze = 0; scope_run = 1; return 1;
    case KEY_E: scope_edge ^= 1; return 1;
    case KEY_A: scope_ac ^= 1; return 1;
    case KEY_I: scope_inv ^= 1; return 1;
    case KEY_C: scope_cur_on ^= 1; return 1;
    case KEY_F: scope_fft ^= 1; return 1;
    case KEY_R:
        scope_run = !scope_run;
        if (scope_run) scope_freeze = 0;
        return 1;
    case KEY_S: scope_autoset(); return 1;
    case KEY_UP: scope_level = (scope_level < 0 ? 2048 : scope_level) + 100; if (scope_level > 4095) scope_level = 4095; return 1;
    case KEY_DOWN: scope_level = (scope_level < 0 ? 2048 : scope_level) - 100; if (scope_level < 0) scope_level = 0; return 1;
    case KEY_LEFT:
        if (scope_cur_on) { if (scope_c1 > 0) scope_c1--; }
        else { scope_trig_pos -= 5; if (scope_trig_pos < 5) scope_trig_pos = 5; }
        return 1;
    case KEY_RIGHT:
        if (scope_cur_on) { if (scope_c1 < scope_view - 1) scope_c1++; }
        else { scope_trig_pos += 5; if (scope_trig_pos > 95) scope_trig_pos = 95; }
        return 1;
    case KEY_COMMA: if (scope_cur_on && scope_c2 > 0) scope_c2--; return 1;
    case KEY_DOT: if (scope_cur_on && scope_c2 < scope_view - 1) scope_c2++; return 1;
    case KEY_0: scope_level = -1; return 1;
    case KEY_O: scope_interp ^= 1; return 1;
    case KEY_M: action_music(); return 1;
    }
    return 0;
}

static int scope_hit_small(int x, int y) {
    if (y < 402 || y >= 420) return -1;
    int i = (x - 70) / 60;
    if (i >= 0 && i < 12 && x < 70 + i * 60 + 56) return i;
    return -1;
}

static void scope_small_action(int id) {
    switch (id) {
    case 0: scope_fft ^= 1; break;
    case 1: scope_cur_on ^= 1; break;
    case 2: scope_ac ^= 1; break;
    case 3: scope_inv ^= 1; break;
    case 4: scope_edge ^= 1; break;
    case 5: scope_level = (scope_level < 0 ? 2048 : scope_level) - 100; if (scope_level < 0) scope_level = 0; break;
    case 6: scope_level = (scope_level < 0 ? 2048 : scope_level) + 100; if (scope_level > 4095) scope_level = 4095; break;
    case 7: scope_level = -1; break;
    case 8: scope_trig_pos -= 5; if (scope_trig_pos < 5) scope_trig_pos = 5; break;
    case 9: scope_trig_pos += 5; if (scope_trig_pos > 95) scope_trig_pos = 95; break;
    case 10: scope_interp ^= 1; break;
    case 11: action_music(); break;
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
            if (ev.type == EV_REL) {
                if (ev.code == REL_X)
                    mouse_x += invert_x ? -ev.value : ev.value;
                if (ev.code == REL_Y)
                    mouse_y += invert_y ? -ev.value : ev.value;
                if (scope_on && ev.code == REL_WHEEL) {
                    if (scope_gain == 0) scope_gain = 5; /* 500 mV/div */
                    int step = (int)(scope_vdivs[scope_gain - 1] * 4096.0 / 3.3 / 4.0);
                    if (step < 8) step = 8;
                    scope_center -= ev.value * step;
                    if (scope_center < 0) scope_center = 0;
                    if (scope_center > 4095) scope_center = 4095;
                }
                if (mouse_x < 0) mouse_x = 0;
                if (mouse_x >= W) mouse_x = W - 1;
                if (mouse_y < 0) mouse_y = 0;
                if (mouse_y >= H) mouse_y = H - 1;
                if (scope_on && scope_cur_on) {
                    int v = scope_view;
                    if (v > 2) {
                        int nx = (mouse_x - 70) * (v - 1) / (W - 80);
                        if (nx < 0) nx = 0;
                        if (nx >= v) nx = v - 1;
                        scope_c1 = nx;
                    }
                }
                ui_focus = hit_test(mouse_x, mouse_y);
            } else if (ev.type == EV_ABS) {
                if (ev.code == ABS_X && abs_x_max[i] > 0) {
                    int v = ev.value * (W - 1) / abs_x_max[i];
                    mouse_x = invert_x ? (W - 1 - v) : v;
                }
                if (ev.code == ABS_Y && abs_y_max[i] > 0) {
                    int v = ev.value * (H - 1) / abs_y_max[i];
                    mouse_y = invert_y ? (H - 1 - v) : v;
                }
                ui_focus = hit_test(mouse_x, mouse_y);
            } else if (ev.type == EV_KEY && ev.value == 1) {
                if (scope_on && scope_key(ev.code))
                    break;
                switch (ev.code) {
                case BTN_LEFT: {
                    int hid = scope_on ? scope_header_hit(mouse_x, mouse_y) : -1;
                    if (hid >= 0) { scope_header_action(hid); break; }
                    int sid = scope_on ? scope_hit_small(mouse_x, mouse_y) : -1;
                    if (sid >= 0) { scope_small_action(sid); break; }
                    int id = hit_test(mouse_x, mouse_y);
                    if (id >= 0)
                        action(id);
                    break;
                }
                case BTN_RIGHT: {
                    if (scope_on && scope_cur_on) {
                        int v = scope_view;
                        int nx = (mouse_x - 70) * (v - 1) / (W - 80);
                        if (nx < 0) nx = 0;
                        if (nx >= v) nx = v - 1;
                        scope_c2 = nx;
                    }
                    break;
                }
                case KEY_1: action(0); break;
                case KEY_2: action(1); break;
                case KEY_3: action(2); break;
                case KEY_4: action(3); break;
                case KEY_UP:
                    ui_focus = ui_focus <= 0 ? NBTN - 1 : ui_focus - 1;
                    break;
                case KEY_DOWN:
                    ui_focus = (ui_focus + 1) % NBTN;
                    break;
                case KEY_LEFT:
                    ui_focus = ui_focus <= 0 ? NBTN - 1 : ui_focus - 1;
                    break;
                case KEY_RIGHT:
                    ui_focus = (ui_focus + 1) % NBTN;
                    break;
                case KEY_ENTER:
                    if (ui_focus >= 0)
                        action(ui_focus);
                    break;
                case KEY_ESC:
                    if (music_on || music_running())
                        action_music();
                    break;
                default:
                    break;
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

/* Debug hook for remote testing: echo music|video|terminal|stop > /tmp/mp13-ui.cmd */
static void control_poll(void) {
    FILE *f = fopen("/tmp/mp13-ui.cmd", "r");
    if (!f)
        return;
    char cmd[32] = {0};
    (void)!fgets(cmd, sizeof(cmd), f);
    fclose(f);
    unlink("/tmp/mp13-ui.cmd");
    if (strstr(cmd, "music"))
        action_music();
    else if (strstr(cmd, "terminal"))
        action(1);
    else if (strstr(cmd, "video"))
        action(2);
    else if (strstr(cmd, "scope"))
        action(3);
    else if (strstr(cmd, "autoset"))
        scope_autoset();
    else if (strstr(cmd, "vdiv"))
        action(2);
    else if (strstr(cmd, "run")) {
        scope_run = !scope_run;
        if (scope_run) scope_freeze = 0;
    }
    else if (strstr(cmd, "h+")) {
        scope_trig_pos += 5;
        if (scope_trig_pos > 95) scope_trig_pos = 95;
    }
    else if (strstr(cmd, "h-")) {
        scope_trig_pos -= 5;
        if (scope_trig_pos < 5) scope_trig_pos = 5;
    }
    else if (strstr(cmd, "interp"))
        scope_interp ^= 1;
    else if (strstr(cmd, "auto"))
        scope_auto = 1;
    else if (strstr(cmd, "horiz"))
        action(1);
    else if (strstr(cmd, "fft"))
        scope_fft ^= 1;
    else if (strstr(cmd, "cur"))
        scope_cur_on ^= 1;
    else if (strstr(cmd, "ac"))
        scope_ac ^= 1;
    else if (strstr(cmd, "inv"))
        scope_inv ^= 1;
    else if (strstr(cmd, "edge"))
        scope_edge ^= 1;
    else if (strstr(cmd, "lvl+"))
        scope_level = (scope_level < 0 ? 2048 : scope_level) + 100;
    else if (strstr(cmd, "lvl-"))
        scope_level = (scope_level < 0 ? 2048 : scope_level) - 100;
    else if (strstr(cmd, "lvl0"))
        scope_level = -1;
    else if (strstr(cmd, "stop") && (music_on || music_running()))
        action_music();
}

/* ---------- data ---------- */
typedef struct {
    time_t now;
    struct tm tm;
    char time_str[32], date_str[48], tz_str[16], weekday[16];

    double temp_c;
    double load1;
    long cpu_mhz;
    unsigned long long uptime_s;

    unsigned long mem_total_kb, mem_avail_kb;
    unsigned long long disk_total_kb, disk_free_kb;

    char ip[32], mac[32], link_speed[32], operstate[32];
    int carrier;
    unsigned long long rx_bytes, tx_bytes;
    double rx_mbps, tx_mbps;
    int arp_count;

    int brightness, brightness_max;
    char drm_status[32];

    char model[160];
    char kernel[64];
    char host[64];

    int phy_ok;
    int time_sync;
} sysdata;

static int read_str(const char *path, char *buf, int n) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    int r = (int)read(fd, buf, n - 1);
    close(fd);
    if (r <= 0) return -1;
    buf[r] = 0;
    while (r > 0 && (buf[r - 1] == '\n' || buf[r - 1] == '\r' || buf[r - 1] == 0))
        buf[--r] = 0;
    return 0;
}

static long long read_ll(const char *path, long long def) {
    char b[64];
    if (read_str(path, b, sizeof(b)) < 0) return def;
    return atoll(b);
}

static void collect(sysdata *d) {
    memset(d, 0, sizeof(*d));
    d->now = time(NULL);
    localtime_r(&d->now, &d->tm);
    strftime(d->time_str, sizeof(d->time_str), "%H:%M:%S", &d->tm);
    strftime(d->date_str, sizeof(d->date_str), "%Y-%m-%d", &d->tm);
    strftime(d->tz_str, sizeof(d->tz_str), "%Z", &d->tm);
    strftime(d->weekday, sizeof(d->weekday), "%a", &d->tm);
    for (char *p = d->weekday; *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32;

    long long t = read_ll("/sys/class/thermal/thermal_zone0/temp", -1);
    d->temp_c = t >= 0 ? t / 1000.0 : 48.2;

    char b[256];
    if (read_str("/proc/loadavg", b, sizeof(b)) == 0)
        d->load1 = atof(b);
    else d->load1 = 0.42;

    long long f = read_ll("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", -1);
    d->cpu_mhz = f > 0 ? (long)(f / 1000) : 900;

    if (read_str("/proc/uptime", b, sizeof(b)) == 0)
        d->uptime_s = (unsigned long long)atof(b);
    else d->uptime_s = 8133;

    d->mem_total_kb = 190000;
    d->mem_avail_kb = 137000;
    FILE *fp = fopen("/proc/meminfo", "r");
    if (fp) {
        char line[256];
        while (fgets(line, sizeof(line), fp)) {
            unsigned long v;
            if (sscanf(line, "MemTotal: %lu kB", &v) == 1) d->mem_total_kb = v;
            else if (sscanf(line, "MemAvailable: %lu kB", &v) == 1) d->mem_avail_kb = v;
        }
        fclose(fp);
    }

    struct statvfs sv;
    if (statvfs("/", &sv) == 0) {
        d->disk_total_kb = (unsigned long long)sv.f_blocks * sv.f_frsize / 1024;
        d->disk_free_kb = (unsigned long long)sv.f_bavail * sv.f_frsize / 1024;
    } else {
        d->disk_total_kb = 12ULL * 1024 * 1024;
        d->disk_free_kb = 8ULL * 1024 * 1024;
    }

    d->rx_bytes = (unsigned long long)read_ll("/sys/class/net/end0/statistics/rx_bytes", 0);
    d->tx_bytes = (unsigned long long)read_ll("/sys/class/net/end0/statistics/tx_bytes", 0);
    read_str("/sys/class/net/end0/address", d->mac, sizeof(d->mac));
    read_str("/sys/class/net/end0/operstate", d->operstate, sizeof(d->operstate));
    long long sp = read_ll("/sys/class/net/end0/speed", -1);
    if (sp > 0) snprintf(d->link_speed, sizeof(d->link_speed), "%lld", sp);
    else snprintf(d->link_speed, sizeof(d->link_speed), "?");
    d->carrier = (int)read_ll("/sys/class/net/end0/carrier", 0);

    /* IP via getifaddrs */
    strcpy(d->ip, "10.0.0.101");
    struct ifaddrs *ifa = NULL;
    if (getifaddrs(&ifa) == 0) {
        for (struct ifaddrs *p = ifa; p; p = p->ifa_next) {
            if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
            if (strcmp(p->ifa_name, "end0") == 0) {
                struct sockaddr_in *sin = (struct sockaddr_in *)p->ifa_addr;
                inet_ntop(AF_INET, &sin->sin_addr, d->ip, sizeof(d->ip));
                break;
            }
        }
        freeifaddrs(ifa);
    }

    d->arp_count = 0;
    fp = fopen("/proc/net/arp", "r");
    if (fp) {
        char line[256];
        int first = 1;
        while (fgets(line, sizeof(line), fp)) {
            if (first) { first = 0; continue; }
            if (strstr(line, "end0")) d->arp_count++;
        }
        fclose(fp);
    }

    d->brightness = (int)read_ll("/sys/class/backlight/panel-backlight/brightness", 3);
    d->brightness_max = (int)read_ll("/sys/class/backlight/panel-backlight/max_brightness", 10);
    if (read_str("/sys/class/drm/card0-DPI-1/status", d->drm_status, sizeof(d->drm_status)) < 0)
        strcpy(d->drm_status, "connected");

    if (read_str("/sys/firmware/devicetree/base/model", d->model, sizeof(d->model)) < 0)
        strcpy(d->model, "MP13xSIP V10 (STM32MP135F, 256MB eMMC, dual YT8531C)");

    struct utsname un;
    if (uname(&un) == 0) snprintf(d->kernel, sizeof(d->kernel), "%s", un.release);
    else snprintf(d->kernel, sizeof(d->kernel), "6.6.129");
    gethostname(d->host, sizeof(d->host));

    d->phy_ok = (access("/usr/bin/phy-tune.sh", F_OK) == 0);
    d->time_sync = (access("/run/time-sync.ok", F_OK) == 0);

#ifdef HOST_PREVIEW
    strcpy(d->ip, "10.0.0.101");
    strcpy(d->mac, "00:11:22:33:44:55");
    strcpy(d->link_speed, "1000");
    strcpy(d->operstate, "up");
    d->carrier = 1;
    d->rx_mbps = 12.34;
    d->tx_mbps = 0.82;
    d->arp_count = 1;
    d->brightness = 3;
    d->brightness_max = 10;
    d->phy_ok = 1;
    d->time_sync = 1;
    d->temp_c = 48.2;
    d->load1 = 0.42;
    d->cpu_mhz = 900;
    d->uptime_s = 8133;
    d->mem_total_kb = 190000;
    d->mem_avail_kb = 137000;
    d->disk_total_kb = 12ULL * 1024 * 1024;
    d->disk_free_kb = 8ULL * 1024 * 1024;
    strcpy(d->model, "MP13xSIP V10 (STM32MP135F, 256MB eMMC, dual YT8531C)");
    strcpy(d->kernel, "6.6.129");
    strcpy(d->drm_status, "connected");
#endif
}

/* rate calculation */
static void update_rates(sysdata *d) {
    static unsigned long long prx = 0, ptx = 0;
    static struct timespec pt = {0, 0};
    struct timespec nt;
    clock_gettime(CLOCK_MONOTONIC, &nt);
    if (pt.tv_sec) {
        double dt = (nt.tv_sec - pt.tv_sec) + (nt.tv_nsec - pt.tv_nsec) / 1e9;
        if (dt > 0.05 && d->rx_bytes >= prx && d->tx_bytes >= ptx) {
            d->rx_mbps = (d->rx_bytes - prx) * 8.0 / dt / 1e6;
            d->tx_mbps = (d->tx_bytes - ptx) * 8.0 / dt / 1e6;
        }
    }
    prx = d->rx_bytes;
    ptx = d->tx_bytes;
    pt = nt;
}

/* ---------- panels ---------- */
enum { CUT_NONE = 0, CUT_TR, CUT_BL, CUT_TL, CUT_BR, CUT_BOTH };

static void panel(int x, int y, int w, int h, uint16_t accent, int cut) {
    fill_rect(x, y, w, h, PANEL);
    /* fragmented border: draw all, then erase a few segments */
    rect(x, y, w, h, accent, 2);
    if (cut == CUT_TR || cut == CUT_BOTH) {
        fill_tri(x + w - 34, y, x + w, y, x + w, y + 34, BG);
        line(x + w - 34, y, x + w, y + 34, accent, 2);
    }
    if (cut == CUT_BL || cut == CUT_BOTH) {
        fill_tri(x, y + h - 34, x, y + h, x + 34, y + h, BG);
        line(x, y + h - 34, x + 34, y + h, accent, 2);
    }
    if (cut == CUT_TL) {
        fill_tri(x, y, x + 34, y, x, y + 34, BG);
        line(x + 34, y, x, y + 34, accent, 2);
    }
    if (cut == CUT_BR) {
        fill_tri(x + w, y + h - 34, x + w, y + h, x + w - 34, y + h, BG);
        line(x + w, y + h - 34, x + w - 34, y + h, accent, 2);
    }
    /* erase a small segment of the top border for a deconstructed look */
    fill_rect(x + w / 2, y, 26, 2, PANEL);
    fill_rect(x + w / 2 + 34, y, 12, 2, PANEL);
}

static void label(int x, int y, const char *s, uint16_t c) {
    text(x, y, s, c, 1, 0);
}

static void draw_logo(int x, int y) {
    int stride = (LOGO_W + 7) / 8;
    for (int yy = 0; yy < LOGO_H; yy++) {
        for (int xx = 0; xx < LOGO_W; xx++) {
            if (logo_bits[yy * stride + (xx >> 3)] & (0x80 >> (xx & 7)))
                putpx(x + xx, y + yy, PAPER);
        }
    }
}

static void fb_blit(void);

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

/* Full-screen boot mark: no clock, no progress bar, no looping breathing.
   The wordmark is split into four horizontal shards that settle into place,
   then the whole frame fades out to the dashboard. */
static void boot_screen(void) {
    const int scale = 2;
    const int lx = (W - LOGO_W * scale) / 2;
    const int ly = (H - LOGO_H * scale) / 2 - 12;
    const int bands = 4;

    for (int f = 0; f < 12; f++) {
        float p = f / 11.0f;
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
        usleep(32000);
    }

    usleep(160000);

    for (int s = 0; s < 8; s++) {
        float k = (7 - s) / 7.0f;
        for (int i = 0; i < W * H; i++) {
            uint16_t c = fb[i];
            int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
            r = (int)(r * k); g = (int)(g * k); b = (int)(b * k);
            fb[i] = (uint16_t)((r << 11) | (g << 5) | b);
        }
        fb_blit();
        usleep(22000);
    }
    fill_rect(0, 0, W, H, BLACK);
    fb_blit();
}

static void bar(int x, int y, int w, int h, double frac, uint16_t fill, uint16_t border) {
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    rect(x, y, w, h, border, 1);
    fill_rect(x + 1, y + 1, (int)((w - 2) * frac), h - 2, fill);
}


/* ---------- scope ---------- */
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define FFT_N 4096
static uint16_t scope_buf[20000];
static int scope_n = 0, scope_ok = 0;
static double scope_last = -10.0;
static float fft_re[FFT_N], fft_im[FFT_N], fft_mag[FFT_N/2];
static float fft_peak_hz = 0, fft_peak_mag = 0;

static void fft_calc(int start, int n) {
    if (n > FFT_N) n = FFT_N;
    double mean = 0;
    for (int i = 0; i < n; i++) mean += scope_buf[start+i];
    if (n) mean /= n;
    for (int i = 0; i < FFT_N; i++) {
        double v = (i < n) ? scope_buf[start+i] - mean : 0;
        double w = 0.5 - 0.5 * cos(2.0 * M_PI * i / (n > 1 ? n - 1 : 1));
        fft_re[i] = (float)(v * w);
        fft_im[i] = 0;
    }
    for (int i = 1, j = 0; i < FFT_N; i++) {
        int bit = FFT_N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = fft_re[i]; fft_re[i] = fft_re[j]; fft_re[j] = tr;
            tr = fft_im[i]; fft_im[i] = fft_im[j]; fft_im[j] = tr;
        }
    }
    for (int len = 2; len <= FFT_N; len <<= 1) {
        double ang = -2.0 * M_PI / len;
        double wr = cos(ang), wi = sin(ang);
        for (int i = 0; i < FFT_N; i += len) {
            double cr = 1.0, ci = 0.0;
            for (int j = 0; j < len / 2; j++) {
                int a = i + j, b = a + len / 2;
                double tr = cr * fft_re[b] - ci * fft_im[b];
                double ti = cr * fft_im[b] + ci * fft_re[b];
                fft_re[b] = (float)(fft_re[a] - tr);
                fft_im[b] = (float)(fft_im[a] - ti);
                fft_re[a] = (float)(fft_re[a] + tr);
                fft_im[a] = (float)(fft_im[a] + ti);
                double ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
    for (int i = 0; i < FFT_N / 2; i++)
        fft_mag[i] = (float)(4.0 * sqrt(fft_re[i]*fft_re[i] + fft_im[i]*fft_im[i]) / FFT_N);
    int pk = 1;
    for (int i = 2; i < FFT_N / 2; i++)
        if (fft_mag[i] > fft_mag[pk]) pk = i;
    fft_peak_hz = (float)(pk * scope_fs / FFT_N);
    fft_peak_mag = fft_mag[pk];
}

static void scope_update(double tsec) {
    if (!scope_run || scope_freeze) return;
    if (tsec - scope_last < 0.05) return;
    scope_last = tsec;
    FILE *f = fopen("/sys/bus/platform/devices/48003000.adc-stream/capture", "r");
    if (!f) { scope_ok = 0; return; }
    unsigned n=0, cyc=0, ovr=0; unsigned long clk=0; unsigned long long dur=0;
    int ok = (fscanf(f, "%u %lu %u %llu %u", &n, &clk, &cyc, &dur, &ovr) == 5);
    fclose(f);
    if (!ok || n < 100 || n > 20000 || cyc == 0 || clk == 0) { scope_ok = 0; return; }
    scope_fs = (double)clk / (double)cyc;
    f = fopen("/sys/bus/platform/devices/48003000.adc-stream/wave_data", "rb");
    if (!f) { scope_ok = 0; return; }
    size_t got = fread(scope_buf, 2, n, f);
    fclose(f);
    if (got != n) { scope_ok = 0; return; }
    scope_n = (int)n; scope_ok = 1;
    fft_calc(0, scope_n < FFT_N ? scope_n : FFT_N);
}

static int scope_val(int i, int start, double mean, int ac, int inv) {
    double v = scope_buf[start+i];
    if (ac) v -= mean;
    if (inv) v = -v;
    return (int)(v + (v >= 0 ? 0.5 : -0.5));
}

static double scope_freq_est(void) {
    if (scope_n < 100) return 0;
    int mn = 4095, mx = 0;
    for (int i = 0; i < scope_n; i++) {
        int v = scope_buf[i];
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }
    int amp = mx - mn;
    if (amp < 20) return 0;
    int mid = (mn + mx) / 2;
    int hyst = amp / 8;
    if (hyst < 2) hyst = 2;
    int state = 0, cross = 0;
    for (int i = 0; i < scope_n; i++) {
        int v = scope_buf[i];
        if (v > mid + hyst) {
            if (state < 0) cross++;
            state = 1;
        } else if (v < mid - hyst) {
            if (state > 0) cross++;
            state = -1;
        }
    }
    double f = cross / (2.0 * scope_n / scope_fs);
    if (f < 10.0 || f > scope_fs * 0.5) return 0;
    return f;
}

static int scope_auto_tdiv_idx(double f) {
    /* AUTO stays in the high-speed range.  The three slow ranges are
       explicit manual selections (800/1600/3200 us/div). */
    if (f < 10.0) return 9;
    double want_window = 4.0 / f;
    for (int i = 0; i < 10; i++)
        if (scope_tdivs[i] * 10.0 >= want_window) return i;
    return 9;
}

static double scope_interp_raw(int start, int view, double u) {
    int i = (int)u;
    if (i < 0) i = 0;
    if (i >= view) i = view - 1;
    double t = u - i;
    int i0 = i - 1; if (i0 < 0) i0 = 0;
    int i1 = i;
    int i2 = i + 1; if (i2 >= view) i2 = view - 1;
    int i3 = i + 2; if (i3 >= view) i3 = view - 1;
    double p0 = scope_buf[start + i0];
    double p1 = scope_buf[start + i1];
    double p2 = scope_buf[start + i2];
    double p3 = scope_buf[start + i3];
    double v = 0.5 * ((2.0 * p1) + (-p0 + p2) * t +
                      (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t * t +
                      (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * t * t * t);
    if (v < 0) v = 0;
    if (v > 4095) v = 4095;
    return v;
}

static void scope_fmt_time(char *out, size_t n, double s) {
    if (s < 1e-6) snprintf(out, n, "%.0fns", s * 1e9);
    else if (s < 1e-3) {
        if (s * 1e6 < 10.0) snprintf(out, n, "%.2fus", s * 1e6);
        else snprintf(out, n, "%.0fus", s * 1e6);
    } else {
        if (s * 1e3 < 10.0) snprintf(out, n, "%.2fms", s * 1e3);
        else snprintf(out, n, "%.0fms", s * 1e3);
    }
}

static void scope_fmt_vdiv(char *out, size_t n, double v) {
    if (v < 1.0) snprintf(out, n, "%.0fmV", v * 1000.0);
    else snprintf(out, n, "%.1fV", v);
}

static int scope_y(int v, int center, double cpd, int y0, int y1) {
    int ymid = (y0 + y1) / 2;
    double dy = (v - center) * (double)(y0 - y1) / (cpd * 8.0);
    int y = ymid - (int)lround(dy);
    if (y < -2000) y = -2000;
    if (y > 2000) y = 2000;
    return y;
}

static int scope_y_plot(int v, int center, double cpd, int y0, int y1) {
    int y = scope_y(v, center, cpd, y0, y1);
    if (y < y1) y = y1;
    if (y > y0) y = y0;
    return y;
}

static void draw_small_buttons(void) {
    static const char *nm[12] = {
        "FFT", "CUR", "AC/DC", "INV", "EDGE",
        "LVL-", "LVL+", "LVLA", "H-", "H+", "INTERP", "MUSIC"
    };
    for (int i = 0; i < 12; i++) {
        int x = 70 + i * 60, y = 402, w = 56, h = 18;
        int act = (i == 0 && scope_fft) || (i == 1 && scope_cur_on) ||
                  (i == 2 && scope_ac) || (i == 3 && scope_inv) ||
                  (i == 4 && scope_edge) || (i == 7 && scope_level < 0) ||
                  (i == 10 && scope_interp) || (i == 11 && music_on);
        const char *lab = nm[i];
        if (i == 11 && music_on) lab = "STOP";
        fill_rect(x, y, w, h, act ? RED : PANEL);
        fill_rect(x, y, w, 1, act ? PAPER : DIM);
        fill_rect(x, y + h - 1, w, 1, act ? PAPER : DIM);
        label(x + 3, y + 5, lab, act ? BLACK : PAPER);
    }
}

static void scope_set_smp(int smp) {
    if (smp == scope_smp) return;
    char cmd[256];
    system("rmmod mp135_pf12_wave 2>/dev/null");
    snprintf(cmd, sizeof(cmd),
             "insmod /root/mp135_pf12_wave_smp.ko samples=20000 smp=%d 2>/dev/null",
             smp);
    system(cmd);
    system("echo mp135_pf12_wave > /sys/bus/platform/devices/48003000.adc-stream/driver_override 2>/dev/null");
    system("echo 48003000.adc-stream > /sys/bus/platform/drivers/mp135_pf12_wave/bind 2>/dev/null");
    for (int i = 0; i < 20; i++) {
        if (access("/sys/bus/platform/devices/48003000.adc-stream/capture", F_OK) == 0)
            break;
        usleep(50000);
    }
    scope_smp = smp;
    scope_last = -10.0;
}

static void scope_apply_timebase(void) {
    if (scope_tdiv_idx < 0) scope_tdiv_idx = 0;
    if (scope_tdiv_idx > 12) scope_tdiv_idx = 12;
    scope_set_smp(scope_tsmp[scope_tdiv_idx]);
    double fs = scope_fs > 1000.0 ? scope_fs : 5000000.0;
    long v = lround(scope_tdivs[scope_tdiv_idx] * 10.0 * fs);
    if (v < 25) v = 25;
    if (v > 20000) v = 20000;
    scope_view = (int)v;
}

static void scope_autoset(void) {
    scope_gain = 0;
    scope_auto = 1;
    scope_tdiv_idx = 9;
    scope_auto_last = -10.0;
    scope_level = -1;
    scope_trig_pos = 25;
    scope_freeze = 0;
    scope_run = 1;
    scope_fft = 0;
    scope_set_smp(0);
    scope_last = -10.0;
}

static int scope_header_hit(int x, int y) {
    if (y < 2 || y >= 28) return -1;
    if (x >= 650 && x < 708) return 0;   /* RUN / STOP */
    if (x >= 714 && x < 790) return 1;   /* AUTO SET */
    return -1;
}

static void scope_header_action(int id) {
    if (id == 0) {
        scope_run = !scope_run;
        if (scope_run) {
            scope_freeze = 0;
            scope_last = -10.0;
        }
    } else {
        scope_autoset();
    }
}

static void draw_scope(double tsec) {
    if (scope_smp < 0)
        scope_apply_timebase();
    if (scope_auto && scope_run) {
        int idx = scope_auto_tdiv_idx(scope_freq_est());
        if (idx != scope_tdiv_idx && tsec - scope_auto_last > 0.4) {
            scope_tdiv_idx = idx;
            scope_auto_last = tsec;
            scope_apply_timebase();
        }
    }
    scope_update(tsec);
    fill_rect(58, 0, W - 58, 424, BLACK);
    char title[80];
    snprintf(title, sizeof(title), "SCOPE / PF12 / ADC1_INP6 / %.2f MS/s", scope_fs / 1e6);
    label(70, 8, title, CYAN);

    /* RUN/STOP and AUTO SET */
    fill_rect(650, 4, 58, 22, scope_run ? PANEL : RED);
    rect(650, 4, 58, 22, scope_run ? DIM : PAPER, 1);
    label(660, 10, scope_run ? "RUN" : "STOP", scope_run ? PAPER : BLACK);
    fill_rect(714, 4, 76, 22, PANEL);
    rect(714, 4, 76, 22, DIM, 1);
    label(720, 10, "AUTOSET", PAPER);

    if (!scope_ok) {
        label(70, 40, "NO ADC: load mp135_pf12_wave.ko and bind", RED);
        return;
    }

    {
        long v = lround(scope_tdivs[scope_tdiv_idx] * 10.0 * scope_fs);
        if (v < 25) v = 25;
        if (v > 20000) v = 20000;
        scope_view = (int)v;
    }
    int view = scope_view;
    if (view > scope_n - 2) view = scope_n - 2;
    if (view < 2) { label(70, 40, "NO DATA", RED); return; }

    int gmn = 4095, gmx = 0;
    for (int i = 0; i < scope_n; i++) {
        int v = scope_buf[i];
        if (v < gmn) gmn = v;
        if (v > gmx) gmx = v;
    }
    int lvl = scope_level < 0 ? (gmn + gmx) / 2 : scope_level;
    if (lvl < 0) lvl = 0;
    if (lvl > 4095) lvl = 4095;

    int pre = view * scope_trig_pos / 100;
    if (pre < 1) pre = 1;
    if (pre > view - 2) pre = view - 2;
    int post = view - pre;
    int start = scope_start;
    int found = 0;
    int hyst = (gmx - gmn) / 10;
    if (hyst < 8) hyst = 8;
    int edge_eff = scope_edge ^ scope_inv;
    if (1) { /* AUTO also tries to lock; it free-runs only if no edge is found. */
        int armed = 0;
        int search_to = scope_n - post;
        for (int i = pre; i < search_to; i++) {
            if (edge_eff == 0) {
                if (scope_buf[i] < lvl - hyst) armed = 1;
                if (armed && scope_buf[i] >= lvl) {
                    start = i - pre;
                    found = 1;
                    break;
                }
            } else {
                if (scope_buf[i] > lvl + hyst) armed = 1;
                if (armed && scope_buf[i] <= lvl) {
                    start = i - pre;
                    found = 1;
                    break;
                }
            }
        }
    }
    if (found) {
        scope_start = start;
        if (scope_trig_mode == 2) {
            scope_freeze = 1;
            scope_run = 0;
        }
    } else if (scope_trig_mode == 1) {
        if (scope_start < 0 || scope_start + view > scope_n)
            start = (scope_n - view) / 2;
        else
            start = scope_start;
    } else {
        start = (scope_n - view) / 2;
        scope_start = start;
    }
    if (start < 0) start = 0;
    if (start + view > scope_n) start = scope_n - view;

    if (scope_trig_mode == 1 && !found)
        label(600, 24, "WAIT", YELLOW);
    else if (scope_trig_mode == 2 && !found)
        label(600, 24, "ARM", YELLOW);
    else if (scope_trig_mode == 0 && !found)
        label(600, 24, "FREE", GRAY);

    double mean = 0;
    for (int i = 0; i < view; i++) mean += scope_buf[start+i];
    mean /= view;

    int mn = 1 << 30, mx = -(1 << 30);
    for (int i = 0; i < view; i++) {
        int v = scope_val(i, start, mean, scope_ac, scope_inv);
        if (v < mn) mn = v;
        if (v > mx) mx = v;
    }

    int vidx;
    int center_eff;
    if (scope_gain == 0) {
        double span_v = (mx - mn) * 3.3 / 4096.0;
        vidx = 0;
        while (vidx < 7 && 8.0 * scope_vdivs[vidx] < span_v * 1.15)
            vidx++;
        if (vidx > 6) vidx = 6;
        center_eff = (mn + mx) / 2;
        if (!scope_ac && !scope_inv)
            scope_center = center_eff;
    } else {
        vidx = scope_gain - 1;
        if (vidx < 0) vidx = 0;
        if (vidx > 6) vidx = 6;
        center_eff = scope_center;
        if (scope_ac) center_eff = 0;
        if (scope_inv) center_eff = -center_eff;
    }
    double vdiv = scope_vdivs[vidx];
    double cpd = vdiv * 4096.0 / 3.3;

    char ts[16], vs[16], scale[192];
    scope_fmt_time(ts, sizeof(ts), (double)view / scope_fs / 10.0);
    scope_fmt_vdiv(vs, sizeof(vs), vdiv);
    snprintf(scale, sizeof(scale), "%s/div  %s/div  C=%.2fV  H=%d%%  L=%.2fV",
             ts, vs, center_eff * 3.3 / 4096.0, scope_trig_pos,
             lvl * 3.3 / 4096.0);
    label(70, 24, scale, GRAY);

    int y0 = 350, y1 = 44;
    for (int x = 70; x <= W - 10; x += 72)
        fill_rect(x, 44, 1, 306, DIM);
    for (int k = 0; k <= 8; k++) {
        int y = 44 + k * 306 / 8;
        fill_rect(70, y, W - 80, 1, DIM);
    }

    int zy = scope_y(0, center_eff, cpd, y0, y1);
    if (zy >= y1 && zy <= y0) {
        for (int x = 70; x < W - 10; x += 8)
            fill_rect(x, zy, 4, 1, DIM);
    }

    if (!scope_fft) {
        int tl = lvl;
        if (scope_ac) tl -= (int)mean;
        if (scope_inv) tl = -tl;
        int ty = scope_y(tl, center_eff, cpd, y0, y1);
        if (ty >= y1 && ty <= y0) {
            for (int x = 70; x < W - 10; x += 8)
                fill_rect(x, ty, 4, 1, RED);
            label(72, ty - 10, "T", RED);
        }

        int tx = 70 + pre * (W - 80) / (view - 1);
        for (int y = 44; y < 350; y += 8)
            fill_rect(tx, y, 1, 4, YELLOW);

        if (view > 1300) {
            int prev_mid = -1;
            for (int x = 0; x < W - 80; x++) {
                int a = start + x * view / (W - 80);
                int b = start + (x + 1) * view / (W - 80);
                if (b <= a) b = a + 1;
                int vmin = 1 << 30, vmax = -(1 << 30);
                for (int i = a; i < b && i < start + view; i++) {
                    int v = scope_val(i, start, mean, scope_ac, scope_inv);
                    if (v < vmin) vmin = v;
                    if (v > vmax) vmax = v;
                }
                int yt = scope_y_plot(vmax, center_eff, cpd, y0, y1);
                int yb = scope_y_plot(vmin, center_eff, cpd, y0, y1);
                int span = vmax - vmin;
                /* A normal sine has a small min/max span per pixel.  When
                   the span is huge (noise or an aliased high-frequency
                   signal), drawing the raw envelope produces full-height
                   bars.  Keep the informative center trajectory instead. */
                if (span <= (int)(cpd * 1.2))
                    line(70 + x, yt, 70 + x, yb, CYAN, 1);
                int mid = (yt + yb) / 2;
                if (prev_mid >= 0)
                    line(69 + x, prev_mid, 70 + x, mid, CYAN, 1);
                prev_mid = mid;
            }
        } else if (scope_interp) {
            int oldx = 70;
            double raw = scope_interp_raw(start, view, 0.0);
            double v = raw;
            if (scope_ac) v -= mean;
            if (scope_inv) v = -v;
            int oldy = scope_y_plot((int)lround(v), center_eff, cpd, y0, y1);
            for (int x = 1; x < W - 80; x++) {
                double u = (double)x * (view - 1) / (W - 81);
                raw = scope_interp_raw(start, view, u);
                v = raw;
                if (scope_ac) v -= mean;
                if (scope_inv) v = -v;
                int y = scope_y_plot((int)lround(v), center_eff, cpd, y0, y1);
                line(oldx, oldy, 70 + x, y, CYAN, 1);
                oldx = 70 + x;
                oldy = y;
            }
        } else {
            int oldx = 70;
            int oldy = scope_y_plot(scope_val(0, start, mean, scope_ac, scope_inv),
                                    center_eff, cpd, y0, y1);
            for (int i = 1; i < view; i++) {
                int x = 70 + i * (W - 80) / (view - 1);
                int v = scope_val(i, start, mean, scope_ac, scope_inv);
                int y = scope_y_plot(v, center_eff, cpd, y0, y1);
                line(oldx, oldy, x, y, CYAN, 1);
                oldx = x;
                oldy = y;
            }
        }

        if (scope_cur_on) {
            int c1 = scope_c1, c2 = scope_c2;
            if (c1 >= view) c1 = view - 1;
            if (c2 >= view) c2 = view - 1;
            int x1 = 70 + c1 * (W - 80) / (view - 1);
            int x2 = 70 + c2 * (W - 80) / (view - 1);
            for (int y = 44; y < 350; y += 6) {
                fill_rect(x1, y, 1, 3, PAPER);
                fill_rect(x2, y, 1, 3, RED);
            }
            int v1 = scope_val(c1, start, mean, scope_ac, scope_inv);
            int v2 = scope_val(c2, start, mean, scope_ac, scope_inv);
            char cb[128];
            snprintf(cb, sizeof(cb), "C1=%d  C2=%d  dt=%.2fus  dV=%.2fV",
                     c1, c2, (c2 - c1) * 1e6 / scope_fs, (v2 - v1) * 3.3 / 4096.0);
            label(70, 356, cb, PAPER);
        }
    } else {
        int pk = 1;
        for (int i = 2; i < FFT_N / 2; i++)
            if (fft_mag[i] > fft_mag[pk]) pk = i;
        int prev_y = 350;
        for (int x = 0; x < W - 80; x++) {
            int bin = x * (FFT_N / 2 - 1) / (W - 81);
            float m = fft_mag[bin];
            float db = 20.0f * log10f((m + 1e-12f) / 2048.0f);
            if (db < -100) db = -100;
            int y = 350 - (int)((db + 100) * 306 / 100);
            if (y < 44) y = 44;
            if (x) line(69 + x, prev_y, 70 + x, y, CYAN, 1);
            prev_y = y;
        }
        double nyq = scope_fs / 2.0;
        for (int k = 0; k <= 5; k++) {
            int x = 70 + k * (W - 80) / 5;
            if (k == 5) x -= 8;
            char lb[16];
            double f = nyq * k / 5.0;
            if (f >= 1e6) snprintf(lb, sizeof(lb), "%.1fM", f / 1e6);
            else if (f >= 1e3) snprintf(lb, sizeof(lb), "%.0fk", f / 1e3);
            else snprintf(lb, sizeof(lb), "%.0f", f);
            label(x, 356, lb, GRAY);
        }
        int px = 70 + pk * (W - 81) / (FFT_N / 2 - 1);
        for (int y = 44; y < 350; y += 6)
            fill_rect(px, y, 1, 3, RED);
        char pb[64];
        snprintf(pb, sizeof(pb), "PK %.1fkHz  %.1fdB",
                 fft_peak_hz / 1000.0,
                 20.0 * log10(fft_peak_mag / 2048.0 + 1e-12));
        label(70, 340, pb, CYAN);
    }

    double sum = 0, sumsq = 0;
    int above = 0, mid = (mn + mx) / 2;
    for (int i = 0; i < view; i++) {
        int v = scope_val(i, start, mean, scope_ac, scope_inv);
        sum += v;
        sumsq += (double)v * v;
        if (v > mid) above++;
    }
    double vmean = sum / view;
    double vrms = sqrt(sumsq / view);
    double freq = scope_freq_est();
    char l1[192], l2[192];
    snprintf(l1, sizeof(l1),
             "Vpp=%.2fV  Vrms=%.2fV  mean=%.2fV  min=%.2fV  max=%.2fV",
             (mx - mn) * 3.3 / 4096.0, vrms * 3.3 / 4096.0,
             vmean * 3.3 / 4096.0, mn * 3.3 / 4096.0,
             mx * 3.3 / 4096.0);
    if (freq >= 1000.0)
        snprintf(l2, sizeof(l2),
                 "f=%.2fkHz  T=%.2fus  duty=%.0f%%  TRIG=%s/%s  L=%.2fV",
                 freq / 1000.0, 1e6 / freq, 100.0 * above / view,
                 scope_trig_mode == 0 ? "AUTO" : scope_trig_mode == 1 ? "NORM" : "SINGLE",
                 scope_edge ? "FALL" : "RISE", lvl * 3.3 / 4096.0);
    else if (freq > 0.0)
        snprintf(l2, sizeof(l2),
                 "f=%.1fHz  T=%.0fus  duty=%.0f%%  TRIG=%s/%s  L=%.2fV",
                 freq, 1e6 / freq, 100.0 * above / view,
                 scope_trig_mode == 0 ? "AUTO" : scope_trig_mode == 1 ? "NORM" : "SINGLE",
                 scope_edge ? "FALL" : "RISE", lvl * 3.3 / 4096.0);
    else
        snprintf(l2, sizeof(l2),
                 "f=--  T=--  duty=%.0f%%  TRIG=%s/%s  L=%.2fV",
                 100.0 * above / view,
                 scope_trig_mode == 0 ? "AUTO" : scope_trig_mode == 1 ? "NORM" : "SINGLE",
                 scope_edge ? "FALL" : "RISE", lvl * 3.3 / 4096.0);
    label(70, 372, l1, PAPER);
    label(70, 388, l2, GRAY);
    draw_small_buttons();
}

/* ---------- render ---------- */
static void render(sysdata *d, double tsec) {
    /* background */
    fill_rect(0, 0, W, H, BG);

    /* loose grid, deliberately irregular */
    for (int x = 70; x < W; x += 74) {
        int off = (x / 74) % 3 == 0 ? 5 : 0;
        fill_rect(x + off, 0, 1, H, DIM2);
    }
    for (int y = 40; y < H; y += 62) {
        int off = (y / 62) % 4 == 0 ? 9 : 0;
        fill_rect(0, y + off, W, 1, DIM2);
    }

    /* diagonal shards behind everything */
    line(-40, -20, 280, 520, PAPER, 44);
    line(-10, 470, 300, -30, RED2, 8);
    line(0, 120, 800, 390, CYAN, 1);
    line(0, 410, 800, 150, GRAY, 1);

    /* left red strip */
    fill_rect(0, 0, 58, H, RED);
    fill_rect(10, 0, 2, H, RED2);
    text_r90(16, 24, "MP13", PAPER, 3, 2);
    text_r90(40, 220, "DECONSTRUCT", BLACK, 1, 0);
    fill_rect(10, 352, 38, 76, PAPER);
    text_r90(20, 360, "SIP", RED, 2, 0);
    fill_rect(10, 300, 22, 22, BLACK);
    fill_rect(14, 304, 14, 14, RED);

    /* header */
    text(78, 18, "STM32MP13", PAPER, 4, 0);
    text(382, 50, "SIP / V10", RED, 2, 0);
    fill_rect(80, 78, 352, 3, RED);
    fill_rect(438, 78, 74, 3, PAPER);
    label(82, 88, "OPENSTLINUX 5.0  /  DECONSTRUCTED INTERFACE", GRAY);
    label(650, 88, "800x480  RGB565", GRAY);

    /* VITALS */
    panel(78, 112, 214, 128, PAPER, CUT_TR);
    label(88, 118, "VITALS / 01", RED);
    char tmp[64];
    snprintf(tmp, sizeof(tmp), "%.1f", d->temp_c);
    text(88, 134, tmp, PAPER, 5, 0);
    int wtemp = twidth(tmp, 5, 0);
    text(88 + wtemp + 4, 134, "C", RED, 2, 0);
    fill_rect(88, 184, 190, 1, DIM);
    snprintf(tmp, sizeof(tmp), "LOAD %.2f", d->load1);
    label(88, 192, tmp, CYAN);
    snprintf(tmp, sizeof(tmp), "%ldMHz", d->cpu_mhz);
    label(176, 192, tmp, GRAY);
    unsigned long long u = d->uptime_s;
    snprintf(tmp, sizeof(tmp), "UP %02llu:%02llu:%02llu",
             u / 3600, (u / 60) % 60, u % 60);
    label(88, 208, tmp, GRAY);
    bar(88, 224, 190, 7, d->load1, RED, DIM);

    /* MEMORY */
    panel(306, 104, 214, 136, CYAN, CUT_BR);
    label(316, 110, "MEMORY / 02", RED);
    unsigned long used_kb = d->mem_total_kb - d->mem_avail_kb;
    snprintf(tmp, sizeof(tmp), "%luM", d->mem_avail_kb / 1024);
    text(316, 126, tmp, PAPER, 4, 0);
    label(316 + twidth(tmp, 4, 0) + 6, 126, "FREE", GRAY);
    snprintf(tmp, sizeof(tmp), "USED %luM / %luM", used_kb / 1024, d->mem_total_kb / 1024);
    label(316, 168, tmp, GRAY);
    bar(316, 184, 190, 9, (double)used_kb / (d->mem_total_kb ? d->mem_total_kb : 1), CYAN, DIM);
    snprintf(tmp, sizeof(tmp), "DISK %lluG FREE", d->disk_free_kb / 1024 / 1024);
    label(316, 202, tmp, PAPER);
    snprintf(tmp, sizeof(tmp), "CACHE %luM", (d->mem_total_kb - d->mem_avail_kb) / 5 / 1024);
    label(316, 216, tmp, GRAY);

    /* NET */
    panel(534, 96, 246, 156, RED, CUT_BR);
    label(544, 102, "NET / END0 / 03", RED);
    snprintf(tmp, sizeof(tmp), "%s", d->link_speed);
    text(544, 116, tmp, CYAN, 5, 0);
    text(544 + twidth(tmp, 5, 0) + 6, 122, "Mb/s", GRAY, 1, 0);
    label(544, 162, d->carrier ? "LINK UP" : "LINK DOWN", d->carrier ? CYAN : RED);
    snprintf(tmp, sizeof(tmp), "IP  %s", d->ip);
    label(544, 178, tmp, PAPER);
    snprintf(tmp, sizeof(tmp), "RX  %.2f Mb/s", d->rx_mbps);
    label(544, 194, tmp, PAPER);
    snprintf(tmp, sizeof(tmp), "TX  %.2f Mb/s", d->tx_mbps);
    label(544, 208, tmp, PAPER);
    snprintf(tmp, sizeof(tmp), "ARP %d   PHY A003=20F8", d->arp_count);
    label(544, 224, tmp, GRAY);
    snprintf(tmp, sizeof(tmp), "MAC %s", d->mac);
    label(544, 238, tmp, DIM);

    /* DISPLAY */
    panel(78, 254, 250, 104, PAPER, CUT_BR);
    label(88, 260, "DISPLAY / 04", RED);
    text(88, 274, "800x480", PAPER, 3, 0);
    label(88, 306, "RGB565  16BPP  DPI-1", CYAN);
    snprintf(tmp, sizeof(tmp), "BRIGHT %d/%d   DRM %s", d->brightness, d->brightness_max, d->drm_status);
    label(88, 322, tmp, GRAY);
    label(88, 338, "HE050NA-01F  33.333MHz", GRAY);

    /* structuralist identity mark (no wall clock) */
    panel(346, 254, 434, 104, CYAN, CUT_TR);
    label(356, 260, "CORE / 05", RED);
    draw_logo(360, 272);
    fill_rect(604, 272, 3, 58, RED);
    line(620, 330, 636, 272, RED, 2);
    label(360, 338, "SHUHE INTELLIGENCE / STRUCTURALIST", GRAY);
    snprintf(tmp, sizeof(tmp), "KERNEL 6.6.129 / MP135F / PHY %s / 1G %s",
             d->phy_ok ? "OK" : "CHK", d->carrier ? "UP" : "DOWN");
    label(360, 350, tmp, CYAN);

    /* fine print + barcode */
    label(80, 372, "DECONSTRUCTIVISM IS NOT A STYLE. IT IS A READING OF STRUCTURE.", GRAY);
    label(80, 386, "MP13xSIP / V10 / 2026 / UNCOMPROMISED", GRAY);
    for (int i = 0; i < 26; i++) {
        int bw = 2 + (i * 7) % 5;
        fill_rect(680 + i * 4, 370, bw, 18, (i % 3) ? PAPER : RED);
    }

    if (scope_on)
        draw_scope(tsec);

    /* command bar */
    fill_rect(0, 424, W, 56, BLACK);
    fill_rect(58, 424, W - 58, 2, RED);
    fill_rect(0, 424, 58, 56, RED2);
    text_r90(16, 430, "MENU", PAPER, 1, 0);

    for (int i = 0; i < NBTN; i++) {
        char sb[32];
        const char *lab = buttons[i].label;
        int active = 0;
        if (scope_on) {
            if (i == 0) { snprintf(sb, sizeof(sb), "01 TRIG %s", scope_trig_mode == 0 ? "AUTO" : scope_trig_mode == 1 ? "NORM" : "SING"); lab = sb; }
            else if (i == 1) {
                if (scope_auto) snprintf(sb, sizeof(sb), "02 T/DIV AUTO");
                else {
                    char tb[16];
                    scope_fmt_time(tb, sizeof(tb), scope_tdivs[scope_tdiv_idx]);
                    snprintf(sb, sizeof(sb), "02 T/DIV %s", tb);
                }
                lab = sb;
            }
            else if (i == 2) {
                if (scope_gain == 0) snprintf(sb, sizeof(sb), "03 V/DIV AUTO");
                else {
                    char vb[16];
                    scope_fmt_vdiv(vb, sizeof(vb), scope_vdivs[scope_gain - 1]);
                    snprintf(sb, sizeof(sb), "03 V/DIV %s", vb);
                }
                lab = sb;
            }
            else { lab = "04  DASH"; active = 1; }
        } else {
            if (i == 0 && music_on) { lab = "01  STOP MUSIC"; active = 1; }
        }
        draw_button(&buttons[i], ui_focus == i, active, lab);
    }

    /* mouse cursor */
    int cx = mouse_x, cy = mouse_y;
    line(cx - 7, cy, cx + 7, cy, CYAN, 1);
    line(cx, cy - 7, cx, cy + 7, CYAN, 1);
    fill_rect(cx - 2, cy - 2, 5, 5, RED);

    /* accent marks */
    int blink = ((int)(tsec * 2) & 1);
    if (blink) {
        fill_rect(766, 18, 14, 14, RED);
        label(742, 30, "REC", RED);
    }
    fill_rect(78, 400, 44, 4, CYAN);
    fill_rect(126, 400, 8, 4, RED);
    fill_rect(138, 400, 22, 4, PAPER);
}

/* ---------- framebuffer ---------- */
static int fbfd = -1, vtfd = -1;
static uint8_t *fbmem = NULL;
static size_t fblen = 0;
static int fbbpp = 16, fbline = W * 2;
static int vsync_supported = 0;

static int fb_open(void) {
    for (int tries = 0; tries < 60; tries++) {
        fbfd = open("/dev/fb0", O_RDWR);
        if (fbfd >= 0) break;
        usleep(500000);
    }
    if (fbfd < 0) { perror("open /dev/fb0"); return -1; }
    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    if (ioctl(fbfd, FBIOGET_VSCREENINFO, &vi) < 0) { perror("FBIOGET_VSCREENINFO"); return -1; }
    if (ioctl(fbfd, FBIOGET_FSCREENINFO, &fi) < 0) { perror("FBIOGET_FSCREENINFO"); return -1; }
    fbbpp = vi.bits_per_pixel;
    fbline = fi.line_length;
    fblen = fi.smem_len;
    fbmem = mmap(NULL, fblen, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
    if (fbmem == MAP_FAILED) { perror("mmap fb"); return -1; }
    fprintf(stderr, "fb: %ux%u %dbpp line=%d\n", vi.xres, vi.yres, fbbpp, fbline);

    vtfd = open("/dev/tty1", O_RDWR);
    if (vtfd >= 0) {
        ioctl(vtfd, KDSETMODE, KD_GRAPHICS);
        (void)!write(vtfd, "\033[?25l", 6);
    }

    /* Stop the framebuffer console from drawing over the dashboard.  The
       serial console (ttySTM0) is unaffected. */
    int cfd = open("/sys/class/vtconsole/vtcon1/bind", O_WRONLY);
    if (cfd >= 0) {
        if (write(cfd, "0", 1) < 0)
            perror("unbind fbcon");
        close(cfd);
    }

    int arg = 0;
    if (ioctl(fbfd, FBIO_WAITFORVSYNC, &arg) == 0) {
        vsync_supported = 1;
        fprintf(stderr, "vsync: yes\n");
    } else {
        fprintf(stderr, "vsync: no (%s)\n", strerror(errno));
    }

    int pfd = open("/proc/sys/kernel/printk", O_WRONLY);
    if (pfd >= 0) { (void)!write(pfd, "1 4 1 7\n", 8); close(pfd); }
    return 0;
}

static void fb_blit(void) {
    if (!fbmem) return;
    if (vsync_supported) {
        int arg = 0;
        ioctl(fbfd, FBIO_WAITFORVSYNC, &arg);
    }
    if (fbbpp == 16) {
        for (int y = 0; y < H; y++) {
            uint16_t *dst = (uint16_t *)(fbmem + (size_t)y * fbline);
            for (int x = 0; x < W; x++) {
#if FLIP_X
                dst[x] = fb[y * W + (W - 1 - x)];
#else
                dst[x] = fb[y * W + x];
#endif
            }
        }
    } else if (fbbpp == 32) {
        uint32_t *dst = (uint32_t *)fbmem;
        int stride = fbline / 4;
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
#if FLIP_X
                uint16_t c = fb[y * W + (W - 1 - x)];
#else
                uint16_t c = fb[y * W + x];
#endif
                int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
                r = (r * 255 + 15) / 31;
                g = (g * 255 + 31) / 63;
                b = (b * 255 + 15) / 31;
                dst[y * stride + x] = (r << 16) | (g << 8) | b;
            }
        }
    }
}

static void fb_close(void) {
    if (vtfd >= 0) {
        ioctl(vtfd, KDSETMODE, KD_TEXT);
        close(vtfd);
        vtfd = -1;
    }
    if (fbmem && fbmem != MAP_FAILED) munmap(fbmem, fblen);
    fbmem = NULL;
    if (fbfd >= 0) close(fbfd);
    fbfd = -1;
}

/* ---------- PPM shot ---------- */
static void write_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint16_t c = fb[y * W + x];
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
    fprintf(stderr, "wrote %s\n", path);
}

/* ---------- signals ---------- */
static void on_sig(int sig) {
    if (sig == SIGUSR1) shot_req = 1;
    else stop_req = 1;
}

int main(int argc, char **argv) {
    const char *shot = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) shot = argv[++i];
    }

    sysdata d;

    if (shot) {
        /* sample data already present; render single frame */
        collect(&d);
        update_rates(&d);
        render(&d, 0.0);
        write_ppm(shot);
        return 0;
    }

    signal(SIGUSR1, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    if (fb_open() < 0) return 1;
    boot_screen();
    collect(&d);
    update_rates(&d);
    input_rescan();
    music_on = music_running();
    snprintf(ui_status, sizeof(ui_status), "READY");

    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    double last_data = -1;
    while (!stop_req) {
        struct timespec nt;
        clock_gettime(CLOCK_MONOTONIC, &nt);
        double tsec = (nt.tv_sec - t0.tv_sec) + (nt.tv_nsec - t0.tv_nsec) / 1e9;

        if (tsec - last_scan >= 2.0) {
            input_rescan();
            last_scan = tsec;
        }
        control_poll();
        input_poll();

        if (tsec - last_data >= 1.0) {
            double old_rx = d.rx_mbps, old_tx = d.tx_mbps;
            collect(&d);
            update_rates(&d);
            if (d.rx_mbps == 0 && d.tx_mbps == 0) { d.rx_mbps = old_rx; d.tx_mbps = old_tx; }
            last_data = tsec;
        }
        render(&d, tsec);
        fb_blit();
        if (shot_req) { shot_req = 0; write_ppm("/tmp/dashboard.ppm"); }
        usleep(50000);
    }
    fb_close();
    return 0;
}
