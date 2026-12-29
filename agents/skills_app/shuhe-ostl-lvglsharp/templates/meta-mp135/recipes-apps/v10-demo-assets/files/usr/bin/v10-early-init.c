/* V10 early init in C: minimal userspace startup, start the boot animation
 * and dashboard in the background, then hand PID 1 to systemd. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static int is_fb0(void)
{
    struct stat st;
    return stat("/dev/fb0", &st) == 0 && S_ISCHR(st.st_mode);
}

static int read_dtb_u32(const char *path, int *val)
{
    unsigned char b[4];
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, b, sizeof(b));
    close(fd);
    if (n != (ssize_t)sizeof(b))
        return -1;
    *val = ((int)b[0] << 24) | ((int)b[1] << 16) |
           ((int)b[2] << 8) | (int)b[3];
    return 0;
}

/* Panel profile lives in the kernel DTB under /chosen so one rootfs can
 * work with multiple 800x480 panel timings/orientations: each panel DTB
 * carries its own timing plus these four orientation flags.  Older DTBs
 * without the properties fall back to /etc/v10-panel-flip. */
static void read_panel_profile(int *flip_x, int *flip_y,
                               int *invert_x, int *invert_y)
{
    int v;
    int got_fx = 0, got_fy = 0, got_ix = 0, got_iy = 0;

    *flip_x = 0;
    *flip_y = 1;
    *invert_x = 0;
    *invert_y = 1;

    if (read_dtb_u32("/proc/device-tree/chosen/v10,panel-flip-x", &v) == 0) {
        *flip_x = v ? 1 : 0;
        got_fx = 1;
    }
    if (read_dtb_u32("/proc/device-tree/chosen/v10,panel-flip-y", &v) == 0) {
        *flip_y = v ? 1 : 0;
        got_fy = 1;
    }
    if (read_dtb_u32("/proc/device-tree/chosen/v10,panel-invert-x", &v) == 0) {
        *invert_x = v ? 1 : 0;
        got_ix = 1;
    }
    if (read_dtb_u32("/proc/device-tree/chosen/v10,panel-invert-y", &v) == 0) {
        *invert_y = v ? 1 : 0;
        got_iy = 1;
    }
    if (got_fx || got_fy || got_ix || got_iy) {
        if (!got_iy)
            *invert_y = *flip_y;
        if (!got_ix)
            *invert_x = 0;
        return;
    }

    char buf[512];
    int fd = open("/etc/v10-panel-flip", O_RDONLY);
    if (fd < 0)
        return;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return;
    buf[n] = 0;
    int have_inv_y = 0;
    char *p = strstr(buf, "FLIP_X=");
    if (p)
        *flip_x = atoi(p + 7) ? 1 : 0;
    p = strstr(buf, "FLIP_Y=");
    if (p) {
        *flip_y = atoi(p + 7) ? 1 : 0;
        if (!have_inv_y)
            *invert_y = *flip_y;
    }
    p = strstr(buf, "INVERT_X=");
    if (p)
        *invert_x = atoi(p + 9) ? 1 : 0;
    p = strstr(buf, "INVERT_Y=");
    if (p) {
        *invert_y = atoi(p + 9) ? 1 : 0;
        have_inv_y = 1;
    }
}

static void write_panel_profile(int flip_x, int flip_y,
                                int invert_x, int invert_y)
{
    char buf[256];
    int len = snprintf(buf, sizeof(buf),
                       "FLIP_X=%d\nFLIP_Y=%d\nINVERT_X=%d\nINVERT_Y=%d\n"
                       "GK_FLIP_X=%d\nGK_FLIP_Y=%d\n"
                       "GK_INVERT_X=%d\nGK_INVERT_Y=%d\n",
                       flip_x, flip_y, invert_x, invert_y,
                       flip_x, flip_y, invert_x, invert_y);
    if (len <= 0 || len >= (int)sizeof(buf))
        return;

    char old[256];
    int fd = open("/etc/v10-panel-flip", O_RDONLY);
    if (fd >= 0) {
        ssize_t n = read(fd, old, sizeof(old));
        close(fd);
        if (n == len && memcmp(old, buf, len) == 0)
            return;
    }
    fd = open("/etc/v10-panel-flip", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        ssize_t r = write(fd, buf, len);
        (void)r;
        close(fd);
    }
}

