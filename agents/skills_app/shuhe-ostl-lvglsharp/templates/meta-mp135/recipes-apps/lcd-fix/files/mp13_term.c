// SPDX-License-Identifier: GPL-2.0
/*
 * mp13-term - small mirrored framebuffer terminal for the V10 5" panel.
 *
 * The kernel fbcon cannot be mirrored in software, so this program owns
 * /dev/fb0, runs a shell on a PTY, renders a 100x30 text grid with the 8x8
 * font (doubled vertically to 8x16), and mirrors X in the final blit.
 *
 * Input: USB keyboard (/dev/input/event*), not the kernel console.
 * Exit: type "exit" / Ctrl-D; the service script restarts the dashboard.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "font8x8_basic.h"

#ifndef FLIP_X
#define FLIP_X 1
#endif

#define W 800
#define H 480
#define COLS 100
#define ROWS 30
#define CELL_W 8
#define CELL_H 16

#define C_BLACK 0x0000
#define C_WHITE 0xFFFF
#define C_GREEN 0x07E0
#define C_GRAY  0x8410

static uint16_t canvas[W * H];
static uint8_t screen[ROWS][COLS];
static int cur_r, cur_c;
static volatile sig_atomic_t stop_req;
/* Number of open keyboard event devices; defined with the keyboard code. */
static int kbd_n;

/* ---------------- framebuffer ---------------- */
static int fb_fd = -1, vt_fd = -1;
static uint8_t *fb_mem;
static size_t fb_len;
static int fb_bpp = 16, fb_line = W * 2, fb_xres = W, fb_yres = H;
static int term_dirty = 1;
static int flip_x = FLIP_X, flip_y = 0;

static int fb_open(void)
{
    for (int i = 0; i < 100; i++) {
        fb_fd = open("/dev/fb0", O_RDWR);
        if (fb_fd >= 0)
            break;
        usleep(100000);
    }
    if (fb_fd < 0)
        return -1;

    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &vi) < 0 ||
        ioctl(fb_fd, FBIOGET_FSCREENINFO, &fi) < 0)
        return -1;

    fb_bpp = vi.bits_per_pixel;
    fb_line = fi.line_length;
    fb_xres = vi.xres < W ? vi.xres : W;
    fb_yres = vi.yres < H ? vi.yres : H;
    fb_len = fi.smem_len;
    fb_mem = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
    if (fb_mem == MAP_FAILED)
        return -1;

    vt_fd = open("/dev/tty1", O_RDWR);
    if (vt_fd >= 0) {
        ioctl(vt_fd, KDSETMODE, KD_GRAPHICS);
        (void)!write(vt_fd, "\033[?25l", 6);
    }
    int cfd = open("/sys/class/vtconsole/vtcon1/bind", O_WRONLY);
    if (cfd >= 0) {
        (void)!write(cfd, "0", 1);
        close(cfd);
    }
    return 0;
}

static uint32_t term_lut32[65536];
static int term_lut32_ready;
static int term_map_ready;
static int term_sx[W], term_sy[H];

static void fb_build_maps(void)
{
    if (term_map_ready)
        return;
    for (int y = 0; y < fb_yres; y++) {
        int sy = flip_y ? (fb_yres - 1 - y) : y;
        term_sy[y] = (int)((long)sy * H / fb_yres);
    }
    for (int x = 0; x < fb_xres; x++) {
        int sx = flip_x ? (fb_xres - 1 - x) : x;
        term_sx[x] = (int)((long)sx * W / fb_xres);
    }
    term_map_ready = 1;
}

static void fb_build_lut32(void)
{
    if (term_lut32_ready)
        return;
    for (int c = 0; c < 65536; c++) {
        int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
        r = (r * 255 + 15) / 31;
        g = (g * 255 + 31) / 63;
        b = (b * 255 + 15) / 31;
        term_lut32[c] = (uint32_t)((r << 16) | (g << 8) | b);
    }
    term_lut32_ready = 1;
}

