/* Static early dashboard supervisor for V10 fast boot.
 * Keeps running while /dev/v10-dashboard.stop exists (paused), so SDR/terminal
 * leave can resume the dashboard in milliseconds without systemctl startup. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static volatile sig_atomic_t stop_sig = 0;
static volatile sig_atomic_t child_pid = 0;

static void on_term(int sig)
{
    (void)sig;
    stop_sig = 1;
    pid_t p = (pid_t)child_pid;
    if (p > 0)
        kill(p, SIGTERM);
}

static void wrfile(const char *path, const char *s)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        ssize_t r = write(fd, s, strlen(s));
        (void)r;
        close(fd);
    }
}

static void sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static int env_bit(const char *name, int *out)
{
    const char *e = getenv(name);
    if (!e)
        return 0;
    *out = atoi(e) ? 1 : 0;
    return 1;
}

int main(void)
{
    int flip_x = 0, flip_y = 1, invert_x = 0, invert_y = 1;
    int have_env = 0;
    char buf[512];
    char v[16];

    /* v10-early-init has already selected the panel profile from the DTB
     * and exported it; prefer that over re-reading the file. */
    if (env_bit("GK_FLIP_X", &flip_x) | env_bit("GK_FLIP_Y", &flip_y) |
        env_bit("GK_INVERT_X", &invert_x) | env_bit("GK_INVERT_Y", &invert_y))
        have_env = 1;

    if (!have_env) {
        int fd = open("/etc/v10-panel-flip", O_RDONLY);
        if (fd >= 0) {
            ssize_t n = read(fd, buf, sizeof(buf) - 1);
            close(fd);
            if (n > 0) {
                buf[n] = 0;
                char *p = strstr(buf, "FLIP_X=");
                if (p) flip_x = atoi(p + 7) ? 1 : 0;
                p = strstr(buf, "FLIP_Y=");
                if (p) flip_y = atoi(p + 7) ? 1 : 0;
                invert_x = 0;
                invert_y = flip_y;
                p = strstr(buf, "INVERT_X=");
                if (p) invert_x = atoi(p + 9) ? 1 : 0;
                p = strstr(buf, "INVERT_Y=");
                if (p) invert_y = atoi(p + 9) ? 1 : 0;
            }
        }
    }

    snprintf(v, sizeof(v), "%d", flip_x);
    setenv("GK_FLIP_X", v, 1);
    snprintf(v, sizeof(v), "%d", flip_y);
    setenv("GK_FLIP_Y", v, 1);
    snprintf(v, sizeof(v), "%d", invert_x);
    setenv("GK_INVERT_X", v, 1);
    snprintf(v, sizeof(v), "%d", invert_y);
    setenv("GK_INVERT_Y", v, 1);

    signal(SIGTERM, on_term);
    signal(SIGINT, on_term);
    signal(SIGHUP, on_term);

    unlink("/dev/v10-dashboard.stop");
    snprintf(buf, sizeof(buf), "%d\n", (int)getpid());
    wrfile("/dev/v10-dashboard-sup.pid", buf);

    for (;;) {
        if (stop_sig)
            break;
        if (access("/dev/v10-dashboard.stop", F_OK) == 0) {
            unlink("/dev/v10-dashboard.pid");
            sleep_ms(20);
            continue;
        }
        pid_t pid = fork();
        if (pid == 0) {
            char *argv[] = { "/usr/bin/mp13-dashboard", NULL };
            execve(argv[0], argv, environ);
            _exit(127);
        }
        if (pid < 0) {
            sleep_ms(100);
            continue;
        }
        child_pid = pid;
        snprintf(buf, sizeof(buf), "%d\n", (int)pid);
        wrfile("/dev/v10-dashboard.pid", buf);
        int st;
        pid_t r;
        do {
            r = waitpid(pid, &st, 0);
        } while (r < 0 && errno == EINTR);
        child_pid = 0;
        unlink("/dev/v10-dashboard.pid");
        if (stop_sig)
            break;
        if (access("/dev/v10-dashboard.stop", F_OK) == 0)
            continue;
        sleep_ms(1000);
    }
    unlink("/dev/v10-dashboard-sup.pid");
    unlink("/dev/v10-dashboard.pid");
    return 0;
}
