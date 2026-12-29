#!/usr/bin/env bash
# Verify V10 boot chain + LVGLSharp dashboard entry + app on the board.
# Usage: BOARD_HOST=root@<V10-IP> ./verify.sh [--reboot]
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
require_board_host
DO_REBOOT=0
[ "${1:-}" = "--reboot" ] && DO_REBOOT=1
if [ "$DO_REBOOT" = "1" ]; then
  echo "[..] rebooting $BOARD_HOST to verify default dashboard boot"
  ssh $SSH_OPTS "$BOARD_HOST" 'sync; systemctl reboot' || true
  sleep 5
  ok=0
  for i in $(seq 1 45); do
    if ssh $SSH_OPTS "$BOARD_HOST" 'true' 2>/dev/null; then ok=1; break; fi
    sleep 2
  done
  [ "$ok" = "1" ] || { echo "ERROR: board did not come back at $BOARD_HOST (network/IP persistent?)" >&2; exit 1; }
  sleep 5
fi
ssh $SSH_OPTS "$BOARD_HOST" '
set -e
echo "== cmdline (expect init=/usr/bin/v10-early-init on V10 full image)"
cat /proc/cmdline; echo
case "$(cat /proc/cmdline)" in
  *init=/usr/bin/v10-early-init*) ;;
  *init=/usr/bin/gk-early-init*) echo "ERROR: cmdline uses gk-early-init on V10; stale bootfs/extlinux or stale boot config" >&2; exit 1;;
  *) echo "WARN: cmdline has no expected init=/usr/bin/v10-early-init (old base rootfs?)" >&2;;
esac
echo "== V10 runtime helpers"
ls -l /usr/bin/v10-early-init /usr/bin/v10-dashboard-stop /usr/bin/v10-dashboard-resume 2>/dev/null || \
  echo "WARN: /usr/bin/v10-* missing (deploying .deb to an older base rootfs; rebuild/flash full image for dashboard 06 entry)" >&2
echo "== backlight brightness (expect > 0 on V10)"
BL=/sys/class/backlight/panel-backlight/brightness
if [ -r "$BL" ]; then cat "$BL"; echo; else echo "WARN: $BL missing" >&2; fi
echo "== default UI: dashboard should be running, lvglsharp-demo not enabled"
systemctl is-enabled lvglsharp-demo.service 2>/dev/null || true
if systemctl is-active --quiet lvglsharp-demo.service; then
  echo "[..] lvglsharp-demo already active (app currently on screen)"
else
  if pidof mp13-dashboard >/dev/null 2>&1; then
    echo "dashboard pid: $(pidof mp13-dashboard)"
  else
    echo "WARN: dashboard not running before app start (old rootfs or headless board)" >&2
  fi
  echo "[..] starting lvglsharp-demo.service (same action as dashboard 06 LVGLSharp button)"
  systemctl reset-failed lvglsharp-demo.service 2>/dev/null || true
  systemctl start lvglsharp-demo.service
fi
for i in $(seq 1 24); do
  systemctl is-active --quiet lvglsharp-demo.service && break
  sleep 0.5
done
echo "== app service"; systemctl is-active lvglsharp-demo.service
echo "== app process"; ps | grep -E "[l]vglsharp-demo" || (echo "process missing" >&2; exit 1)
echo "== files"; ls -l /opt/lvglsharp-demo/lvglsharp-demo /opt/lvglsharp-demo/assets/fonts/NotoSansSC-Regular.otf
echo "== journal"; journalctl -u lvglsharp-demo.service --no-pager 2>/dev/null | tail -n 8 || true
echo "== framebuffer"; cat /sys/class/graphics/fb0/virtual_size; echo; cat /sys/class/graphics/fb0/bits_per_pixel; echo
S=$(cat /sys/class/graphics/fb0/stride); H=$(cat /sys/class/graphics/fb0/virtual_size | cut -d, -f2)
echo "== fb md5"; dd if=/dev/fb0 bs=$S count=$H 2>/dev/null | md5sum
'
