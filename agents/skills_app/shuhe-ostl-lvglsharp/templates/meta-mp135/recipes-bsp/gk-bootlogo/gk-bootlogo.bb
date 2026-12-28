SUMMARY = "GK_MP135 V01 U-Boot HDMI boot logo (/splash.bmp on bootfs)"
DESCRIPTION = "1280x720 8-bit BMP loaded and drawn by U-Boot LTDC+SiI9022 splash"
LICENSE = "CLOSED"

SRC_URI = "file://splash.bmp"
S = "${WORKDIR}"

do_compile[noexec] = "1"

do_install() {
    # 装到 /boot/splash.bmp：st-image-bootfs 的 reformat_rootfs 会把 /boot/* 移到 bootfs 根，
    # 最终在 bootfs 分区里就是 /splash.bmp，U-Boot splash_screen_prepare() 读取它。
    install -d ${D}/boot
    install -m 0644 ${S}/splash.bmp ${D}/boot/splash.bmp
}

FILES:${PN} = "/boot"
