/*
 * v10-uboot-bootdelay0 - one-time fix of the stored U-Boot environment:
 * change bootdelay=1 to bootdelay=0 so U-Boot does not wait 1 s at power-on.
 *
 * The V10 bootfs layout keeps u-boot-env as row "none" in the FlashLayout;
 * older boards may still have an old saved environment in /dev/mmcblk0p5.
 * FIP default environments in the demo image are already patched to 0; this
 * helper updates an existing valid saved copy at boot (background, no
 * boot-time wait).  Preserves serial# and every other variable; only patches
 * the one digit and recomputes the env CRC32.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#define ENV_OFF   0x7e000L   /* offset of the 8 KiB env record in p5 */
#define ENV_SIZE  0x2000
#define ENV_SKIP  5          /* 4-byte CRC + 1-byte flags */

static uint32_t crc32_calc(const uint8_t *p, size_t n)
{
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xedb88320u & (uint32_t)-(int32_t)(crc & 1));
    }
    return ~crc;
}

int main(int argc, char **argv)
{
    const char *dev = argc > 1 ? argv[1] : "/dev/mmcblk0p5";
    int fd = open(dev, O_RDWR);
    if (fd < 0)
        return 0;
    uint8_t buf[ENV_SIZE];
    if (pread(fd, buf, ENV_SIZE, ENV_OFF) != ENV_SIZE) {
        close(fd);
        return 0;
    }
    uint32_t stored = (uint32_t)buf[0] | ((uint32_t)buf[1] << 8) |
                      ((uint32_t)buf[2] << 16) | ((uint32_t)buf[3] << 24);
    uint32_t calc = crc32_calc(buf + ENV_SKIP, ENV_SIZE - ENV_SKIP);
    if (stored != calc) {
        /* blank/corrupt env: U-Boot will use the patched FIP default env */
        close(fd);
        return 0;
    }
    char *data = (char *)buf + ENV_SKIP;
    size_t dlen = ENV_SIZE - ENV_SKIP;
    char *p = NULL;
    for (size_t i = 0; i + 10 < dlen; i++) {
        if (memcmp(data + i, "bootdelay=", 10) == 0) {
            p = data + i + 10;
            break;
        }
    }
    if (!p) {
        close(fd);
        return 0;
    }
    if (*p == '0') {
        close(fd);
        return 0;
    }
    if (*p < '1' || *p > '9') {
        close(fd);
        return 0;
    }
    /* keep one backup of the original record if not present */
    int bfd = open("/root/uboot-env-record.bak", O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (bfd >= 0) {
        (void)!write(bfd, buf, ENV_SIZE);
        close(bfd);
    }
    *p = '0';
    uint32_t ncrc = crc32_calc(buf + ENV_SKIP, ENV_SIZE - ENV_SKIP);
    buf[0] = (uint8_t)ncrc;
    buf[1] = (uint8_t)(ncrc >> 8);
    buf[2] = (uint8_t)(ncrc >> 16);
    buf[3] = (uint8_t)(ncrc >> 24);
    if (pwrite(fd, buf, ENV_SIZE, ENV_OFF) == ENV_SIZE)
        fsync(fd);
    close(fd);
    return 0;
}
