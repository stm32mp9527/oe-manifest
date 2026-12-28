#!/bin/sh
# MP13xSIP V10 YT8531 PHY tune.
# Sequence copied from the 256M golden rootfs /etc/init.d/S40network
# (phy_tune_yt8531).  The kernel motorcomm driver for YT8531 does NOT apply
# rx/tx-internal-delay-ps, so the RGMII taps must be written from user space
# after the interface is opened.
#
# Run manually after any `ip link set end0 down/up`:
#   /usr/bin/phy-tune.sh
#
# Log: /var/log/phy-tune.log

PATH=/usr/sbin:/usr/bin:/sbin:/bin
export PATH
LOG=/var/log/phy-tune.log
exec >>"$LOG" 2>&1
echo "=== $(date) phy-tune start ==="

if ! command -v phytool >/dev/null 2>&1; then
    echo "phytool: not found"
    exit 0
fi

tune_one() {
    i="$1"
    [ -e "/sys/class/net/$i" ] || { echo "$i: no netdev"; return 0; }

    n=0
    while [ ! -e "/sys/class/net/$i/phydev" ] && [ "$n" -lt 30 ]; do
        sleep 1
        n=$((n + 1))
    done
    [ -e "/sys/class/net/$i/phydev" ] || { echo "$i: no phydev"; return 0; }

    pa=$(ls -l "/sys/class/net/$i/phydev" 2>/dev/null | \
         sed -n 's/.*:\([0-9a-fA-F][0-9a-fA-F]\)$/\1/p')
    if [ -n "$pa" ]; then
        pa=$((0x$pa))
    else
        case "$i" in
            end0) pa=0 ;;
            end1) pa=1 ;;
            *)    pa=0 ;;
        esac
    fi
    echo "$i: phy=$pa"

    # Extended register access: 0x1E = address, 0x1F = data.
    w() { phytool write "$i/$pa/0x1E" "$1" >/dev/null 2>&1; \
          phytool write "$i/$pa/0x1F" "$2" >/dev/null 2>&1; }
    r() { phytool write "$i/$pa/0x1E" "$1" >/dev/null 2>&1; \
          phytool read "$i/$pa/0x1F" 2>/dev/null; }

    # 1) PkgCfg bit15: enable RX/TX counters and error statistics.
    _c=$(r 0xA0)
    case "$_c" in
        0x*) w 0xA0 $(printf '0x%04x' $(( _c | 0x8000 ))) ;;
        *)   w 0xA0 0x8000 ;;
    esac

    # 2) Registers from the vendor bare-metal init sequence.
    w 0x0D 0x4007
    w 0x0E 0x0000

    # 3) AFE PLL: without this the link comes up but no packet passes.
    w 0xA012 0x00F0

    # 4) Reg 0x0C: clear bit12 (enable RXC clock when no wire plug).
    _v=$(r 0x0C)
    case "$_v" in
        0x*) w 0x0C $(printf '0x%04x' $(( _v & ~0x1000 ))) ;;
    esac

    # 5) RGMII delay: TX tap=8, RX tap=15 -> 0x20F8.
    w 0xA003 0x20F8
    w 0xA00D 0x0180
    w 0xA00E 0x0070

    # 6) Restart auto-negotiation (ANEN + restart).
    _w=$(r 0x00)
    case "$_w" in
        0x*) w 0x00 $(printf '0x%04x' $(( _w | 0x8200 ))) ;;
        *)   w 0x00 0x1340 ;;
    esac
    echo "$i: tune done"
}

# Make sure both ports are administratively up.  systemd-networkd normally
# does this, but the service may run before it.
for i in end0 end1; do
    [ -e "/sys/class/net/$i" ] || continue
    ip link set "$i" up 2>/dev/null || ifconfig "$i" up 2>/dev/null
done

sleep 2

# Write twice: the driver's config_init/open may run between the two passes.
tune_one end0
tune_one end1
sleep 1
tune_one end0
tune_one end1

echo "=== $(date) phy-tune end ==="
