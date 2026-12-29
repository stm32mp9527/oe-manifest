#!/usr/bin/env bash
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
require_board_host
DEB="${1:-}"
if [ -z "$DEB" ]; then
  DEB=$(ls -t "$BUILD_DIR"/tmp-glibc/deploy/deb/*/lvglsharp-demo_*.deb 2>/dev/null | grep -vE -- '-(dbg|dev)' | head -n 1)
fi
[ -f "$DEB" ] || { echo "ERROR: lvglsharp-demo .deb not found; run build.sh first" >&2; exit 1; }
LOCAL_MD5=$(md5sum "$DEB" | awk '{print $1}')
echo "[..] deploying $(basename "$DEB") (md5 $LOCAL_MD5) to $BOARD_HOST"
# Board /tmp is small; dropbear may lack sftp-server, so stream via ssh stdin to /root
# and verify the md5 end-to-end.
REMOTE_MD5=""
for attempt in 1 2 3; do
  ssh $SSH_OPTS "$BOARD_HOST" 'cat > /root/lvglsharp-demo.deb' < "$DEB"
  REMOTE_MD5=$(ssh $SSH_OPTS "$BOARD_HOST" "md5sum /root/lvglsharp-demo.deb | awk '{print \$1}'" | tr -d '\r')
  [ "$REMOTE_MD5" = "$LOCAL_MD5" ] && break
  echo "[warn] transfer md5 mismatch (attempt $attempt): $REMOTE_MD5 != $LOCAL_MD5"
  sleep 1
done
if [ "$REMOTE_MD5" != "$LOCAL_MD5" ]; then
  echo "ERROR: board deb md5 mismatch after 3 attempts" >&2
  exit 1
fi
ssh $SSH_OPTS "$BOARD_HOST" '
set -e
systemctl stop lvglsharp-demo.service 2>/dev/null || true
# Remove obsolete .NET 8 direct-fb demo from older V10 rootfs images.
rm -rf /root/dotnet-demo /root/dotnet-demo-play.sh
if command -v dpkg >/dev/null 2>&1; then
  # Some lab rootfs have libstdc++ runtime files but an incomplete dpkg status DB;
  # --force-depends keeps dpkg from leaving the package unconfigured in that case.
  if ! dpkg -i --force-depends /root/lvglsharp-demo.deb; then
    echo "ERROR: dpkg -i failed (corrupt transfer or insufficient space?)" >&2
    exit 1
  fi
  [ -x /opt/lvglsharp-demo/lvglsharp-demo ] || { echo "dpkg did not install /opt/lvglsharp-demo" >&2; exit 1; }
else
  # Board /tmp is a small tmpfs; unpack on rootfs instead.
  rm -rf /opt/lvglsharp-demo /root/lvglsharp-deb-x
  mkdir -p /root/lvglsharp-deb-x
  cd /root/lvglsharp-deb-x
  ar x /root/lvglsharp-demo.deb
  tar -xf data.tar.* -C /
  cd /
  rm -rf /root/lvglsharp-deb-x
fi
rm -f /root/lvglsharp-demo.deb
systemctl daemon-reload
# Default UX: keep the V10 dashboard on boot; dashboard 06 LVGLSharp starts the app on demand.
systemctl disable lvglsharp-demo.service >/dev/null 2>&1 || true
systemctl reset-failed lvglsharp-demo.service 2>/dev/null || true
if [ -x /usr/bin/v10-dashboard-resume ]; then
  systemctl stop lvglsharp-demo.service 2>/dev/null || true
  /usr/bin/v10-dashboard-resume
  sleep 2
  echo "[ok] dashboard running with 06 LVGLSharp entry"
else
  systemctl restart lvglsharp-demo.service
  sleep 3
  systemctl is-active lvglsharp-demo.service
fi
'
echo "[ok] deployed; run verify.sh [--reboot] to validate autostart"
