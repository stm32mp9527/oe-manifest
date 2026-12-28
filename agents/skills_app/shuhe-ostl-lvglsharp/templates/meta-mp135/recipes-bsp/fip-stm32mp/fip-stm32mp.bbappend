SUMMARY = "meta-mp135: per-board FIP assembly"
DESCRIPTION = "让 FIP 只按本板 DTS 组装；给 OP-TEE 的 DK 名产物补本板别名"
LICENSE = "MIT"

MP135_DTS ??= ""
MP135_ACTIVE = "${@'1' if d.getVar('MP135_DTS') else '0'}"

# 官方 disco machine conf 会把 stm32mp135f-dk 留在 SDCARD/ALL/PROGRAMMER 里，
# 这些会经 STM32MP_DT_FILES_ALL 进 FIP 组装，导致去找不存在的 DK fw-config。
# 这里只在本 recipe 内剔除（machine conf 已经全局改过一遍，这里是兜底）。
STM32MP_DT_FILES_EMMC:remove = "${@'stm32mp135f-dk' if d.getVar('MP135_ACTIVE') == '1' else ''}"
STM32MP_DT_FILES_SDCARD:remove = "${@'stm32mp135f-dk' if d.getVar('MP135_ACTIVE') == '1' else ''}"
STM32MP_DT_FILES_PROGRAMMER:remove = "${@'stm32mp135f-dk' if d.getVar('MP135_ACTIVE') == '1' else ''}"
STM32MP_DT_FILES_ALL:remove = "${@'stm32mp135f-dk' if d.getVar('MP135_ACTIVE') == '1' else ''}"

do_deploy:prepend() {
    if [ "${MP135_ACTIVE}" != "1" ]; then
        return 0
    fi

    # OP-TEE 的产物名仍是 DK 的（见 optee bbappend 的说明），FIP 按本板名找不到，
    # 这里补别名；目标已存在则跳过，绝不覆盖原生本板产物。
    dk_name="stm32mp135f-dk"
    bd_name="${MP135_DTS}"
    alias_n=0
    for f in "${RECIPE_SYSROOT}/optee/"*"${dk_name}"*; do
        [ -e "$f" ] || continue
        base="$(basename "$f")"
        alias_name="$(echo "$base" | sed "s/${dk_name}/${bd_name}/g")"
        dest="$(dirname "$f")/$alias_name"
        if [ -e "$dest" ]; then
            bbnote "FIP alias: $alias_name already exists, skip"
        else
            cp -f "$f" "$dest"
            bbnote "FIP alias: $base -> $alias_name"
        fi
        alias_n=$(expr $alias_n + 1)
    done
    if [ "$alias_n" -eq 0 ]; then
        bbnote "FIP alias: no ${dk_name} OP-TEE artifacts found (already board-named?)"
    fi
}
