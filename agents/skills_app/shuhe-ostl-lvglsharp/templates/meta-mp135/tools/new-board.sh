#!/bin/bash
# 新建一块自研板：复制一块已知可用的板作为起点，生成 machine conf 和板目录。
#
# 用法：
#   tools/new-board.sh <machine> [--from <existing-machine>] [--desc "说明"]
#
# 例：
#   tools/new-board.sh ncuc-mp135-v10 --from mp13xsip-v10 --desc "NCUC TBOX V10"
#
# 生成后：
#   1. 改 conf/machine/<machine>.conf 里的分区/DDR/PMIC 设置；
#   2. 按原理图改 recipes-bsp/board-dts/<machine>/ 下的 DTS（model/compatible/pinmux/PHY）；
#   3. bitbake 时用 build-board.sh <machine>。
set -euo pipefail

LAYER_DIR="$(cd "$(dirname "$0")/.." && pwd)"
MACHINE="${1:-}"
shift || true
FROM="mp13xsip-v10"
DESC=""

while [ $# -gt 0 ]; do
    case "$1" in
        --from) FROM="${2:?--from 需要板名}"; shift 2 ;;
        --desc) DESC="${2:?--desc 需要说明}"; shift 2 ;;
        *) echo "未知参数：$1" >&2; exit 1 ;;
    esac
done

if [ -z "$MACHINE" ]; then
    echo "用法：tools/new-board.sh <machine> [--from <existing-machine>] [--desc \"说明\"]" >&2
    exit 1
fi
if ! echo "$MACHINE" | grep -qE '^[a-z0-9][a-z0-9-]*$'; then
    echo "machine 名只能用小写字母、数字、连字符：$MACHINE" >&2
    exit 1
fi

SRC_CONF="$LAYER_DIR/conf/machine/$FROM.conf"
SRC_DIR="$LAYER_DIR/recipes-bsp/board-dts/$FROM"
DST_CONF="$LAYER_DIR/conf/machine/$MACHINE.conf"
DST_DIR="$LAYER_DIR/recipes-bsp/board-dts/$MACHINE"

[ -f "$SRC_CONF" ] || { echo "找不到源 machine：$SRC_CONF" >&2; exit 1; }
[ -d "$SRC_DIR" ]  || { echo "找不到源板目录：$SRC_DIR" >&2; exit 1; }
[ ! -e "$DST_CONF" ] || { echo "已存在：$DST_CONF" >&2; exit 1; }
[ ! -e "$DST_DIR" ]  || { echo "已存在：$DST_DIR" >&2; exit 1; }

SRC_DTS="$(grep -m1 '^MP135_DTS *=' "$SRC_CONF" | sed 's/.*= *"\(.*\)"/\1/')"
[ -n "$SRC_DTS" ] || { echo "源 machine 没有 MP135_DTS：$SRC_CONF" >&2; exit 1; }
NEW_DTS="stm32mp135f-$MACHINE"

cp -a "$SRC_DIR" "$DST_DIR"
# 源板的 README 写的是源板硬件，新板不能照抄；换成新板 TODO
rm -f "$DST_DIR/README.md"
cat > "$DST_DIR/README.md" <<EOF
# $MACHINE

> 由 \`tools/new-board.sh\` 从 \`$FROM\` 复制生成，**尚未按新板原理图核对**。

## 必须修改

- [ ] \`kernel.dts\` / \`u-boot.dts\` / \`optee.dts\` 的 \`model\`、\`compatible\`
- [ ] 以太网 PHY：型号、MDIO 地址、复位/中断 GPIO、RGMII 引脚
- [ ] DDR 容量/型号（同步改 \`tf-a-fw-config.dts\` 和 machine conf 的 \`MP135_OPTEE_DRAM_SIZE\`）
- [ ] eMMC/SD 启动介质
- [ ] 串口、USB、HDMI、SFP、按键、LED
- [ ] \`kernel.cfg\` / \`uboot.cfg\` 按新板裁剪

## 编译

\`\`\`bash
tools/build-board.sh $MACHINE
\`\`\`
EOF
find "$DST_DIR" -type f \( -name '*.dts' -o -name '*.dtsi' -o -name '*.cfg' -o -name '*.md' \) ! -name 'README.md' -print0 \
    | xargs -0 sed -i "s/$SRC_DTS/$NEW_DTS/g; s/shuhe,$FROM/shuhe,$MACHINE/g"

# machine conf：复制源板设置，替换 DTS / 目录 / 描述
sed -e "s/^MP135_DTS *= *\"$SRC_DTS\"/MP135_DTS = \"$NEW_DTS\"/" \
    -e "s/^MP135_DTS_DIR *= *\"$FROM\"/MP135_DTS_DIR = \"$MACHINE\"/" \
    -e "s/^#@NAME:.*/#@NAME: $MACHINE/" \
    "$SRC_CONF" > "$DST_CONF"

if [ -n "$DESC" ]; then
    sed -i "s|^#@DESCRIPTION:.*|#@DESCRIPTION: $DESC|" "$DST_CONF"
fi

cat <<EOF
已创建：
  $DST_CONF
  $DST_DIR/  (设备树代号 $NEW_DTS)

下一步：
  1) 编辑 $DST_CONF：DDR 容量、PMIC、分区、启动介质；
  2) 按原理图改 $DST_DIR/kernel.dts / u-boot.dts / tf-a.dts / optee.dts
     的 model、compatible、pinmux、PHY 复位/中断、SFP 控制等；
  3) 编译：tools/build-board.sh $MACHINE
EOF
