#!/usr/bin/env bash
# Shared discovery helper for the LVGLSharp/STM32MP13 Yocto skill.
#
# Board/layer mapping in this lab (NOT two separate layer directories):
#   - self-built board layer: <ROOT>/layers/meta-mp135 (multi-board, per-machine conf + board-dts)
#   - mp13xsip-v10 : MACHINE=mp13xsip-v10-adc, canonical build dir=<ROOT>/build-container
#   - gk-mp135     : MACHINE=gk-mp135-v01-opteemin, build dir=<ROOT>/build-openstlinuxweston-stm32mp13-disco-test
#
# Overrides: BOARD_KIND=mp13xsip-v10|gk-mp135|generic, BUILD_DIR, EXPECTED_MACHINE,
#            YOCTO_ROOT, DOTNET_ROOT, BOARD_HOST
set -euo pipefail
_SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
if [ -z "${YOCTO_ROOT:-}" ]; then
  _CAND="$(cd "$_SCRIPT_DIR/../../../../../../.." && pwd 2>/dev/null || true)"
  if [ -n "$_CAND" ] && [ -d "$_CAND/layers" ] && [ -d "$_CAND/.repo" ]; then
    YOCTO_ROOT="$_CAND"
  else
    YOCTO_ROOT="${HOME}/work/shuhe"
  fi
fi
export YOCTO_ROOT

export BOARD_KIND="${BOARD_KIND:-mp13xsip-v10}"
case "$BOARD_KIND" in
  mp13xsip-v10|v10|mp13xsip-v10-adc)
    _DEFAULT_MACHINE="mp13xsip-v10-adc"
    _PREFERRED_BUILD="build-container"
    _FALLBACK_BUILD="build-openstlinuxweston-stm32mp13-disco-test"
    _DEFAULT_BOARD_HOST="root@10.10.2.230"
    ;;
  gk-mp135|gk|gk-mp135-v01-opteemin)
    _DEFAULT_MACHINE="gk-mp135-v01-opteemin"
    _PREFERRED_BUILD="build-openstlinuxweston-stm32mp13-disco-test"
    _FALLBACK_BUILD="build-container"
    _DEFAULT_BOARD_HOST="root@10.10.2.102"
    ;;
  generic|stm32mp13-disco-test|stm32mp13-disco|""|*)
    _DEFAULT_MACHINE=""
    _PREFERRED_BUILD="build-openstlinuxweston-stm32mp13-disco-test"
    _FALLBACK_BUILD="build-container"
    _DEFAULT_BOARD_HOST=""
    ;;
esac
export EXPECTED_MACHINE="${EXPECTED_MACHINE-${_DEFAULT_MACHINE}}"

if [ -z "${BUILD_DIR:-}" ]; then
  if [ -d "$YOCTO_ROOT/$_PREFERRED_BUILD/conf" ]; then
    BUILD_DIR="$YOCTO_ROOT/$_PREFERRED_BUILD"
  elif [ -d "$YOCTO_ROOT/$_FALLBACK_BUILD/conf" ]; then
    BUILD_DIR="$YOCTO_ROOT/$_FALLBACK_BUILD"
  else
    _CONF="$( { find "$YOCTO_ROOT" -maxdepth 2 -type f -path '*/conf/local.conf' -printf '%h\n' 2>/dev/null || true; } | head -n 1)"
    if [ -n "$_CONF" ]; then
      BUILD_DIR="$(dirname "$_CONF")"
    else
      BUILD_DIR="$YOCTO_ROOT/build-unknown"
    fi
  fi
fi
export BUILD_DIR

ACTUAL_MACHINE=""
if [ -f "$BUILD_DIR/conf/local.conf" ]; then
  ACTUAL_MACHINE="$(sed -n 's/^[[:space:]]*MACHINE[[:space:]]*=[[:space:]]*"\([^"]*\)".*/\1/p' "$BUILD_DIR/conf/local.conf" | tail -n 1)"
fi
export ACTUAL_MACHINE

export DOTNET_ROOT="${DOTNET_ROOT:-$HOME/.dotnet}"
export BOARD_HOST="${BOARD_HOST:-$_DEFAULT_BOARD_HOST}"
export SSH_OPTS="${SSH_OPTS:--o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=8}"

check_machine() {
  echo "[info] YOCTO_ROOT=$YOCTO_ROOT"
  echo "[info] BUILD_DIR=$BUILD_DIR"
  echo "[info] BOARD_KIND=$BOARD_KIND  MACHINE=${ACTUAL_MACHINE:-<unknown>}  EXPECTED_MACHINE=${EXPECTED_MACHINE:-<any>}"
  if [ -n "$EXPECTED_MACHINE" ] && [ -n "$ACTUAL_MACHINE" ] && [ "$EXPECTED_MACHINE" != "$ACTUAL_MACHINE" ]; then
    echo "ERROR: build dir MACHINE ($ACTUAL_MACHINE) != expected ($EXPECTED_MACHINE)." >&2
    echo "       Use BOARD_KIND=mp13xsip-v10 (build-container, mp13xsip-v10-adc) or" >&2
    echo "       BOARD_KIND=gk-mp135 (build-openstlinuxweston-stm32mp13-disco-test, gk-mp135-v01-opteemin)," >&2
    echo "       or set EXPECTED_MACHINE explicitly." >&2
    exit 1
  fi
  if [ "$ACTUAL_MACHINE" = "mp13xsip-v10-adc" ] && [ "$BOARD_KIND" = "gk-mp135" ]; then
    echo "ERROR: this is the V10 build dir, not GK." >&2; exit 1
  fi
  if [ "$ACTUAL_MACHINE" = "gk-mp135-v01-opteemin" ] && [ "$BOARD_KIND" = "mp13xsip-v10" ]; then
    echo "ERROR: this is the GK build dir, not V10 (use BOARD_KIND=gk-mp135)." >&2; exit 1
  fi
}
