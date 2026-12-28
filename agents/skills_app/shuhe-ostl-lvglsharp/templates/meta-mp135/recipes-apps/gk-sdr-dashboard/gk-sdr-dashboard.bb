SUMMARY = "GK MP135 SDR antenna dashboard"
DESCRIPTION = "Simple framebuffer dashboard: ADC spectrum, waterfall, target CNR"
LICENSE = "CLOSED"

SRC_URI = "file://gk_sdr_dashboard.c \
           file://mp135_adc_stream_uapi.h \
           file://font8x8_basic.h \
           file://gk-sdr-dashboard.service"

S = "${WORKDIR}"

inherit systemd

SYSTEMD_SERVICE:${PN} = "gk-sdr-dashboard.service"
SYSTEMD_AUTO_ENABLE = "enable"

do_compile() {
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -I${S} \
        -o ${B}/gk-sdr-dashboard ${S}/gk_sdr_dashboard.c -lm
}

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${B}/gk-sdr-dashboard ${D}${bindir}/gk-sdr-dashboard
    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${S}/gk-sdr-dashboard.service \
        ${D}${systemd_system_unitdir}/gk-sdr-dashboard.service
}

FILES:${PN} += "${bindir}/gk-sdr-dashboard \
                ${systemd_system_unitdir}/gk-sdr-dashboard.service"