static void fb_blit(void)
{
    if (!fb_mem)
        return;
    fb_build_maps();
    if (fb_bpp == 16) {
        uint16_t *dst = (uint16_t *)fb_mem;
        int stride = fb_line / 2;
        for (int y = 0; y < fb_yres; y++) {
            const uint16_t *src = canvas + (size_t)term_sy[y] * W;
            uint16_t *d = dst + (size_t)y * stride;
            for (int x = 0; x < fb_xres; x++)
                d[x] = src[term_sx[x]];
        }
    } else if (fb_bpp == 32) {
        fb_build_lut32();
        uint32_t *dst = (uint32_t *)fb_mem;
        int stride = fb_line / 4;
        for (int y = 0; y < fb_yres; y++) {
            const uint16_t *src = canvas + (size_t)term_sy[y] * W;
            uint32_t *d = dst + (size_t)y * stride;
            for (int x = 0; x < fb_xres; x++)
                d[x] = term_lut32[src[term_sx[x]]];
        }
    }
}

static void fb_close(void)
{
    if (vt_fd >= 0) {
        ioctl(vt_fd, KDSETMODE, KD_TEXT);
        close(vt_fd);
        vt_fd = -1;
    }
    if (fb_mem && fb_mem != MAP_FAILED)
        munmap(fb_mem, fb_len);
    fb_mem = NULL;
    if (fb_fd >= 0)
        close(fb_fd);
    fb_fd = -1;
}

/* ---------------- drawing ---------------- */
static inline void putpx(int x, int y, uint16_t c)
{
    if (x >= 0 && x < W && y >= 0 && y < H)
        canvas[(size_t)y * W + x] = c;
}

static void fill_rect(int x, int y, int w, int h, uint16_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    if (w <= 0 || h <= 0)
        return;
    uint16_t *p = &canvas[(size_t)y * W + x];
    for (int yy = 0; yy < h; yy++) {
        for (int xx = 0; xx < w; xx++)
            p[xx] = c;
        p += W;
    }
}

static void draw_char(int x, int y, unsigned char ch, uint16_t c)
{
    ch &= 0x7F;
    for (int row = 0; row < 8; row++) {
        unsigned char bits = (unsigned char)font8x8_basic[ch][row];
        for (int col = 0; col < 8; col++) {
            if (bits & (1u << col)) {
                putpx(x + col, y + row * 2, c);
                putpx(x + col, y + row * 2 + 1, c);
            }
        }
    }
}

static void render(void)
{
    fill_rect(0, 0, W, H, C_BLACK);
    for (int r = 0; r < ROWS; r++) {
        for (int c = 0; c < COLS; c++) {
            unsigned char ch = screen[r][c];
            if (ch >= 0x20 && ch < 0x7F)
                draw_char(c * CELL_W, r * CELL_H, ch, C_WHITE);
        }
    }
    /* cursor */
    if ((time(NULL) & 1) == 0)
        fill_rect(cur_c * CELL_W, cur_r * CELL_H, CELL_W, 2, C_GREEN);

    /* Make a missing keyboard obvious instead of a silent dead terminal. */
    if (kbd_n == 0) {
        static const char msg[] = "NO KEYBOARD - plug USB keyboard";
        fill_rect(0, H - CELL_H, W, CELL_H, 0x8000);
        int x = 4;
        for (const char *p = msg; *p; p++, x += CELL_W)
            draw_char(x, H - CELL_H, (unsigned char)*p, C_WHITE);
    }

    fb_blit();
}

/* ---------------- terminal state ---------------- */
static void clear_all(void)
{
    memset(screen, ' ', sizeof(screen));
    cur_r = cur_c = 0;
}

static void clear_line(int mode)
{
    int r = cur_r;
    if (mode == 2) {
        memset(screen[r], ' ', COLS);
    } else if (mode == 1) {
        for (int c = 0; c <= cur_c && c < COLS; c++)
            screen[r][c] = ' ';
    } else {
        for (int c = cur_c; c < COLS; c++)
            screen[r][c] = ' ';
    }
}

