#!/usr/bin/env bash
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/env.sh"
check_machine
TEMPLATES="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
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
if ! grep -q 'meta-lvglsharp' "$BUILD_DIR/conf/bblayers.conf"; then
  BACKUP_DIR="$YOCTO_ROOT/backups/lvglsharp"
  mkdir -p "$BACKUP_DIR"
  cp -a "$BUILD_DIR/conf/bblayers.conf" "$BACKUP_DIR/bblayers.conf.bak-$(date +%Y%m%d-%H%M%S)"
  bitbake-layers add-layer "$LAYER_DST"
  echo "[ok] layer added to $BUILD_DIR/conf/bblayers.conf (backup in $BACKUP_DIR)"
else
  echo "[ok] layer already in $BUILD_DIR/conf/bblayers.conf"
fi
