SUMMARY = "meta-mp135: per-board kernel DTS + config fragment"
DESCRIPTION = "把 board-dts/<machine>/kernel.dts 及其板级 dtsi 装进内核源码树，并追加板级内核配置片段"
LICENSE = "MIT"

MP135_DTS ??= ""
MP135_DTS_DIR ??= "${MACHINE}"
MP135_ACTIVE = "${@'1' if d.getVar('MP135_DTS') else '0'}"

# 板级 DTS 依赖的自定义 dtsi（每块板自己一套，互不共用）
MP135_KERNEL_DTSI = "stm32mp135-test.dtsi stm32mp131-test.dtsi stm32mp133-test.dtsi stm32mp13-test-pinctrl.dtsi"

FILESEXTRAPATHS:prepend := "${MP135_LAYERDIR}/recipes-kernel/linux/files:${MP135_LAYERDIR}/recipes-bsp/board-dts:"

SRC_URI += "${@'' if d.getVar('MP135_ACTIVE') != '1' else ' '.join('file://%s/%s' % (d.getVar('MP135_DTS_DIR'), f) for f in ['kernel.dts', 'kernel.cfg'] + (d.getVar('MP135_KERNEL_DTSI') or '').split())}"

# 内核配置片段：每个板目录一份 kernel.cfg。
# 必须用 :append（meta-st 用的是 KERNEL_CONFIG_FRAGMENTS:arm = "..."，:arm 会替换 base 值）。
KERNEL_CONFIG_FRAGMENTS:append = "${@'' if d.getVar('MP135_ACTIVE') != '1' else ' ' + d.getVar('WORKDIR') + '/' + d.getVar('MP135_DTS_DIR') + '/kernel.cfg'}"

do_configure:prepend() {
    if [ "${MP135_ACTIVE}" != "1" ]; then
        return 0
    fi

    install -m 0644 "${WORKDIR}/${MP135_DTS_DIR}/kernel.dts" "${S}/arch/arm/boot/dts/st/${MP135_DTS}.dts"

    # GK boot logo：替换内核 fbcon 的 224 色 LOGO 图（ASCII PGM P2，1280x688），
    # 内核启动时 simpledrm fb0 一出现 fbcon 就会画它，不依赖 rootfs 服务。
    if [ "${GK_BOOT_LOGO}" = "1" ]; then
        install -m 0644 "${MP135_LAYERDIR}/recipes-kernel/linux/files/logo_linux_clut224.ppm" \
            "${S}/drivers/video/logo/logo_linux_clut224.ppm"
    fi

    # 板级 dtsi：每块板一套，装进内核 dts 目录
    for f in ${MP135_KERNEL_DTSI}; do
        install -m 0644 "${WORKDIR}/${MP135_DTS_DIR}/$f" "${S}/arch/arm/boot/dts/st/$f"
    done

    # 登记 dtb，否则 dts Makefile 不会编它
    if ! grep -q "${MP135_DTS}.dtb" "${S}/arch/arm/boot/dts/st/Makefile"; then
        awk -v d="${MP135_DTS}" '{ print } /stm32mp135f-dk\.dtb/ && !done { print "\t" d ".dtb \\"; done = 1 }' \
            "${S}/arch/arm/boot/dts/st/Makefile" > "${S}/arch/arm/boot/dts/st/Makefile.new"
        mv "${S}/arch/arm/boot/dts/st/Makefile.new" "${S}/arch/arm/boot/dts/st/Makefile"
    fi
}

# 2026-11-16 GK_MP135 V01: OV2640 并口摄像头
# ST 6.6 内核把 v4l2_subdev_pad_config.try_fmt 移除了，ov2640.c 这一行还是旧 API；
# 用 v4l2_subdev_get_try_format(sd, sd_state, 0) 取 try format。只影响启用 OV2640 的板。
SRC_URI:append = "${@' file://0001-media-ov2640-use-v4l2-subdev-get-try-format.patch' if d.getVar('MP135_ACTIVE') == '1' else ''}"
# GK early logo: BL2 已把 Logo 画到固定帧缓冲 0xc7100000；simpledrm 的
# plane atomic_disable 里原本会 memset 清屏，导致交接给 fbcon 时闪黑。
SRC_URI:append = "${@' file://0002-simpledrm-keep-bl2-logo.patch' if d.getVar('GK_BOOT_LOGO') == '1' else ''}"

# 2026-12-01 GK_MP135: disable tracing/ftrace for faster boot.
# Keep official ST machines no-op via MP135_ACTIVE.
# NOTE: must be an absolute ${WORKDIR} path because do_configure runs in ${B}.
SRC_URI:append = "${@' file://disable-tracing.cfg' if d.getVar('MP135_ACTIVE') == '1' else ''}"

# Append after the per-board kernel.cfg so this fragment wins in merge_config.
KERNEL_CONFIG_FRAGMENTS:append = "${@'' if d.getVar('MP135_ACTIVE') != '1' else ' ' + d.getVar('WORKDIR') + '/disable-tracing.cfg'}"

# 2026-12-17 GK_MP135: kernel zImage LZ4 compression for faster boot.
# Bitbake HOSTTOOLS exports lz4c but not lz4, while Linux Makefile defaults
# LZ4=lz4. Override on the make command line so CONFIG_KERNEL_LZ4 builds work
# in the standard Yocto hosttools PATH.
EXTRA_OEMAKE:append = " LZ4=lz4c"

# 2026-12-17 GK_MP135: fbcon normally hides the boot logo when
# console_loglevel <= CONSOLE_LOGLEVEL_QUIET (loglevel<=4); allow the logo
# with loglevel=0 so kernel serial stays quiet while the HDMI logo remains.
SRC_URI:append = "${@' file://0003-fbcon-allow-logo-quiet.patch' if d.getVar('GK_BOOT_LOGO') == '1' else ''}"

# 2026-12-17 GK_MP135: trim unused built-in subsystems for faster boot.
SRC_URI:append = "${@' file://fastboot-trim.cfg' if d.getVar('MP135_ACTIVE') == '1' else ''}"
KERNEL_CONFIG_FRAGMENTS:append = "${@'' if d.getVar('MP135_ACTIVE') != '1' else ' ' + d.getVar('WORKDIR') + '/fastboot-trim.cfg'}"

# GK V10 ADC only: LED1 inverted link, LED0 autonomous traffic.
SRC_URI:append:mp13xsip-v10-adc = " file://0004-mp135-yt8531-rj45-led.patch"

# GK V10: panel hardware orientation from DTB /chosen v10,ltdc-rotation
# (LTDC plane reflection; apps draw normal orientation, no software flip).
SRC_URI:append:mp13xsip-v10-adc = " file://0006-v10-ltdc-panel-hardware-rotation.patch"
