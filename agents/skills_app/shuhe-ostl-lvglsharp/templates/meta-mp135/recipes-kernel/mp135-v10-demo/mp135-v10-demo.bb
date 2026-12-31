SUMMARY = "MP135 V10 demo kernel modules and ADC capture tool"
DESCRIPTION = "Out-of-tree ADC stream/scope/PWM-DAC kernel modules matched to the build kernel, plus the adc_capture user tool."
LICENSE = "CLOSED"

SRC_URI = " \
    file://mp135_adc_stream.c \
    file://mp135_adc_math.h \
    file://mp135_adc_stream_uapi.h \
    file://mp135_pf12_wave.c \
    file://snd-pwm-dac.c \
    file://adc_capture.c \
"
S = "${WORKDIR}"
B = "${WORKDIR}/build"

inherit module

# Modules live in /root (not /lib/modules), so Yocto package stripping would
# remove .symtab and the kernel rejects them with "module has no symbols
# (stripped?)". Keep the .ko files untouched.
INHIBIT_PACKAGE_STRIP = "1"
INHIBIT_PACKAGE_DEBUG_SPLIT = "1"

do_compile() {
    mkdir -p ${B}
    cp ${S}/mp135_adc_stream.c ${S}/mp135_adc_math.h ${S}/mp135_adc_stream_uapi.h \
       ${S}/mp135_pf12_wave.c ${S}/snd-pwm-dac.c ${B}/
    printf 'obj-m := mp135_adc_stream.o mp135_pf12_wave.o snd-pwm-dac.o\n' > ${B}/Makefile
    ${CC} ${CFLAGS} ${LDFLAGS} -O2 -o ${B}/adc_capture ${S}/adc_capture.c -I${S}
    unset CFLAGS CPPFLAGS CXXFLAGS LDFLAGS
    oe_runmake -C ${STAGING_KERNEL_DIR} M=${B} O=${STAGING_KERNEL_BUILDDIR} \
        ARCH=arm CROSS_COMPILE=${TARGET_PREFIX} \
        CC="${KERNEL_CC}" LD="${KERNEL_LD}" AR="${KERNEL_AR}" \
        OBJCOPY="${KERNEL_OBJCOPY}" STRIP="${KERNEL_STRIP}" modules
}

do_install() {
    install -d ${D}/root/adc
    install -m 0644 ${B}/mp135_pf12_wave.ko ${D}/root/mp135_pf12_wave_smp.ko
    install -m 0644 ${B}/mp135_adc_stream.ko ${D}/root/adc/mp135_adc_stream_5ms.ko
    install -m 0644 ${B}/snd-pwm-dac.ko ${D}/root/snd-pwm-dac.ko
    install -m 0755 ${B}/adc_capture ${D}/root/adc/adc_capture
}

FILES:${PN} += " \
    /root/mp135_pf12_wave_smp.ko \
    /root/adc/mp135_adc_stream_5ms.ko \
    /root/adc/adc_capture \
    /root/snd-pwm-dac.ko \
"
