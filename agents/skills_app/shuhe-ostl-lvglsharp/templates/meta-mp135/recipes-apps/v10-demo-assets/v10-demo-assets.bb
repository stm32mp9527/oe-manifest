SUMMARY = "MP13xSIP V10 early init, dashboard supervisor and runtime assets"
DESCRIPTION = "Board runtime used by the V10 full image: /usr/bin/v10-early-init (kernel init=), early dashboard supervisor helpers, panel/lcd helpers, runtime scripts and systemd units."
LICENSE = "CLOSED"
LIC_FILES_CHKSUM = ""

SRC_URI = "file://etc file://root file://usr file://gen_demo_media.py"
S = "${WORKDIR}"
B = "${WORKDIR}/build"

do_compile() {
    mkdir -p ${B}
    ${CC} ${CFLAGS} ${LDFLAGS} -static -O2 -o ${B}/v10-early-init ${S}/usr/bin/v10-early-init.c
    ${CC} ${CFLAGS} ${LDFLAGS} -static -O2 -o ${B}/v10-dashboard-stop ${S}/usr/bin/v10-dashboard-stop.c
    ${CC} ${CFLAGS} ${LDFLAGS} -static -O2 -o ${B}/v10-dashboard-resume ${S}/usr/bin/v10-dashboard-resume.c
    ${CC} ${CFLAGS} ${LDFLAGS} -static -O2 -o ${B}/v10-dashboard-run ${S}/usr/bin/v10-dashboard-run.c
}

do_install() {
    install -d ${D}${bindir} ${D}/root/adc ${D}${sysconfdir}/systemd/system ${D}${datadir}/v10-panel

    install -m 0755 ${B}/v10-early-init ${D}${bindir}/
    install -m 0755 ${B}/v10-dashboard-stop ${D}${bindir}/
    install -m 0755 ${B}/v10-dashboard-resume ${D}${bindir}/
    install -m 0755 ${B}/v10-dashboard-run ${D}${bindir}/
    install -m 0755 ${S}/usr/bin/lcd-sync ${D}${bindir}/
    install -m 0755 ${S}/usr/bin/gk-splash.sh ${D}${bindir}/

    install -m 0755 ${S}/root/mp13-terminal.sh ${D}/root/
    install -m 0755 ${S}/root/mp13-sdr-once.sh ${D}/root/
    install -m 0755 ${S}/root/adc/use-5ms.sh ${D}/root/adc/
    install -m 0755 ${S}/root/pwm-dac-load.sh ${D}/root/
    install -m 0755 ${S}/root/pwm_wav_loop.sh ${D}/root/
    install -m 0755 ${S}/root/pwm_wav_loop_stop.sh ${D}/root/
    install -m 0755 ${S}/root/pwm_mp3_loop.sh ${D}/root/
    install -m 0755 ${S}/root/pwm_mp3_loop_stop.sh ${D}/root/
    install -m 0755 ${S}/root/mp13-video-play.sh ${D}/root/
    # Legally redistributable demo audio/video generated at build time.
    python3 ${S}/gen_demo_media.py ${D}/root

    install -m 0644 ${S}/etc/v10-panel-flip ${D}${sysconfdir}/
    install -m 0644 ${S}/etc/lcd.conf ${D}${sysconfdir}/
    install -m 0644 ${S}/etc/systemd/system/mp13-dashboard.service ${D}${sysconfdir}/systemd/system/
    install -m 0644 ${S}/etc/systemd/system/mp135-pf12-adc.service ${D}${sysconfdir}/systemd/system/
    install -m 0644 ${S}/etc/systemd/system/mp13-sdr-once.service ${D}${sysconfdir}/systemd/system/
    install -m 0644 ${S}/etc/systemd/system/mp13-terminal.service ${D}${sysconfdir}/systemd/system/
    install -m 0644 ${S}/etc/systemd/system/lcd-sync.service ${D}${sysconfdir}/systemd/system/
    install -m 0644 ${S}/etc/systemd/system/lcd-sync.path ${D}${sysconfdir}/systemd/system/
    install -m 0644 ${S}/etc/systemd/system/lcd-stop.service ${D}${sysconfdir}/systemd/system/
    install -m 0644 ${S}/etc/systemd/system/gk-splash.service ${D}${sysconfdir}/systemd/system/

    # V10 boots the dashboard through the v10-early-init supervisor, so the
    # systemd dashboard unit stays installed but NOT enabled (no duplicate UI).
    install -d ${D}${sysconfdir}/systemd/system/basic.target.wants
    ln -sf /etc/systemd/system/mp135-pf12-adc.service \
        ${D}${sysconfdir}/systemd/system/basic.target.wants/mp135-pf12-adc.service
    install -d ${D}${sysconfdir}/systemd/system/multi-user.target.wants
    ln -sf /etc/systemd/system/lcd-stop.service \
        ${D}${sysconfdir}/systemd/system/multi-user.target.wants/lcd-stop.service
    ln -sf /etc/systemd/system/lcd-sync.path \
        ${D}${sysconfdir}/systemd/system/multi-user.target.wants/lcd-sync.path

    install -m 0644 ${S}/usr/share/v10-logo.rgb565 ${D}${datadir}/
    install -m 0644 ${S}/usr/share/v10-logo.xrgb8888 ${D}${datadir}/
    install -m 0644 ${S}/usr/share/v10-panel/panel-5.dtb ${D}${datadir}/v10-panel/
    install -m 0644 ${S}/usr/share/v10-panel/panel-7.dtb ${D}${datadir}/v10-panel/
    install -m 0644 ${S}/usr/share/v10-panel/SHA256SUMS ${D}${datadir}/v10-panel/
}

FILES:${PN} += " \
    ${bindir}/v10-early-init \
    ${bindir}/v10-dashboard-stop \
    ${bindir}/v10-dashboard-resume \
    ${bindir}/v10-dashboard-run \
    ${bindir}/lcd-sync \
    ${bindir}/gk-splash.sh \
    /root/mp13-terminal.sh \
    /root/mp13-sdr-once.sh \
    /root/adc/use-5ms.sh \
    /root/pwm-dac-load.sh \
    /root/pwm_wav_loop.sh \
    /root/pwm_wav_loop_stop.sh \
    /root/pwm_mp3_loop.sh \
    /root/pwm_mp3_loop_stop.sh \
    /root/mp13-video-play.sh \
    /root/demo_chime.wav \
    /root/video.wav \
    /root/video.rgb565 \
    ${sysconfdir}/v10-panel-flip \
    ${sysconfdir}/lcd.conf \
    ${sysconfdir}/systemd/system \
    ${datadir}/v10-logo.rgb565 \
    ${datadir}/v10-logo.xrgb8888 \
    ${datadir}/v10-panel \
"
RDEPENDS:${PN} += "systemd"

# The binaries are compiled and stripped normally; keep the recipe's own build dir.
