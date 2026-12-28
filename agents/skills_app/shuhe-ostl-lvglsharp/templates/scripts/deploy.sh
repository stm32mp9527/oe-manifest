#!/usr/bin/env bash
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
DEB="${1:-}"
if [ -z "$DEB" ]; then
  DEB=$(find "$BUILD_DIR/tmp-glibc/deploy/deb" -name 'lvglsharp-demo_*.deb' ! -name '*-dbg*' ! -name '*-dev*' 2>/dev/null | head -n 1)
fi
[ -f "$DEB" ] || { echo "ERROR: lvglsharp-demo .deb not found; run build.sh first" >&2; exit 1; }
echo "[..] deploying $(basename "$DEB") to $BOARD_HOST"
# Stream via ssh stdin to /root (board /tmp is small tmpfs, sftp-server is absent).
ssh $SSH_OPTS "$BOARD_HOST" 'cat > /root/lvglsharp-demo.deb' < "$DEB"
ssh $SSH_OPTS "$BOARD_HOST" '
set -e
systemctl stop lvglsharp-demo.service 2>/dev/null || true
if command -v dpkg >/dev/null 2>&1; then
  dpkg -i /root/lvglsharp-demo.deb
else
  rm -rf /opt/lvglsharp-demo
  mkdir -p /opt/lvglsharp-demo /tmp/lvglsharp-deb-x
  rm -rf /tmp/lvglsharp-deb-x && mkdir -p /tmp/lvglsharp-deb-x
  cd /tmp/lvglsharp-deb-x
  ar x /root/lvglsharp-demo.deb 2>/dev/null || (echo "no dpkg/ar on board" >&2; exit 1)
  tar -xf data.tar.* -C /
fi
systemctl daemon-reload
systemctl enable lvglsharp-demo.service >/dev/null 2>&1 || true
systemctl restart lvglsharp-demo.service
sleep 2
systemctl is-active lvglsharp-demo.service
'
echo "[ok] deployed; run verify.sh [--reboot] to validate autostart"
