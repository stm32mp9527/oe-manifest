SUMMARY = "meta-mp135: per-board U-Boot device tree"
DESCRIPTION = "把 board-dts/<machine>/u-boot.dts + u-boot.dtsi 装进 U-Boot 源码树，并追加板级 defconfig 片段"
LICENSE = "MIT"

MP135_DTS ??= ""
MP135_DTS_DIR ??= "${MACHINE}"
MP135_ACTIVE = "${@'1' if d.getVar('MP135_DTS') else '0'}"
MP135_BOARD_DIR = "${MP135_LAYERDIR}/recipes-bsp/board-dts/${MP135_DTS_DIR}"

FILESEXTRAPATHS:prepend := "${MP135_LAYERDIR}/recipes-bsp/u-boot/files:${MP135_LAYERDIR}/recipes-bsp/board-dts:"

# GK HDMI 开机 Logo（U-Boot LTDC + SiI9022）：只对声明了 GK_HDMI_SPLASH=1 的板子打补丁
SRC_URI:append:class-devupstream = "${@' file://0002-gk-hdmi-sii9022-splash.patch ' if d.getVar('GK_HDMI_SPLASH') == '1' else ''}"

# 所有本层板子：UART4_RX(PD8) 内部上拉，bootdelay=0 直启动不再采样串口输入，防止悬空 RX 噪声中止 autoboot
SRC_URI:append:class-devupstream = "${@' file://0003-v10-uart4-rx-pullup-autoboot.patch ' if d.getVar('MP135_ACTIVE') == '1' else ''}"

# 本 recipe 的 U-Boot 是 devupstream 变体，recipe 里用
#   SRC_URI:class-devupstream = "git://..."
# 把 SRC_URI 整体覆盖掉，所以必须 append 到同一个 override 上才不会被丢掉。
# 文件同时从层目录直接 install（下面），即使 SRC_URI 没生效也能构建。
SRC_URI:append:class-devupstream = "${@'' if d.getVar('MP135_ACTIVE') != '1' else ' '.join('file://%s/%s' % (d.getVar('MP135_DTS_DIR'), f) for f in ('u-boot.dts', 'u-boot.dtsi', 'uboot.cfg'))}"

do_configure:prepend() {
    if [ "${MP135_ACTIVE}" != "1" ]; then
        return 0
    fi

    # V10: keep U-Boot on ST's test control DTB (compatible st,stm32mp135f-test).
    # The V10 kernel DTS-derived u-boot.dts breaks U-Boot at BL33 entry on the
    # current r3.1 stack (BL2/OP-TEE finish, then watchdog 0x74 loop); the
    # stock test DTB is the proven pairing used by the validated V10 FIP.
    # Kernel/TF-A/OP-TEE still use the board V10 DTS from their own recipes.
    if [ "${MP135_DTS_DIR}" = "mp13xsip-v10-adc" ] || [ "${MP135_DTS_DIR}" = "mp13xsip-v10" ]; then
        install -m 0644 "${S}/arch/arm/dts/stm32mp135f-test.dts"         "${S}/arch/arm/dts/${MP135_DTS}.dts"
        install -m 0644 "${S}/arch/arm/dts/stm32mp135f-test-u-boot.dtsi" "${S}/arch/arm/dts/${MP135_DTS}-u-boot.dtsi"
    else
        install -m 0644 "${MP135_BOARD_DIR}/u-boot.dts"  "${S}/arch/arm/dts/${MP135_DTS}.dts"
        # U-Boot 的 Kbuild 会按 <dts>-u-boot.dtsi 自动合并 overlay
        install -m 0644 "${MP135_BOARD_DIR}/u-boot.dtsi" "${S}/arch/arm/dts/${MP135_DTS}-u-boot.dtsi"
    fi

    # 板级 defconfig 片段：带 BEGIN/END 标记，重复构建/切换板子都不会累积。
    # 不用 SRC_URI 的 .cfg 片段是因为 ST 的 do_generate_defconfig 只合并 fastboot 的 *.fb_cfg。
    _cfg="${S}/configs/stm32mp13_defconfig"
    sed -i '/^# meta-mp135 board config BEGIN$/,/^# meta-mp135 board config END$/d' "$_cfg"
    printf '\n# meta-mp135 board config BEGIN\n' >> "$_cfg"
    cat "${MP135_BOARD_DIR}/uboot.cfg" >> "$_cfg"
    printf '# meta-mp135 board config END\n' >> "$_cfg"

    # 把 <dts>.dtb 登记进 arch/arm/dts/Makefile（否则 U-Boot 的 dts Makefile 会报
    # "Device Tree Source ... is not correctly specified"）。
    if ! grep -q "${MP135_DTS}.dtb" "${S}/arch/arm/dts/Makefile"; then
        awk -v d="${MP135_DTS}" '{ print } /stm32mp135f-dk\.dtb/ && !done { print "\t" d ".dtb \\"; done = 1 }' \
            "${S}/arch/arm/dts/Makefile" > "${S}/arch/arm/dts/Makefile.new"
        mv "${S}/arch/arm/dts/Makefile.new" "${S}/arch/arm/dts/Makefile"
    fi
}
