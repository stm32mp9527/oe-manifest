#!/usr/bin/env bash
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
DO_REBOOT=0
[ "${1:-}" = "--reboot" ] && DO_REBOOT=1
if [ "$DO_REBOOT" = "1" ]; then
  echo "[..] rebooting $BOARD_HOST for autostart verification"
  ssh $SSH_OPTS "$BOARD_HOST" 'sync; reboot' || true
  sleep 4
  for i in $(seq 1 30); do
    if ssh $SSH_OPTS "$BOARD_HOST" 'true' 2>/dev/null; then break; fi
    sleep 2
  done
fi
ssh $SSH_OPTS "$BOARD_HOST" '
set -e
echo "== service"; systemctl is-active lvglsharp-demo.service; systemctl is-enabled lvglsharp-demo.service || true
echo "== process"; ps w | grep -E "[l]vglsharp-demo" || (echo "process missing" >&2; exit 1)
echo "== files"; ls -l /opt/lvglsharp-demo/lvglsharp-demo /opt/lvglsharp-demo/assets/fonts/NotoSansSC-Regular.otf
echo "== journal"; journalctl -u lvglsharp-demo.service -n 8 --no-pager 2>/dev/null || true
echo "== framebuffer"; cat /sys/class/graphics/fb0/virtual_size /sys/class/graphics/fb0/bits_per_pixel 2>/dev/null
dd if=/dev/fb0 bs=4096 count=450 2>/dev/null | md5sum
'