static void scroll_up(void)
{
    memmove(&screen[0][0], &screen[1][0], (ROWS - 1) * COLS);
    memset(screen[ROWS - 1], ' ', COLS);
}

static void put_char(unsigned char ch)
{
    if (ch == '\r') {
        cur_c = 0;
    } else if (ch == '\n') {
        cur_r++;
        if (cur_r >= ROWS) {
            scroll_up();
            cur_r = ROWS - 1;
        }
    } else if (ch == '\b') {
        if (cur_c > 0)
            cur_c--;
    } else if (ch == '\t') {
        cur_c = (cur_c + 8) & ~7;
        if (cur_c >= COLS) {
            cur_c = 0;
            cur_r++;
            if (cur_r >= ROWS) {
                scroll_up();
                cur_r = ROWS - 1;
            }
        }
    } else if (ch >= 0x20 && ch < 0x7F) {
        screen[cur_r][cur_c] = ch;
        cur_c++;
        if (cur_c >= COLS) {
            cur_c = 0;
            cur_r++;
            if (cur_r >= ROWS) {
                scroll_up();
                cur_r = ROWS - 1;
            }
        }
    }
}

static int esc_state;   /* 0 normal, 1 ESC, 2 CSI, 3 OSC */
static int csi_priv;
static int csi_params[8];
static int csi_nparam;
static int csi_curparam;
static int csi_have_param;

static void csi_reset(void)
{
    csi_priv = 0;
    csi_nparam = 0;
    csi_curparam = 0;
    csi_have_param = 0;
    memset(csi_params, 0, sizeof(csi_params));
}

static int csi_param(int idx, int def)
{
    if (idx < csi_nparam && csi_params[idx] > 0)
        return csi_params[idx];
    return def;
}

static void csi_push(void)
{
    if (csi_nparam < 8)
        csi_params[csi_nparam++] = csi_have_param ? csi_curparam : 0;
    csi_curparam = 0;
    csi_have_param = 0;
}

static void csi_final(unsigned char f)
{
    int n = csi_param(0, 1);
    if (n < 1) n = 1;

    switch (f) {
    case 'H':
    case 'f': {
        int r = csi_param(0, 1) - 1;
        int c = csi_param(1, 1) - 1;
        if (r < 0) r = 0;
        if (c < 0) c = 0;
        if (r >= ROWS) r = ROWS - 1;
        if (c >= COLS) c = COLS - 1;
        cur_r = r;
        cur_c = c;
        break;
    }
    case 'A': cur_r -= n; if (cur_r < 0) cur_r = 0; break;
    case 'B': cur_r += n; if (cur_r >= ROWS) cur_r = ROWS - 1; break;
    case 'C': cur_c += n; if (cur_c >= COLS) cur_c = COLS - 1; break;
    case 'D': cur_c -= n; if (cur_c < 0) cur_c = 0; break;
    case 'G': cur_c = n - 1; if (cur_c < 0) cur_c = 0; if (cur_c >= COLS) cur_c = COLS - 1; break;
    case 'd': cur_r = n - 1; if (cur_r < 0) cur_r = 0; if (cur_r >= ROWS) cur_r = ROWS - 1; break;
    case 'J':
        if (n == 2) {
            clear_all();
        } else if (n == 1) {
            for (int r = 0; r < cur_r; r++)
                memset(screen[r], ' ', COLS);
            clear_line(1);
        } else {
            clear_line(0);
            for (int r = cur_r + 1; r < ROWS; r++)
                memset(screen[r], ' ', COLS);
        }
        break;
    case 'K':
        clear_line(n);
        break;
    case 'P': {
        int cnt = n;
        if (cnt > COLS - cur_c) cnt = COLS - cur_c;
        memmove(&screen[cur_r][cur_c], &screen[cur_r][cur_c + cnt], COLS - cur_c - cnt);
        memset(&screen[cur_r][COLS - cnt], ' ', cnt);
        break;
    }
    case '@': {
        int cnt = n;
        if (cnt > COLS - cur_c) cnt = COLS - cur_c;
        memmove(&screen[cur_r][cur_c + cnt], &screen[cur_r][cur_c], COLS - cur_c - cnt);
        memset(&screen[cur_r][cur_c], ' ', cnt);
        break;
    }
    case 'X': {
        int cnt = n;
        if (cnt > COLS - cur_c) cnt = COLS - cur_c;
        memset(&screen[cur_r][cur_c], ' ', cnt);
        break;
    }
    case 'm':
    case 'h':
    case 'l':
    case 'r':
    case 'S':
    case 'T':
        break;
    default:
        break;
    }
}

