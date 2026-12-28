#!/bin/bash
# 编译指定板：临时修改 build/conf/local.conf 的 MACHINE，编译结束后自动恢复。
#
# 注意：不能用 bitbake -R 覆盖 MACHINE —— machine conf 在 -R 之前就已经按
# local.conf 选好了，结果会出现“MACHINE 显示新板、配置却还是旧板”的假切换。
#
# 用法：
#   tools/build-board.sh <machine> [image]
#
# 例：
#   tools/build-board.sh mp13xsip-v10
#   tools/build-board.sh ncuc-mp135-v10 shuhe-test-image-core
set -euo pipefail

MACHINE="${1:-}"
IMAGE="${2:-shuhe-test-image-core}"
SHUHE_ROOT="${SHUHE_ROOT:-$(cd "$(dirname "$0")/../../.." && pwd)}"
LAYER_DIR="$(cd "$(dirname "$0")/.." && pwd)"

if [ -z "$MACHINE" ]; then
    echo "用法：tools/build-board.sh <machine> [image]" >&2
    exit 1
fi

# 支持 --list
if [ "$MACHINE" = "--list" ]; then
    echo "可用 machine："
    ls "$LAYER_DIR/conf/machine"/*.conf | xargs -n1 basename | sed 's/\.conf$//'
    exit 0
fi

if [ ! -f "$LAYER_DIR/conf/machine/$MACHINE.conf" ]; then
    echo "未知 machine：$MACHINE" >&2
    echo "可用：" >&2
    ls "$LAYER_DIR/conf/machine"/*.conf | xargs -n1 basename | sed 's/\.conf$//' >&2
    exit 1
fi

# 未显式指定 BUILD_DIR 时按板型选择正式构建目录（也可 export BUILD_DIR=... 覆盖）
if [ -z "${BUILD_DIR:-}" ]; then
    case "$MACHINE" in
        gk-mp135-v01*) BUILD_DIR="$SHUHE_ROOT/build-openstlinuxweston-stm32mp13-disco-test" ;;
        *) BUILD_DIR="$SHUHE_ROOT/build-container" ;;
    esac
fi

LOCAL_CONF="$BUILD_DIR/conf/local.conf"
[ -f "$LOCAL_CONF" ] || { echo "找不到 $LOCAL_CONF" >&2; exit 1; }
# 固定成绝对路径：oe-init-build-env 会 cd 到 BUILD_DIR，trap 里的相对路径会失效
LOCAL_CONF="$(cd "$(dirname "$LOCAL_CONF")" && pwd)/$(basename "$LOCAL_CONF")"

BAK="$LOCAL_CONF.mp135-bak.$$"
cp -a "$LOCAL_CONF" "$BAK"
restore() {
    cp -a "$BAK" "$LOCAL_CONF"
    rm -f "$BAK"
}
trap restore EXIT INT TERM

sed -i "s/^[[:space:]]*MACHINE[[:space:]]*=.*/MACHINE = \"$MACHINE\"/" "$LOCAL_CONF"

cd "$SHUHE_ROOT"
# oe-init-build-env 会引用 BBSERVER/ZSH_NAME 等可选变量，set -u 下会 unbound；
# source 期间临时关闭 -u，之后恢复。
set +u
# shellcheck disable=SC1091
source layers/openembedded-core/oe-init-build-env "$BUILD_DIR" >/dev/null
set -u

echo "MACHINE=$MACHINE  IMAGE=$IMAGE  BUILD_DIR=$BUILD_DIR"
echo "（编译结束后自动恢复 local.conf）"
bitbake "$IMAGE"
