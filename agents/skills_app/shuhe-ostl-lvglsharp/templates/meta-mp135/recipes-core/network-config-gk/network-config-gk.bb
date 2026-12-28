SUMMARY = "GK_MP135 static end0 network on the 10.10.2.0/24 lab switch"
DESCRIPTION = "end0 = 10.10.2.101/24, gateway/DNS 10.10.2.254. \
Isolated from the MP13xSIP 10.0.0.101 configuration."
LICENSE = "CLOSED"

SRC_URI = "file://80-wired.network \
           file://81-wired-end1.network"

S = "${WORKDIR}"

COMPATIBLE_MACHINE = "gk-mp135-v01"

do_install() {
    install -d ${D}${sysconfdir}/systemd/network
    install -m 0644 ${WORKDIR}/80-wired.network \
        ${D}${sysconfdir}/systemd/network/80-wired.network
    install -m 0644 ${WORKDIR}/81-wired-end1.network \
        ${D}${sysconfdir}/systemd/network/81-wired-end1.network
}

FILES:${PN} += "${sysconfdir}/systemd/network/80-wired.network \
                ${sysconfdir}/systemd/network/81-wired-end1.network"
