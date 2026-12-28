SUMMARY = "YT8531 RGMII PHY tune for MP13xSIP V10 / GK_MP135 V01"
DESCRIPTION = "Applies the 256M-golden YT8531 PHY register sequence at boot. \
The kernel motorcomm driver does not apply rx/tx-internal-delay-ps for YT8531, \
so 0xA003 is left at the power-on default and RX stops after link-up."
LICENSE = "CLOSED"
COMPATIBLE_MACHINE = "mp13xsip-v10|gk-mp135-v01"

SRC_URI = "file://phytool \
           file://phy-tune.sh \
           file://phy-tune.service"

S = "${WORKDIR}"

inherit systemd

SYSTEMD_SERVICE:${PN} = "phy-tune.service"
# GK fast boot: 由 gk-fastboot 安装的 phy-tune.timer 在开机 20s 后触发，
# 不在启动关键路径上自动起服务；V10 保持原来的 enable 行为不变。
SYSTEMD_AUTO_ENABLE:${PN} = "${@'disable' if d.getVar('MACHINE').startswith('gk-mp135-v01') else 'enable'}"

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${WORKDIR}/phytool ${D}${bindir}/phytool
    install -m 0755 ${WORKDIR}/phy-tune.sh ${D}${bindir}/phy-tune.sh

    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${WORKDIR}/phy-tune.service \
        ${D}${systemd_system_unitdir}/phy-tune.service
}

FILES:${PN} += "${bindir}/phytool ${bindir}/phy-tune.sh \
                ${systemd_system_unitdir}/phy-tune.service"