static void feed_byte(unsigned char ch)
{
    if (esc_state == 3) {
        if (ch == 0x07 || ch == 0x1B)
            esc_state = 0;
        return;
    }
    if (esc_state == 1) {
        if (ch == '[') {
            esc_state = 2;
            csi_reset();
        } else if (ch == ']') {
            esc_state = 3;
        } else if (ch == 'c') {
            clear_all();
            esc_state = 0;
        } else if (ch == '(' || ch == ')' || ch == '#') {
            esc_state = 4; /* skip one charset byte */
        } else {
            esc_state = 0;
        }
        return;
    }
    if (esc_state == 4) {
        esc_state = 0;
        return;
    }
    if (esc_state == 2) {
        if (ch >= '0' && ch <= '9') {
            csi_curparam = csi_curparam * 10 + (ch - '0');
            csi_have_param = 1;
        } else if (ch == ';') {
            csi_push();
        } else if (ch == '?') {
            csi_priv = 1;
        } else if (ch >= 0x40 && ch <= 0x7E) {
            if (csi_have_param)
                csi_push();
            csi_final(ch);
            esc_state = 0;
        } else if (ch < 0x20) {
            /* control inside CSI: abort */
            esc_state = 0;
        }
        return;
    }
    if (ch == 0x1B) {
        esc_state = 1;
        return;
    }
    if (ch == 0x07)
        return;
    put_char(ch);
}

/* ---------------- keyboard ---------------- */
#define MAX_KBD 16
static int kbd_fd[MAX_KBD];
static int kbd_idx[MAX_KBD];
static int shift_down, ctrl_down;

static const struct key_map {
    int code;
    char normal;
    char shifted;
} key_map[] = {
    { KEY_A, 'a', 'A' }, { KEY_B, 'b', 'B' }, { KEY_C, 'c', 'C' },
    { KEY_D, 'd', 'D' }, { KEY_E, 'e', 'E' }, { KEY_F, 'f', 'F' },
    { KEY_G, 'g', 'G' }, { KEY_H, 'h', 'H' }, { KEY_I, 'i', 'I' },
    { KEY_J, 'j', 'J' }, { KEY_K, 'k', 'K' }, { KEY_L, 'l', 'L' },
    { KEY_M, 'm', 'M' }, { KEY_N, 'n', 'N' }, { KEY_O, 'o', 'O' },
    { KEY_P, 'p', 'P' }, { KEY_Q, 'q', 'Q' }, { KEY_R, 'r', 'R' },
    { KEY_S, 's', 'S' }, { KEY_T, 't', 'T' }, { KEY_U, 'u', 'U' },
    { KEY_V, 'v', 'V' }, { KEY_W, 'w', 'W' }, { KEY_X, 'x', 'X' },
    { KEY_Y, 'y', 'Y' }, { KEY_Z, 'z', 'Z' },
    { KEY_1, '1', '!' }, { KEY_2, '2', '@' }, { KEY_3, '3', '#' },
    { KEY_4, '4', '$' }, { KEY_5, '5', '%' }, { KEY_6, '6', '^' },
    { KEY_7, '7', '&' }, { KEY_8, '8', '*' }, { KEY_9, '9', '(' },
    { KEY_0, '0', ')' }, { KEY_MINUS, '-', '_' }, { KEY_EQUAL, '=', '+' },
    { KEY_LEFTBRACE, '[', '{' }, { KEY_RIGHTBRACE, ']', '}' },
    { KEY_BACKSLASH, '\\', '|' }, { KEY_SEMICOLON, ';', ':' },
    { KEY_APOSTROPHE, '\'', '"' }, { KEY_GRAVE, '`', '~' },
    { KEY_COMMA, ',', '<' }, { KEY_DOT, '.', '>' }, { KEY_SLASH, '/', '?' },
};

