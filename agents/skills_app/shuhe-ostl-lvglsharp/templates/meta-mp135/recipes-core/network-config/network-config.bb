SUMMARY = "Static end0/end1 network config for MP13xSIP V10"
DESCRIPTION = "Matches the 256M golden network layout: end0 10.0.0.101/24, \
end1 10.0.1.102/24, DHCP disabled."
LICENSE = "CLOSED"

SRC_URI = "file://80-wired.network \
           file://81-wired-end1.network"

S = "${WORKDIR}"

COMPATIBLE_MACHINE = "mp13xsip-v10"

do_install() {
    install -d ${D}${sysconfdir}/systemd/network
    install -m 0644 ${WORKDIR}/80-wired.network \
        ${D}${sysconfdir}/systemd/network/80-wired.network
    install -m 0644 ${WORKDIR}/81-wired-end1.network \
        ${D}${sysconfdir}/systemd/network/81-wired-end1.network
}

FILES:${PN} += "${sysconfdir}/systemd/network/80-wired.network \
                ${sysconfdir}/systemd/network/81-wired-end1.network"
