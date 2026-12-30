#!/usr/bin/env bash
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
check_machine
TEMPLATES="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# 1) Materialize the self-built board layer snapshot when missing (for a clean clone).
#    On the existing lab workspace layers/meta-mp135 already exists and is kept as-is.
if [ "$BOARD_KIND" != "generic" ]; then
  BOARD_LAYER_DST="$YOCTO_ROOT/layers/meta-mp135"
  if [ ! -d "$BOARD_LAYER_DST" ] || [ "${FORCE_BOARD_LAYER:-0}" = "1" ]; then
    if [ -d "$TEMPLATES/meta-mp135" ]; then
      rm -rf "$BOARD_LAYER_DST"
      cp -a "$TEMPLATES/meta-mp135" "$BOARD_LAYER_DST"
      echo "[ok] board layer copied from repo snapshot to $BOARD_LAYER_DST"
    else
      echo "ERROR: layers/meta-mp135 missing and template not found" >&2; exit 1
    fi
  else
    echo "[ok] board layer already exists: $BOARD_LAYER_DST"
    # Existing workspaces may hold an old meta-mp135 snapshot missing the V10
    # early-init/backlight/dashboard-entry fixes. Warn loudly; caller decides.
    for _f in conf/machine/mp13xsip-v10.conf recipes-apps/v10-demo-assets/v10-demo-assets.bb recipes-kernel/mp135-v10-demo/mp135-v10-demo.bb recipes-bsp/u-boot/stm32mp-extlinux.bbappend recipes-security/optee/optee-os-stm32mp_%.bbappend; do
      if [ -f "$TEMPLATES/meta-mp135/$_f" ] && ! cmp -s "$TEMPLATES/meta-mp135/$_f" "$BOARD_LAYER_DST/$_f"; then
        echo "[warn] $BOARD_LAYER_DST/$_f differs from repo template." >&2
        echo "[warn] For V10 full-image fixes run: FORCE_BOARD_LAYER=1 $0" >&2
        break
      fi
    done
  fi
fi

# 2) Materialize a clean V10/GK build config if the build dir does not exist yet.
if [ ! -f "$BUILD_DIR/conf/local.conf" ]; then
  TPL="$TEMPLATES/${_LVGL_TEMPLATE_DIR}"
  if [ -z "${_LVGL_TEMPLATE_DIR:-}" ] || [ ! -f "$TPL/local.conf" ]; then
    echo "ERROR: no build config template for BOARD_KIND=$BOARD_KIND at $BUILD_DIR (run standard envsetup first or set BOARD_KIND=mp13xsip-v10)." >&2
    exit 1
  fi
  DL="${YOCTO_DL_DIR:-$BUILD_DIR/downloads}"
  mkdir -p "$BUILD_DIR/conf"
  sed -e "s|@YOCTO_DL_DIR@|$DL|g" "$TPL/local.conf" > "$BUILD_DIR/conf/local.conf"
  cp "$TPL/bblayers.conf" "$BUILD_DIR/conf/bblayers.conf"
  [ -f "$TPL/templateconf.cfg" ] && cp "$TPL/templateconf.cfg" "$BUILD_DIR/conf/templateconf.cfg"
  echo "[ok] created $BOARD_KIND build dir $BUILD_DIR (DL_DIR=$DL; SSTATE_DIR defaults to $BUILD_DIR/sstate-cache, fresh build)"
fi

# 3) Materialize the LVGLSharp layer.
LAYER_DST="$YOCTO_ROOT/layers/meta-lvglsharp"
if [ ! -d "$LAYER_DST" ] || [ "${FORCE_LAYER:-0}" = "1" ]; then
  rm -rf "$LAYER_DST"
  cp -a "$TEMPLATES/meta-lvglsharp" "$LAYER_DST"
  echo "[ok] layer copied to $LAYER_DST"
else
  echo "[ok] layer already exists: $LAYER_DST"
fi

cd "$YOCTO_ROOT"
export PATH="$DOTNET_ROOT:$PATH"
set +eu
# shellcheck disable=SC1091
source layers/openembedded-core/oe-init-build-env "$BUILD_DIR" >/dev/null 2>&1
set -eu
add_layer_if_missing() {
  local layer_name="$1" layer_path="$2"
  if ! grep -q "$layer_name" "$BUILD_DIR/conf/bblayers.conf"; then
    BACKUP_DIR="$YOCTO_ROOT/backups/lvglsharp"
    mkdir -p "$BACKUP_DIR"
    cp -a "$BUILD_DIR/conf/bblayers.conf" "$BACKUP_DIR/bblayers.conf.bak-$(date +%Y%m%d-%H%M%S)"
    bitbake-layers add-layer "$layer_path"
    echo "[ok] added $layer_name to $BUILD_DIR/conf/bblayers.conf"
  else
    echo "[ok] $layer_name already in $BUILD_DIR/conf/bblayers.conf"
  fi
}
if [ "$BOARD_KIND" != "generic" ]; then
  add_layer_if_missing meta-mp135 "$YOCTO_ROOT/layers/meta-mp135"
fi
add_layer_if_missing meta-lvglsharp "$LAYER_DST"
# re-read machine after possible conf creation / layer changes
ACTUAL_MACHINE="$(sed -n 's/^[[:space:]]*MACHINE[[:space:]]*=[[:space:]]*"\([^"]*\)".*/\1/p' "$BUILD_DIR/conf/local.conf" | tail -n 1)"
export ACTUAL_MACHINE
check_machine
