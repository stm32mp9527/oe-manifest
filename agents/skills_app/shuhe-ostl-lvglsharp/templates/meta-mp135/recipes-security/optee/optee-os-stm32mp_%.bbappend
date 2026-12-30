SUMMARY = "meta-mp135: per-board OP-TEE device tree"
DESCRIPTION = "把 board-dts/<machine>/optee.dts 作为 OP-TEE 内嵌 DT，并按板设置 DRAM/PMIC"
LICENSE = "MIT"

MP135_DTS ??= ""
MP135_DTS_DIR ??= "${MACHINE}"
MP135_ACTIVE = "${@'1' if d.getVar('MP135_DTS') else '0'}"
MP135_OPTEE_DRAM_SIZE ??= ""
MP135_OPTEE_STPMIC1 ??= ""

# OP-TEE 的 conf.mk 靠文件名是否落在 flavorlist-MP13（= stm32mp135f-dk.dts）
# 推导 CFG_STM32MP13=y；换成板名会把 MP13 当 MP15 编。
# 因此 OP-TEE 这一层继续用 DK 文件名，内容是我们的板级 DTS。
MP135_OPTEE_DTS_NAME = "stm32mp135f-dk.dts"

# ST 的 external-dt 机制会先在这个目录找 DTS（缺了会直接 error）。
# 路径与 work-shared 一致：tmp-glibc/work-shared/<machine>/external-dt/stm32mp1/optee
MP135_OPTEE_EXT_DTS = "${TMPDIR}/work-shared/${MACHINE}/external-dt/stm32mp1/optee"

# 只在本 recipe 内把设备树名改回 DK（machine conf 里的全局值是板名，
# 给 TF-A / U-Boot / FIP 用；OP-TEE 必须用 DK 名）。
STM32MP_DT_FILES_EMMC = "stm32mp135f-dk"
STM32MP_DT_FILES_PROGRAMMER = "stm32mp135f-dk"

FILESEXTRAPATHS:prepend := "${MP135_LAYERDIR}/recipes-bsp/board-dts:"

SRC_URI += "${@'' if d.getVar('MP135_ACTIVE') != '1' else 'file://%s/optee.dts' % d.getVar('MP135_DTS_DIR')}"

# 256MB 板的 TZDRAM 起始地址 = 0xC0000000 + 0x10000000 - 0x02000000 = 0xCE000000。
# 只改 CFG_DRAM_SIZE 而不换内嵌 DT 会被 OP-TEE 的自校验直接拒绝，故两个一起做。
EXTRA_OEMAKE += "${@'CFG_DRAM_SIZE=' + d.getVar('MP135_OPTEE_DRAM_SIZE') if d.getVar('MP135_ACTIVE') == '1' and d.getVar('MP135_OPTEE_DRAM_SIZE') else ''}"
EXTRA_OEMAKE += "${@'CFG_STPMIC1=' + d.getVar('MP135_OPTEE_STPMIC1') if d.getVar('MP135_ACTIVE') == '1' and d.getVar('MP135_OPTEE_STPMIC1') else ''}"

do_configure:prepend() {
    if [ "${MP135_ACTIVE}" != "1" ]; then
        return 0
    fi

    # 1) 源码树：内容换成板级 DTS（文件名仍是 DK，保证 flavorlist 判定 MP13）
    install -m 0644 "${WORKDIR}/${MP135_DTS_DIR}/optee.dts" "${S}/core/arch/arm/dts/${MP135_OPTEE_DTS_NAME}"

    # 2) external-dt 目录：ST 的 conf.mk 会先在这里找 DTS
    install -d "${MP135_OPTEE_EXT_DTS}"
    install -m 0644 "${WORKDIR}/${MP135_DTS_DIR}/optee.dts" "${MP135_OPTEE_EXT_DTS}/${MP135_OPTEE_DTS_NAME}"
}

# GK fast boot: no OP-TEE serial logs / no provisioning. Keep V10 at the
# default OP-TEE configuration: the stripped/provisioning-off build was
# reproduced on V10 as BL32 hang (0x74 reset loop) and programmer USB
# 0x01/0x03 retry loop; the default build matches the known-good FIP pager.
EXTRA_OEMAKE += "${@'CFG_TEE_CORE_LOG_LEVEL=0 CFG_STM32MP_PROVISIONING=n' if d.getVar('GK_MP135_FASTBOOT') == '1' else ''}"
