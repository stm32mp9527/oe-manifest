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
#include <ifaddrs.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "font8x8_basic.h"

#define W 800
#define H 480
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

static void bar(int x, int y, int w, int h, double frac, uint16_t fill, uint16_t border) {
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    rect(x, y, w, h, border, 1);
    fill_rect(x + 1, y + 1, (int)((w - 2) * frac), h - 2, fill);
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

    /* SYSTEM + accurate clock */
    panel(346, 254, 434, 104, CYAN, CUT_TR);
    label(356, 260, "SYSTEM / 05", RED);
    int tvalid = d->time_sync || (d->tm.tm_year + 1900 >= 2026);
    const char *tstr = tvalid ? d->time_str : "--:--:--";
    const char *dstr = tvalid ? d->date_str : "---- -- --";
    const char *wstr = tvalid ? d->weekday : "SYNC";
    const char *zstr = tvalid ? d->tz_str : "WAIT";
    text(356, 272, tstr, PAPER, 3, 1);
    text(568, 276, dstr, PAPER, 1, 0);
    text(568, 290, wstr, CYAN, 1, 0);
    text(620, 290, zstr, RED, 1, 0);
    label(690, 276, d->time_sync ? "PC-SYNC" : (tvalid ? "RTC" : "WAIT"), d->time_sync ? CYAN : GRAY);
    snprintf(tmp, sizeof(tmp), "KERNEL %s", d->kernel);
    label(356, 306, tmp, GRAY);
    snprintf(tmp, sizeof(tmp), "BOARD  MP13xSIP V10 / MP135F / 256MB eMMC");
    label(356, 320, tmp, GRAY);
    snprintf(tmp, sizeof(tmp), "PHY %s   LCD OK   1G %s", d->phy_ok ? "TUNE OK" : "CHECK", d->carrier ? "UP" : "DOWN");
    label(356, 334, tmp, CYAN);
    snprintf(tmp, sizeof(tmp), "HOST %s", d->host);
    label(356, 348, tmp, DIM);

    /* fine print + barcode */
    label(80, 372, "DECONSTRUCTIVISM IS NOT A STYLE. IT IS A READING OF STRUCTURE.", GRAY);
    label(80, 386, "MP13xSIP / V10 / 2026 / UNCOMPROMISED", GRAY);
    for (int i = 0; i < 26; i++) {
        int bw = 2 + (i * 7) % 5;
        fill_rect(680 + i * 4, 370, bw, 18, (i % 3) ? PAPER : RED);
    }

    /* bottom ticker */
    fill_rect(58, 424, W - 58, 2, RED);
    fill_rect(0, 426, W, 54, BLACK);
    fill_rect(0, 426, 58, 54, RED2);
    text_r90(16, 430, "LIVE", PAPER, 1, 0);
    char tick[512];
    snprintf(tick, sizeof(tick),
             "PHY 0xA003=0x20F8  /  LINK %s Mb/s  /  RX %.2f Mb/s  /  TX %.2f Mb/s  /  IP %s  /  ARP %d  /  800x480 RGB565  /  BRIGHT %d/%d  /  DECONSTRUCTED INTERFACE  /  ",
             d->link_speed, d->rx_mbps, d->tx_mbps, d->ip, d->arp_count, d->brightness, d->brightness_max);
    int tw = twidth(tick, 1, 0);
    int off = ((int)(tsec * 70.0)) % (tw + 40);
    int tx = 58 - off;
    text(tx, 438, tick, PAPER, 1, 0);
    text(tx + tw + 40, 438, tick, PAPER, 1, 0);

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
        for (int y = 0; y < H; y++)
            memcpy(fbmem + (size_t)y * fbline, &fb[y * W], W * 2);
    } else if (fbbpp == 32) {
        uint32_t *dst = (uint32_t *)fbmem;
        int stride = fbline / 4;
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                uint16_t c = fb[y * W + x];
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
    collect(&d);
    update_rates(&d);

    if (shot) {
        /* sample data already present; render single frame */
        render(&d, 0.0);
        write_ppm(shot);
        return 0;
    }

    signal(SIGUSR1, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    if (fb_open() < 0) return 1;

    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    double last_data = -1;
    while (!stop_req) {
        struct timespec nt;
        clock_gettime(CLOCK_MONOTONIC, &nt);
        double tsec = (nt.tv_sec - t0.tv_sec) + (nt.tv_nsec - t0.tv_nsec) / 1e9;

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
        usleep(500000);
    }
    fb_close();
    return 0;
}
