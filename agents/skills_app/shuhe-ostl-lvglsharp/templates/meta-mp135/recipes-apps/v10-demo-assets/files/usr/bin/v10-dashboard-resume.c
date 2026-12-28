/* Resume the early V10 dashboard supervisor, or fall back to systemd. */
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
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

int main(void)
{
    unlink("/dev/v10-dashboard.stop");
    pid_t sup = read_pid("/dev/v10-dashboard-sup.pid");
    if (sup > 1 && kill(sup, 0) == 0)
        return 0; /* early supervisor alive: it will respawn the dashboard */
    execl("/bin/systemctl", "systemctl", "start", "mp13-dashboard.service",
          (char *)NULL);
    return 1;
}
