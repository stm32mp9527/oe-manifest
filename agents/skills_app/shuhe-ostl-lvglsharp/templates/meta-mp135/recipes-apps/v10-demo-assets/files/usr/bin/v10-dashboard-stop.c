/* Static fast dashboard stop helper for V10 SDR/terminal handoff. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pid_t read_pid(const char *path)
{
    char buf[32];
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    int n = (int)read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[n] = 0;
    return (pid_t)atoi(buf);
}

static int proc_comm_is(pid_t pid, const char *name)
{
    char path[64], buf[64];
    snprintf(path, sizeof(path), "/proc/%d/comm", (int)pid);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    int n = (int)read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[n] = 0;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = 0;
    return strcmp(buf, name) == 0;
}

static int any_dashboard(void)
{
    DIR *d = opendir("/proc");
    if (!d)
        return 0;
    int found = 0;
    struct dirent *e;
    while (!found && (e = readdir(d)) != NULL) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9')
            continue;
        pid_t pid = (pid_t)atoi(e->d_name);
        if (pid > 1 && proc_comm_is(pid, "mp13-dashboard"))
            found = 1;
    }
    closedir(d);
    return found;
}

static void kill_dashboards(int sig)
{
    DIR *d = opendir("/proc");
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9')
            continue;
        pid_t pid = (pid_t)atoi(e->d_name);
        if (pid > 1 && proc_comm_is(pid, "mp13-dashboard"))
            kill(pid, sig);
    }
    closedir(d);
}

static void nsleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

int main(void)
{
    int fd = open("/dev/v10-dashboard.stop", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) close(fd);
    pid_t p1 = read_pid("/dev/v10-dashboard.pid");
    if (p1 > 1) kill(p1, SIGTERM);

    for (int i = 0; i < 20 && access("/dev/v10-dashboard.pid", F_OK) == 0; i++)
        nsleep_ms(10);
    if (any_dashboard()) {
        kill_dashboards(SIGTERM);
        for (int i = 0; i < 30 && any_dashboard(); i++)
            nsleep_ms(10);
        if (any_dashboard())
            kill_dashboards(SIGKILL);
    }
    unlink("/dev/v10-dashboard.pid");
    return 0;
}
