#!/usr/bin/env bash
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$SCRIPT_DIR/env.sh"
check_machine
WANT_IMAGE=0
[ "${1:-}" = "--image" ] && WANT_IMAGE=1

# Clean clone convenience: if the build dir is not prepared yet, materialize
# meta-mp135/meta-lvglsharp and the build config template automatically.
if [ ! -f "$BUILD_DIR/conf/local.conf" ]; then
  echo "[..] build dir $BUILD_DIR is not initialized; running install-layer.sh"
  "$SCRIPT_DIR/install-layer.sh"
fi

# Fresh machines may not have the .NET 10 SDK yet. Reuse a system SDK when
# available, otherwise install it into DOTNET_ROOT via bootstrap-dotnet.sh.
if ! "$DOTNET_ROOT/dotnet" --list-sdks 2>/dev/null | grep -q '^10\.'; then
  SYS_DOTNET="$(command -v dotnet 2>/dev/null || true)"
  if [ -n "$SYS_DOTNET" ] && "$SYS_DOTNET" --list-sdks 2>/dev/null | grep -q '^10\.'; then
    DOTNET_ROOT="$(cd "$(dirname "$(readlink -f "$SYS_DOTNET")")" && pwd)"
    export DOTNET_ROOT
  else
    echo "[..] .NET 10 SDK not found at $DOTNET_ROOT; running bootstrap-dotnet.sh"
    "$SCRIPT_DIR/bootstrap-dotnet.sh"
  fi
fi

cd "$YOCTO_ROOT"
export PATH="$DOTNET_ROOT:$PATH"
set +eu
# shellcheck disable=SC1091
source layers/openembedded-core/oe-init-build-env "$BUILD_DIR" >/dev/null 2>&1
set -eu
bitbake lvglsharp-demo
DEB=$(ls -t "$BUILD_DIR"/tmp-glibc/deploy/deb/*/lvglsharp-demo_*.deb 2>/dev/null | grep -vE -- '-(dbg|dev)' | head -n 1 || true)
[ -n "$DEB" ] && echo "[ok] package: $DEB"
if [ "$WANT_IMAGE" = "1" ]; then
  echo "[..] building shuhe-test-image-core (includes lvglsharp-demo via bbappend)"
  bitbake shuhe-test-image-core
fi
