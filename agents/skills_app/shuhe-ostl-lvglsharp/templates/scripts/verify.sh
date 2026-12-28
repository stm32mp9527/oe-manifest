#!/usr/bin/env bash
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
require_board_host
DO_REBOOT=0
[ "${1:-}" = "--reboot" ] && DO_REBOOT=1
if [ "$DO_REBOOT" = "1" ]; then
  echo "[..] rebooting $BOARD_HOST for autostart verification"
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
echo "== service"; systemctl is-active lvglsharp-demo.service; systemctl is-enabled lvglsharp-demo.service
echo "== process"; ps | grep -E "[l]vglsharp-demo" || (echo "process missing" >&2; exit 1)
echo "== files"; ls -l /opt/lvglsharp-demo/lvglsharp-demo /opt/lvglsharp-demo/assets/fonts/NotoSansSC-Regular.otf
echo "== journal"; journalctl -u lvglsharp-demo.service --no-pager 2>/dev/null | tail -n 8 || true
echo "== framebuffer"; cat /sys/class/graphics/fb0/virtual_size; echo; cat /sys/class/graphics/fb0/bits_per_pixel; echo
S=$(cat /sys/class/graphics/fb0/stride); H=$(cat /sys/class/graphics/fb0/virtual_size | cut -d, -f2)
echo "== fb md5"; dd if=/dev/fb0 bs=$S count=$H 2>/dev/null | md5sum
'