static int kbd_already(int idx)
{
    for (int i = 0; i < kbd_n; i++)
        if (kbd_idx[i] == idx)
            return 1;
    return 0;
}

/* Scan repeatedly: a USB keyboard often enumerates a second or two after the
 * terminal service starts, and can be unplugged/replugged while it runs. */
static void kbd_rescan(void)
{
    for (int i = 0; i < 64 && kbd_n < MAX_KBD; i++) {
        if (kbd_already(i))
            continue;
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0)
            continue;
        unsigned long evbit = 0, keybit = 0;
        if (ioctl(fd, EVIOCGBIT(0, sizeof(evbit)), &evbit) < 0 ||
            !(evbit & (1UL << EV_KEY))) {
            close(fd);
            continue;
        }
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybit)), &keybit) < 0 ||
            !(keybit & (1UL << KEY_A)) || !(keybit & (1UL << KEY_ENTER))) {
            close(fd);
            continue;
        }
        kbd_idx[kbd_n] = i;
        kbd_fd[kbd_n++] = fd;
        fprintf(stderr, "kbd: /dev/input/event%d\n", i);
    }
}

static void send_master(int master, const char *s, int n)
{
    if (n <= 0)
        return;
    (void)!write(master, s, n);
}

static void handle_key(int master, int code, int value)
{
    if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) {
        shift_down = (value != 0);
        return;
    }
    if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL) {
        ctrl_down = (value != 0);
        return;
    }
    if (value != 1 && value != 2)
        return;

    if (code == KEY_ENTER || code == KEY_KPENTER) {
        send_master(master, "\r", 1);
        return;
    }
    if (code == KEY_BACKSPACE) {
        send_master(master, "\x7f", 1);
        return;
    }
    if (code == KEY_TAB) {
        send_master(master, "\t", 1);
        return;
    }
    if (code == KEY_ESC) {
        send_master(master, "\x1b", 1);
        return;
    }
    if (code == KEY_SPACE) {
        send_master(master, " ", 1);
        return;
    }
    if (code == KEY_UP) { send_master(master, "\x1b[A", 3); return; }
    if (code == KEY_DOWN) { send_master(master, "\x1b[B", 3); return; }
    if (code == KEY_RIGHT) { send_master(master, "\x1b[C", 3); return; }
    if (code == KEY_LEFT) { send_master(master, "\x1b[D", 3); return; }
    if (code == KEY_HOME) { send_master(master, "\x1b[H", 3); return; }
    if (code == KEY_END) { send_master(master, "\x1b[F", 3); return; }
    if (code == KEY_DELETE) { send_master(master, "\x1b[3~", 4); return; }
    if (code == KEY_PAGEUP) { send_master(master, "\x1b[5~", 4); return; }
    if (code == KEY_PAGEDOWN) { send_master(master, "\x1b[6~", 4); return; }

    for (unsigned i = 0; i < sizeof(key_map) / sizeof(key_map[0]); i++) {
        if (key_map[i].code != code)
            continue;
        char ch = shift_down ? key_map[i].shifted : key_map[i].normal;
        if (ctrl_down && ch >= 'a' && ch <= 'z')
            ch = (char)(ch - 'a' + 1);
        else if (ctrl_down && ch >= 'A' && ch <= 'Z')
            ch = (char)(ch - 'A' + 1);
        send_master(master, &ch, 1);
        return;
    }
}

static void drain_keyboard(int master, int fd)
{
    struct input_event ev;
    while (read(fd, &ev, sizeof(ev)) == sizeof(ev)) {
        if (ev.type == EV_KEY)
            handle_key(master, ev.code, ev.value);
    }
}

