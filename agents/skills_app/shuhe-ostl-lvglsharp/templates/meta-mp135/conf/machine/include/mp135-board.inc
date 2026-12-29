# 所有自研板共用的 machine 设置
#
# 约定（machine conf 的写法）：
#   require conf/machine/stm32mp13-disco.conf      # 只读派生，官方文件不改
#   require conf/machine/include/mp135-board.inc
#   MP135_DTS        = "stm32mp135f-<machine>"
#   MP135_BOOTDEVICE = "emmc" 或 "sdcard"
#
# 新增板子时不要改本文件；本文件只放“所有自研板都一样”的设置。

MP135_BOOTDEVICE ??= "emmc"
# Kernel init= program installed by the board image (V10: /usr/bin/v10-early-init; GK: /usr/bin/gk-early-init).
MP135_EARLY_INIT ??= ""
MP135_DTS_DIR ??= "${MACHINE}"

# 本板没有 WiFi/BT，也不要开机画面
MACHINE_FEATURES:remove = "bluetooth wifi splashscreen"

# 分区/文件系统：与当前量产脚本保持一致
ST_BOOTFS = "1"
ST_VENDORFS = "1"
ST_USERFS = "1"

# 启动介质：官方 conf 默认 sdcard，自研板按 MP135_BOOTDEVICE 覆盖
BOOTDEVICE_LABELS:remove = "sdcard"
BOOTDEVICE_LABELS += "${MP135_BOOTDEVICE}"

# 设备树：只认本板。
# STM32MP_DT_FILES_* 同时被 TF-A / OP-TEE / U-Boot / FIP 使用，因此这里用硬赋值覆盖官方值。
# 注意：不要用全局 :remove = "stm32mp135f-dk" —— OP-TEE 那层故意要用 DK 文件名
# （flavorlist 判定 MP13），全局 remove 会把它的赋值也清空，导致没有 tee 产物。
STM32MP_DT_FILES_EMMC = "${@d.getVar('MP135_DTS') if d.getVar('MP135_BOOTDEVICE') == 'emmc' else ''}"
STM32MP_DT_FILES_SDCARD = "${@d.getVar('MP135_DTS') if d.getVar('MP135_BOOTDEVICE') == 'sdcard' else ''}"
STM32MP_DT_FILES_PROGRAMMER = "${MP135_DTS}"

# 内核 DTB：STM32MP_KERNEL_DEVICETREE 已经由 STM32MP_DT_FILES_* 自动派生，
# 不要再 append KERNEL_DEVICETREE，否则同一 dtb 会出现两次。
# 去掉官方 DK 的 a7-examples dtb，保持 deploy 目录只含本板产物。
LINUX_A7_EXAMPLES_DT:remove = "stm32mp135f-dk-a7-examples"

# U-Boot：统一用官方 defconfig，板级差异由 uboot.cfg 片段追加
UBOOT_CONFIG[default_stm32mp13] := "stm32mp13_defconfig,,u-boot.dtb"

# OP-TEE 的 conf.mk 靠 DK 文件名判定 MP13；实际内容由本层安装。
ST_OPTEE_EXPORT_TA_REF_BOARD:stm32mp1common = "stm32mp135f-dk.dts"

# 分区尺寸不写死：ST 的 image 任务会按实际内容自动计算（旧板 bootfs ~20MB、
# rootfs ~102MB）。写死小尺寸会在 do_image_stsplitpartitions 报
# "mkfs.ext4: Could not allocate block"。
