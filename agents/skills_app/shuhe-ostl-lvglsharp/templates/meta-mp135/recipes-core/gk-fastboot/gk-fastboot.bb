SUMMARY = "GK MP135 fast boot rootfs tweaks (early serial shell + early HDMI login + simplified fb + late network)"
LICENSE = "CLOSED"

SRC_URI = "file://gk-early-init \
           file://v10-early-init \
           file://gk-login-clear \
           file://late-network.timer \
           file://late-network.service \
           file://kill-early-shell.service \
           file://gk-net-late.conf \
           file://gk-no-drm.conf \
           file://gk-hdmi-login.service \
           file://phy-tune.timer"

S = "${WORKDIR}"

do_compile[noexec] = "1"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${S}/gk-early-init ${D}${bindir}/gk-early-init
    install -m 0755 ${S}/gk-login-clear ${D}${bindir}/gk-login-clear
    install -m 0755 ${S}/v10-early-init ${D}${bindir}/v10-early-init

    # 自定义 systemd 单元放 /etc/systemd/system（与已验证的现场 rootfs 一致，
    # 并且不依赖 systemd preset 处理）
    install -d ${D}${sysconfdir}/systemd/system
    install -d ${D}${sysconfdir}/systemd/system/timers.target.wants
    install -d ${D}${sysconfdir}/systemd/system/shutdown.target.wants
    install -d ${D}${sysconfdir}/systemd/system/multi-user.target.wants

    install -m 0644 ${S}/late-network.service ${D}${sysconfdir}/systemd/system/late-network.service
    install -m 0644 ${S}/late-network.timer ${D}${sysconfdir}/systemd/system/late-network.timer
    install -m 0644 ${S}/kill-early-shell.service ${D}${sysconfdir}/systemd/system/kill-early-shell.service
    install -m 0644 ${S}/phy-tune.timer ${D}${sysconfdir}/systemd/system/phy-tune.timer
    install -m 0644 ${S}/gk-hdmi-login.service ${D}${sysconfdir}/systemd/system/gk-hdmi-login.service

    ln -sf /etc/systemd/system/late-network.timer \
        ${D}${sysconfdir}/systemd/system/timers.target.wants/late-network.timer
    ln -sf /etc/systemd/system/kill-early-shell.service \
        ${D}${sysconfdir}/systemd/system/shutdown.target.wants/kill-early-shell.service
    ln -sf /etc/systemd/system/phy-tune.timer \
        ${D}${sysconfdir}/systemd/system/timers.target.wants/phy-tune.timer

    # 串口由 gk-early-init 直接起 shell；HDMI tty1 也在 gk-early-init 中直接
    # 后台拉起 agetty（kernel ~1s，不再等 systemd local-fs.target ~5.2s）。
    # gk-hdmi-login.service 仅保留为 fallback（ConditionPathExists 会跳过）。
    ln -sf /dev/null ${D}${sysconfdir}/systemd/system/getty@tty1.service
    ln -sf /dev/null ${D}${sysconfdir}/systemd/system/serial-getty@ttySTM0.service
    ln -sf /dev/null ${D}${sysconfdir}/systemd/system/systemd-networkd-wait-online.service

    # 网络 8s 后加载（避免 udev coldplug 卡启动）；显示驱动禁止自动加载
    install -d ${D}${sysconfdir}/modprobe.d
    install -m 0644 ${S}/gk-net-late.conf ${D}${sysconfdir}/modprobe.d/gk-net-late.conf
    install -m 0644 ${S}/gk-no-drm.conf ${D}${sysconfdir}/modprobe.d/gk-no-drm.conf
}

FILES:${PN} += "${bindir}/gk-early-init \
                ${bindir}/v10-early-init \
                ${bindir}/gk-login-clear \
                ${sysconfdir}/systemd/system \
                ${sysconfdir}/modprobe.d/gk-net-late.conf \
                ${sysconfdir}/modprobe.d/gk-no-drm.conf"
RDEPENDS:${PN} += "systemd"