/* ---------------- main ---------------- */
static void on_sig(int sig)
{
    (void)sig;
    stop_req = 1;
}

int main(void)
{
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);
    const char *fxe = getenv("GK_FLIP_X");
    if (fxe) flip_x = atoi(fxe) ? 1 : 0;
    const char *fye = getenv("GK_FLIP_Y");
    if (fye) flip_y = atoi(fye) ? 1 : 0;

    if (fb_open() < 0)
        return 1;

    clear_all();
    kbd_rescan();
    if (kbd_n == 0)
        fprintf(stderr, "kbd: none at start, rescan every 2 s\n");

    struct winsize ws = { .ws_row = ROWS, .ws_col = COLS,
                          .ws_xpixel = W, .ws_ypixel = H };
    int master;
    pid_t child = forkpty(&master, NULL, NULL, &ws);
    if (child < 0) {
        fb_close();
        return 1;
    }
    if (child == 0) {
        setenv("TERM", "linux", 1);
        setenv("COLUMNS", "100", 1);
        setenv("LINES", "30", 1);
        chdir("/root");
        execl("/bin/sh", "sh", "-c",
              "printf '\\033[2J\\033[HMP13xSIP V10 - LCD terminal\\n"
              "Type exit or Ctrl-D to return to the dashboard.\\n\\n'; "
              "exec /bin/sh -i", (char *)NULL);
        _exit(127);
    }

    fcntl(master, F_SETFL, O_NONBLOCK);

    time_t last_scan = 0;
    int last_blink = -1;
    while (!stop_req) {
        time_t now = time(NULL);
        if (now - last_scan >= 2) {
            last_scan = now;
            int before = kbd_n;
            kbd_rescan();
            if (kbd_n != before)
                term_dirty = 1;
        }

        struct pollfd pfds[1 + MAX_KBD];
        int n = 0;
        pfds[n].fd = master;
        pfds[n].events = POLLIN;
        n++;
        for (int i = 0; i < kbd_n; i++) {
            pfds[n].fd = kbd_fd[i];
            pfds[n].events = POLLIN;
            n++;
        }

        int pr = poll(pfds, n, 50);
        if (pr > 0) {
            if (pfds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
                char buf[4096];
                for (;;) {
                    ssize_t rn = read(master, buf, sizeof(buf));
                    if (rn > 0) {
                        term_dirty = 1;
                        for (ssize_t i = 0; i < rn; i++)
                            feed_byte((unsigned char)buf[i]);
                    } else if (rn == 0) {
                        stop_req = 1;
                        break;
                    } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        break;
                    } else {
                        stop_req = 1;
                        break;
                    }
                }
            }
            for (int i = 0; i < kbd_n; i++) {
                if (pfds[1 + i].revents & POLLIN) {
                    drain_keyboard(master, kbd_fd[i]);
                    term_dirty = 1;
                }
            }
        }

        int st;
        if (waitpid(child, &st, WNOHANG) == child)
            break;

        int blink = (int)(time(NULL) & 1);
        if (term_dirty || blink != last_blink) {
            render();
            term_dirty = 0;
            last_blink = blink;
        }
    }

    /* Let the shell go, then restore the framebuffer.  Interactive /bin/sh
     * ignores SIGTERM, so signal the whole PTY process group and fall back
     * to SIGKILL; otherwise systemctl stop waits for the 90s timeout. */
    {
        int st = 0;
        int reaped = 0;
        kill(-child, SIGTERM);
        kill(child, SIGTERM);
        for (int i = 0; i < 50; i++) {
            if (waitpid(child, &st, WNOHANG) == child) { reaped = 1; break; }
            usleep(20000);
        }
        if (!reaped) {
            kill(-child, SIGKILL);
            kill(child, SIGKILL);
            waitpid(child, &st, 0);
        }
    }
    for (int i = 0; i < kbd_n; i++)
        close(kbd_fd[i]);
    close(master);
    fill_rect(0, 0, W, H, C_BLACK);
    fb_blit();
    fb_close();
    return 0;
}