static void run_modprobe(char *const argv[])
{
    pid_t pid = fork();
    if (pid == 0) {
        int nullfd = open("/dev/null", O_WRONLY);
        if (nullfd >= 0) {
            dup2(nullfd, 1);
            dup2(nullfd, 2);
            if (nullfd > 2) close(nullfd);
        }
        execv("/sbin/modprobe", argv);
        _exit(127);
    }
    if (pid > 0)
        waitpid(pid, NULL, 0);
}

static void load_display_modules(void)
{
    char *a[] = { "modprobe", "-a", "panel-simple", "pwm_bl",
                  "pwm-stm32", "stm-drm", NULL };
    run_modprobe(a);
    if (is_fb0())
        return;
    const char *mods[] = { "panel-simple", "pwm_bl", "pwm-stm32", "stm-drm" };
    for (int i = 0; i < 4; i++) {
        char *m[] = { "modprobe", (char *)mods[i], NULL };
        run_modprobe(m);
    }
}

static void enable_backlight(void)
{
    int fd = -1;
    /* fb0 can be registered slightly before the backlight class device. */
    for (int i = 0; i < 100; i++) {
        fd = open("/sys/class/backlight/panel-backlight/brightness",
                  O_WRONLY);
        if (fd >= 0)
            break;
        struct timespec ts = { 0, 20 * 1000000L };
        nanosleep(&ts, NULL);
    }
    if (fd >= 0) {
        /* Level 2/10 (PWM table 22/255): readable while keeping margin
           for 5V 1A supplies (level 3 could brown out on weak 0.7A
           adapters when the backlight boost turns on).  The V10 DTS keeps
           default-brightness-level=0 to avoid a boot flash, so this is the
           authoritative backlight turn-on. */
        ssize_t r = write(fd, "2\n", 2);
        (void)r;
        close(fd);
    }
}

static void spawn(char *const argv[], char *const envp[])
{
    pid_t pid = fork();
    if (pid == 0) {
        int nullfd = open("/dev/null", O_WRONLY);
        if (nullfd >= 0) {
            dup2(nullfd, 1);
            dup2(nullfd, 2);
            if (nullfd > 2) close(nullfd);
        }
        if (envp)
            execve(argv[0], argv, envp);
        else
            execv(argv[0], argv);
        _exit(127);
    }
}


/* Early dashboard supervisor (in-process, same logic as v10-dashboard-run).
 * Keeping it in the already loaded early-init binary avoids a cold exec/load
 * of the 337 KB static helper on the tight boot path. */
static volatile sig_atomic_t sup_stop_sig = 0;
static volatile sig_atomic_t sup_child_pid = 0;

static void sup_on_term(int sig)
{
    (void)sig;
    sup_stop_sig = 1;
    pid_t p = (pid_t)sup_child_pid;
    if (p > 0)
        kill(p, SIGTERM);
}

static void sup_wrfile(const char *path, const char *s)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        ssize_t r = write(fd, s, strlen(s));
        (void)r;
        close(fd);
    }
}

