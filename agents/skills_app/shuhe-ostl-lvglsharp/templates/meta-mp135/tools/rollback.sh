#!/bin/bash
# 回滚到安装 meta-mp135 之前的状态（2026-11-11 备份）。
#
# 用法：
#   tools/rollback.sh [备份目录]
#
# 备份目录默认：<ROOT>/backup-pre-multiboard-20261111（可用参数指定）
# 备份内容：meta-st 的两个 machine conf、build/conf/{local,bblayers}.conf、
#           自研 DTS、当前内核 .config、git HEAD/状态。
set -euo pipefail

ROOT="${SHUHE_ROOT:-$(cd "$(dirname "$0")/../../.." && pwd)}"
BK="${1:-$ROOT/backup-pre-multiboard-20261111}"
BUILD_DIR="${BUILD_DIR:-$ROOT/build-container}"
L="$ROOT/layers/meta-st/meta-st-stm32mp/conf/machine"
B="$BUILD_DIR/conf"

[ -d "$BK" ] || { echo "备份目录不存在：$BK" >&2; exit 1; }

cp -a "$BK/meta-st/stm32mp13-disco.conf"      "$L/"
cp -a "$BK/meta-st/stm32mp13-disco-test.conf" "$L/"
cp -a "$BK/build-conf/local.conf"             "$B/"
cp -a "$BK/build-conf/bblayers.conf"          "$B/"

echo "已恢复："
echo "  $L/stm32mp13-disco.conf"
echo "  $L/stm32mp13-disco-test.conf"
echo "  $B/local.conf"
echo "  $B/bblayers.conf"
echo
echo "注意：layers/meta-mp135 目录没有删除（保留现场）。如需彻底移除："
echo "  rm -rf $ROOT/layers/meta-mp135"
