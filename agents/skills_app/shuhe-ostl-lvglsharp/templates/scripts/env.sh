#!/usr/bin/env bash
# Shared discovery helper for the LVGLSharp/STM32MP13 Yocto skill.
# Override: YOCTO_ROOT, BUILD_DIR, DOTNET_ROOT, BOARD_HOST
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
if [ -z "${BUILD_DIR:-}" ]; then
  if [ -d "$YOCTO_ROOT/build-openstlinuxweston-stm32mp13-disco-test/conf" ]; then
    BUILD_DIR="$YOCTO_ROOT/build-openstlinuxweston-stm32mp13-disco-test"
  else
    BUILD_DIR="$(find "$YOCTO_ROOT" -maxdepth 2 -type f -path '*/conf/local.conf' -printf '%h\n' 2>/dev/null | head -n 1)"
    BUILD_DIR="$(dirname "${BUILD_DIR:-$YOCTO_ROOT/build-unknown}")"
  fi
fi
export BUILD_DIR
export DOTNET_ROOT="${DOTNET_ROOT:-$HOME/.dotnet}"
export BOARD_HOST="${BOARD_HOST:-root@10.10.2.95}"
export SSH_OPTS="${SSH_OPTS:--o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=8}"
