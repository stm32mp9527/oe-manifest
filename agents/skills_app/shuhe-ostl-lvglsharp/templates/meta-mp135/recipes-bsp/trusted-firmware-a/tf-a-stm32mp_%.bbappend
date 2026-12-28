SUMMARY = "meta-mp135: per-board TF-A device tree"
DESCRIPTION = "把 board-dts/<machine>/ 下的 TF-A DTS、FW_CONFIG、DDR 参数装进 TF-A 源码树"
LICENSE = "MIT"

# MP135_DTS 由 conf/machine/<machine>.conf 设置。
# 官方 DK（stm32mp13-disco-dk）没有这个变量，本 bbappend 全部 no-op。
MP135_DTS ??= ""
MP135_DTS_DIR ??= "${MACHINE}"
MP135_ACTIVE = "${@'1' if d.getVar('MP135_DTS') else '0'}"

FILESEXTRAPATHS:prepend := "${MP135_LAYERDIR}/recipes-bsp/board-dts:${MP135_LAYERDIR}/recipes-bsp/trusted-firmware-a/files:"

SRC_URI += "${@'' if d.getVar('MP135_ACTIVE') != '1' else ' '.join('file://%s/%s' % (d.getVar('MP135_DTS_DIR'), f) for f in ('tf-a.dts', 'tf-a-fw-config.dts', 'ddr.dtsi'))}"

# V10 TF-A fast boot (<600ms TFA->U-Boot load_images): eMMC prefetch/HS52MHz,
# reduced power/reset delays, BL2 load_images CNTPCT marker; keep BL2 quiet.
SRC_URI:append:mp13xsip-v10-adc = " file://0003-v10-tfa-fastboot-600ms.patch"
EXTRA_OEMAKE:append:mp13xsip-v10-adc = " LOG_LEVEL=20 STM32MP_EARLY_CONSOLE=0"

# GK fastboot: 不开 STM32MP_EARLY_CONSOLE；BL2 正常 console 已够，
# 省掉 early console 初始化的额外日志/时间（与已验证的 68f75433 FSBL 一致）。
# EXTRA_OEMAKE += "${@'STM32MP_EARLY_CONSOLE=1' if d.getVar('MP135_ACTIVE') == '1' else ''}"

do_configure:prepend() {
    if [ "${MP135_ACTIVE}" != "1" ]; then
        return 0
    fi
    install -d "${S}/fdts"
    install -m 0644 "${WORKDIR}/${MP135_DTS_DIR}/tf-a.dts"            "${S}/fdts/${MP135_DTS}.dts"
    install -m 0644 "${WORKDIR}/${MP135_DTS_DIR}/tf-a-fw-config.dts"  "${S}/fdts/${MP135_DTS}-fw-config.dts"
    install -m 0644 "${WORKDIR}/${MP135_DTS_DIR}/ddr.dtsi"            "${S}/fdts/${MP135_DTS}-ddr.dtsi"

    # GK fast boot 补丁：eMMC 4KB 预取 cache、HS 52MHz、CMD13 100us 重试、
    # 上电/复位/UART reset 延时缩短（详见 files/0001-gk-fastboot-mmc-read.patch）。
    # workspace 的 externalsrc 把 do_patch 禁用了，所以这里幂等 apply。
    if [ "${GK_MP135_FASTBOOT}" = "1" ]; then
        if ! grep -q "GK fast boot: keep a SHORT 100us delay" "${S}/drivers/mmc/mmc.c"; then
            patch -p1 -d "${S}" < "${MP135_LAYERDIR}/recipes-bsp/trusted-firmware-a/files/0001-gk-fastboot-mmc-read.patch"
        fi

        # GK early HDMI: BL2 启动 LTDC+SiI9022 720p60 黑屏，让显示器在
        # BL2/U-Boot 阶段尽早锁定；U-Boot 视频 probe 检测到 LTDCEN 后
        # 不重置桥/不切时钟，只负责把 /splash.bmp 画到同一帧缓冲。
        # 同时在 load_images 完成处打印 CNTPCT 毫秒数，用于 600ms 指标核验。
        if ! grep -q "GK early HDMI" "${S}/plat/st/stm32mp1/bl2_plat_setup.c"; then
            patch -p1 -d "${S}" < "${MP135_LAYERDIR}/recipes-bsp/trusted-firmware-a/files/0002-gk-bl2-hdmi-early.patch"
        fi
    fi

    # V10 fast boot TF-A patch (same MMC prefetch/HS52/delay trims as GK,
    # adapted to the V10 TF-A source without the GK HDMI code, plus the
    # BL2 load_images CNTPCT marker for the <=600ms budget).
    if [ "${MP135_DTS_DIR}" = "mp13xsip-v10-adc" ] || [ "${MP135_DTS_DIR}" = "mp13xsip-v10" ]; then
        if ! grep -q "V10 fast boot: TFA->U-Boot 600ms" "${S}/bl2/bl2_main.c"; then
            patch -p1 -d "${S}" < "${MP135_LAYERDIR}/recipes-bsp/trusted-firmware-a/files/0003-v10-tfa-fastboot-600ms.patch"
        fi
    fi
}
