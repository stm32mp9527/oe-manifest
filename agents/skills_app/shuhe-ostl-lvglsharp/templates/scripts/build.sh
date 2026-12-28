#!/usr/bin/env bash
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
WANT_IMAGE=0
[ "${1:-}" = "--image" ] && WANT_IMAGE=1
cd "$YOCTO_ROOT"
export PATH="$DOTNET_ROOT:$PATH"
set +eu
# shellcheck disable=SC1091
source layers/openembedded-core/oe-init-build-env "$BUILD_DIR" >/dev/null 2>&1
set -eu
bitbake lvglsharp-demo
DEB=$(find "$BUILD_DIR/tmp-glibc/deploy/deb" -name 'lvglsharp-demo_*.deb' ! -name '*-dbg*' ! -name '*-dev*' 2>/dev/null | head -n 1 || true)
[ -n "$DEB" ] && echo "[ok] package: $DEB"
if [ "$WANT_IMAGE" = "1" ]; then
  echo "[..] building shuhe-test-image-core (includes lvglsharp-demo via bbappend)"
  bitbake shuhe-test-image-core
fi
