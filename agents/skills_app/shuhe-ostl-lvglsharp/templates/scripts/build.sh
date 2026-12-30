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
  # Guard against stale meta-mp135 in an existing workspace (missing V10
  # early-init/backlight/dashboard-entry fixes -> broken full image).
  if [ "$BOARD_KIND" = "mp13xsip-v10" ]; then
    if ! grep -q 'MP135_EARLY_INIT = "/usr/bin/v10-early-init"' "$YOCTO_ROOT/layers/meta-mp135/conf/machine/mp13xsip-v10.conf" 2>/dev/null || \
       [ ! -f "$YOCTO_ROOT/layers/meta-mp135/recipes-apps/v10-demo-assets/v10-demo-assets.bb" ] || \
       [ ! -f "$YOCTO_ROOT/layers/meta-mp135/recipes-kernel/mp135-v10-demo/mp135-v10-demo.bb" ] || \
       ! grep -q 'v10-demo-assets' "$YOCTO_ROOT/layers/meta-mp135/conf/machine/mp13xsip-v10.conf" 2>/dev/null || \
       ! grep -q 'mp135-v10-demo' "$YOCTO_ROOT/layers/meta-mp135/conf/machine/mp13xsip-v10.conf" 2>/dev/null; then
      echo "ERROR: $YOCTO_ROOT/layers/meta-mp135 is stale (missing V10 early-init/assets/demo-driver fixes)." >&2
      echo "       Refresh it first: (cd $SCRIPT_DIR && FORCE_BOARD_LAYER=1 ./install-layer.sh)" >&2
      exit 1
    fi
  fi
  echo "[..] building shuhe-test-image-core (includes lvglsharp-demo + V10 demo assets/drivers)"
  bitbake shuhe-test-image-core
  echo "[..] packaging self-contained V10 flash release"
  RELEASE_DIR="$("$SCRIPT_DIR/package-release.sh")"
  echo "[ok] release package: $RELEASE_DIR"
  echo "[..] checking final image and FlashLayout dependencies"
  "$SCRIPT_DIR/check-image.sh" "$RELEASE_DIR"
fi
