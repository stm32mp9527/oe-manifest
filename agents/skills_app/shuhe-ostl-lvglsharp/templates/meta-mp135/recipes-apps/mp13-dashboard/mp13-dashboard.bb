SUMMARY = "MP13 deconstructivist framebuffer dashboard"
DESCRIPTION = "Direct 800x480 framebuffer dashboard with boot-time clock sync. \
Replaces the tty1 login prompt on the LCD; the serial console is unchanged."
LICENSE = "CLOSED"
COMPATIBLE_MACHINE = "mp13xsip-v10"

SRC_URI = "file://dashboard-auto.c \
           file://font8x8_basic.h \
           file://logo_bits.h \
           file://mp13-dashboard.service \
           file://time-sync.sh \
           file://time-sync.service \
           file://time-sync.timer"

S = "${WORKDIR}"

inherit systemd

# V10 boots mp13-dashboard from the /usr/bin/v10-early-init supervisor; the
# systemd unit is kept installed as fallback (v10-dashboard-resume) but must
# NOT be auto-enabled or it runs a second dashboard on /dev/fb0. Only enable
# the clock-sync timer here.
SYSTEMD_SERVICE:${PN} = "time-sync.timer"
SYSTEMD_AUTO_ENABLE:${PN} = "enable"

do_compile() {
    # V10 7"/5" final orientation: FLIP_X=0, SDR launched through the one-shot
    # systemd service.  Keep this recipe binary identical to the lcd-fix variant
    # shipped in the demo rootfs.
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=0 -DSDR_VIA_SERVICE \
        -o mp13-dashboard ${WORKDIR}/dashboard-auto.c -I${WORKDIR} -lm
}

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${B}/mp13-dashboard ${D}${bindir}/mp13-dashboard
    install -m 0755 ${WORKDIR}/time-sync.sh ${D}${bindir}/time-sync.sh

    install -d ${D}${systemd_system_unitdir}
    install -m 0644 ${WORKDIR}/mp13-dashboard.service \
        ${D}${systemd_system_unitdir}/mp13-dashboard.service
    install -m 0644 ${WORKDIR}/time-sync.service \
        ${D}${systemd_system_unitdir}/time-sync.service
    install -m 0644 ${WORKDIR}/time-sync.timer \
        ${D}${systemd_system_unitdir}/time-sync.timer

    # The LCD belongs to the dashboard; no framebuffer login prompt.
    install -d ${D}${sysconfdir}/systemd/system
    ln -sf /dev/null ${D}${sysconfdir}/systemd/system/getty@tty1.service
}

FILES:${PN} += "${bindir}/mp13-dashboard ${bindir}/time-sync.sh \
                ${systemd_system_unitdir}/mp13-dashboard.service \
                ${systemd_system_unitdir}/time-sync.service \
                ${systemd_system_unitdir}/time-sync.timer \
                ${sysconfdir}/systemd/system/getty@tty1.service"
