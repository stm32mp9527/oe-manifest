SUMMARY = "LCD orientation and scaling fix binaries"
LICENSE = "CLOSED"
SRC_URI = "file://dashboard-auto.c file://dashboard-auto-base.c file://gk_sdr_radio.c file://gk_sdr_dashboard_lcd.c file://font8x8_basic.h file://logo_bits.h file://mp135_adc_stream_uapi.h file://mp13_term.c file://mp13-logo.c file://mp13-video.c file://v10-bootanim.c file://v10-uboot-bootdelay0.c"
S = "${WORKDIR}"
do_compile() {
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -o mp13-ui ${WORKDIR}/dashboard-auto.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -o mp13-base ${WORKDIR}/dashboard-auto-base.c -I${WORKDIR} -lm
    # 2026-12-22 SDR baseline: the service script owns the ADC module switch,
    # so the installed binary must be built with NO_ADC_ENTER.  Keep the same
    # NEON/VFPv4 codegen as the proven V10 binary (disable auto-vectorization).
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DNO_ADC_ENTER -fno-tree-vectorize -o gk-sdr-radio ${WORKDIR}/gk_sdr_radio.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -o gk-sdr-dashboard ${WORKDIR}/gk_sdr_dashboard_lcd.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=0 -o mp13-ui-nof ${WORKDIR}/dashboard-auto.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=0 -o mp13-base-nof ${WORKDIR}/dashboard-auto-base.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=0 -o gk-sdr-radio-nof ${WORKDIR}/gk_sdr_radio.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=0 -o gk-sdr-dashboard-nof ${WORKDIR}/gk_sdr_dashboard_lcd.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=1 -DNO_LCD_TERMINAL -o mp13-ui-noterm ${WORKDIR}/dashboard-auto.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=1 -DNO_ADC_ENTER -o gk-sdr-radio-noenter ${WORKDIR}/gk_sdr_radio.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=0 -DNO_ADC_ENTER -o gk-sdr-radio-noenter0 ${WORKDIR}/gk_sdr_radio.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=1 -DNO_LCD_TERMINAL -o mp13-ui-hint ${WORKDIR}/dashboard-auto.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=1 -DSDR_VIA_SERVICE -o mp13-ui-sdrservice ${WORKDIR}/dashboard-auto.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=0 -DSDR_VIA_SERVICE -o mp13-ui-sdrservice0 ${WORKDIR}/dashboard-auto.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=0 -DSDR_VIA_SERVICE -DDASH_SAFE_COLLECT -o mp13-ui-dashsafe ${WORKDIR}/dashboard-auto.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=1 -o mp13-term ${WORKDIR}/mp13_term.c -I${WORKDIR} -lutil
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -DFLIP_X=0 -o mp13-term0 ${WORKDIR}/mp13_term.c -I${WORKDIR} -lutil
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -o mp13-logo ${WORKDIR}/mp13-logo.c
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -o mp13-video ${WORKDIR}/mp13-video.c
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -o v10-bootanim ${WORKDIR}/v10-bootanim.c -I${WORKDIR} -lm
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -o v10-uboot-bootdelay0 ${WORKDIR}/v10-uboot-bootdelay0.c
}

do_install() {
    install -d ${D}${bindir}
    install -m 0755 ${B}/v10-bootanim ${D}${bindir}/v10-bootanim
    install -m 0755 ${B}/mp13-term ${D}${bindir}/mp13-term
    install -m 0755 ${B}/mp13-logo ${D}${bindir}/mp13-logo
    install -m 0755 ${B}/v10-uboot-bootdelay0 ${D}${bindir}/v10-uboot-bootdelay0
    install -m 0755 ${B}/gk-sdr-radio ${D}${bindir}/gk-sdr-radio
    install -m 0755 ${B}/mp13-video ${D}${bindir}/mp13-video
}

FILES:${PN} += " \
    ${bindir}/v10-bootanim \
    ${bindir}/mp13-term \
    ${bindir}/mp13-logo \
    ${bindir}/v10-uboot-bootdelay0 \
    ${bindir}/gk-sdr-radio \
    ${bindir}/mp13-video \
"