static void sup_sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static void dashboard_supervisor(void)
{
    char buf[32];
    signal(SIGTERM, sup_on_term);
    signal(SIGINT, sup_on_term);
    signal(SIGHUP, sup_on_term);
    unlink("/dev/v10-dashboard.stop");
    snprintf(buf, sizeof(buf), "%d\n", (int)getpid());
    sup_wrfile("/dev/v10-dashboard-sup.pid", buf);

    for (;;) {
        if (sup_stop_sig)
            break;
        if (access("/dev/v10-dashboard.stop", F_OK) == 0) {
            unlink("/dev/v10-dashboard.pid");
            sup_sleep_ms(20);
            continue;
        }
        pid_t pid = fork();
        if (pid == 0) {
            char *argv[] = { "/usr/bin/mp13-dashboard", NULL };
            execve(argv[0], argv, environ);
            _exit(127);
        }
        if (pid < 0) {
            sup_sleep_ms(100);
            continue;
        }
        sup_child_pid = pid;
        snprintf(buf, sizeof(buf), "%d\n", (int)pid);
        sup_wrfile("/dev/v10-dashboard.pid", buf);
        int st;
        pid_t r;
        do {
            r = waitpid(pid, &st, 0);
        } while (r < 0 && errno == EINTR);
        sup_child_pid = 0;
        unlink("/dev/v10-dashboard.pid");
        if (sup_stop_sig)
            break;
        if (access("/dev/v10-dashboard.stop", F_OK) == 0)
            continue;
        sup_sleep_ms(1000);
    }
    unlink("/dev/v10-dashboard-sup.pid");
    unlink("/dev/v10-dashboard.pid");
    _exit(0);
}

int main(void)
{
    int flip_x, flip_y, invert_x, invert_y;
    char fx[16], fy[16], ix[16], iy[16];

    setenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin", 1);
    mount("proc", "/proc", "proc", 0, NULL);
    mount("sysfs", "/sys", "sysfs", 0, NULL);
    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);

    read_panel_profile(&flip_x, &flip_y, &invert_x, &invert_y);
    write_panel_profile(flip_x, flip_y, invert_x, invert_y);
    snprintf(fx, sizeof(fx), "%d", flip_x);
    snprintf(fy, sizeof(fy), "%d", flip_y);
    snprintf(ix, sizeof(ix), "%d", invert_x);
    snprintf(iy, sizeof(iy), "%d", invert_y);
    setenv("GK_FLIP_X", fx, 1);
    setenv("GK_FLIP_Y", fy, 1);
    setenv("GK_INVERT_X", ix, 1);
    setenv("GK_INVERT_Y", iy, 1);

    if (!is_fb0()) {
        load_display_modules();
        for (int i = 0; i < 100 && !is_fb0(); i++) {
            struct timespec ts = { 0, 10000000 };
            nanosleep(&ts, NULL);
        }
    }

    /* Bootfs DTB keeps backlight off until here, avoiding any flash while
       the display controller/panel are being probed. */
    enable_backlight();

    unlink("/dev/v10-logo-running");
    unlink("/dev/v10-logo-done");
    if (is_fb0() && access("/usr/bin/v10-bootanim", X_OK) == 0) {
        int fd = open("/dev/v10-logo-running", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) close(fd);
        char *anim[] = { "/usr/bin/v10-bootanim", NULL };
        spawn(anim, environ);
    }
    if (access("/usr/bin/mp13-dashboard", X_OK) == 0) {
        pid_t dpid = fork();
        if (dpid == 0) {
            int nullfd = open("/dev/null", O_WRONLY);
            if (nullfd >= 0) {
                dup2(nullfd, 1);
                dup2(nullfd, 2);
                if (nullfd > 2) close(nullfd);
            }
            dashboard_supervisor();
        }
        if (dpid < 0 && access("/usr/bin/v10-dashboard-run", X_OK) == 0) {
            char *dash[] = { "/usr/bin/v10-dashboard-run", NULL };
            spawn(dash, environ);
        }
    } else if (access("/usr/bin/v10-dashboard-run", X_OK) == 0) {
        char *dash[] = { "/usr/bin/v10-dashboard-run", NULL };
        spawn(dash, environ);
    }
    if (access("/usr/bin/v10-uboot-bootdelay0", X_OK) == 0) {
        char *helper[] = { "/usr/bin/v10-uboot-bootdelay0", NULL };
        spawn(helper, environ);
    }

    char *sysd[] = { "/lib/systemd/systemd", NULL };
    execv(sysd[0], sysd);
    for (;;) pause();
    return 0;
}
