# MP13xSIP V10 LVGLSharp demo release record

## Current candidate: `v10-demo-release-20261230-rc1`

Status: **离线构建与镜像检查通过；实板空白 eMMC 烧录/启动/菜单验收待完成**
（2026-12-30 板卡 10.10.2.230 从开发机和构建服务器均不可达，ping 100% 丢包）。

> `release` 分支只接受完成实板验收的提交；本记录对应首个 release 候选，确认通过
> 下方实板验收清单后再打正式 `v10-demo-release-YYYYMMDD` 标签并更新本记录。
> 当前 `release`/`shuhe-dev`/`develop` 的清单已固定下列子仓库版本，可立即用于复测。

## Locked manifest (`release.xml` / `release` 分支 `default.xml`)

| 项目 | Revision |
|---|---|
| bitbake | `b2404004135b669f8258c85c7b5aed4570a805c7` |
| meta-openembedded | `5124ac4a658899158f4a7a2ddf1d2ca931ec7d0e` |
| meta-st-openstlinux | `b10fdb86c288b2aaeb316e9acc8032377107b5a6` |
| meta-st-stm32mp | `da3777a9451c5b64e85ae56f728c8a38a41cdccc` |
| meta-st-stm32mp-addons | `ad667afe266eb1ca706bf92ea6d99cc9ec74d662` |
| meta-st-scripts | `8826802b453ef2ead61b07c7bc5ab525a405df04` |
| openembedded-core | `52380df998b3a8fe6a091f8547434a3231320a8e` |

Board layer `meta-mp135` and `meta-lvglsharp` are materialized from this manifest repo's
`agents/skills_app/shuhe-ostl-lvglsharp/templates/` by `install-layer.sh`.

## Key component versions

- Target: `MACHINE=mp13xsip-v10-adc`, `IMAGE=shuhe-test-image-core`
- Kernel: `linux-stm32mp` 6.6.129
- TF-A: `v2.10.24-stm32mp-r3.1`
- OP-TEE: `4.0.0-stm32mp-r3.1` (default V10 config: `CFG_TEE_CORE_LOG_LEVEL=2`; GK fast-boot flags only when `GK_MP135_FASTBOOT=1`)
- U-Boot: `v2023.10-stm32mp-r3.1`
- LVGLSharp demo package: `lvglsharp-demo 1.0-r0.21` (.NET 10, linux-arm R2R)
- Dashboard: `mp13-dashboard 1.0-r0.7`
- Demo modules/tool: `mp135-v10-demo` (vermagic `6.6.129`) + `alsa-utils` (`aplay`)

## Build artifact (2026-12-30 12:17:29 local build machine)

- Package directory: `tmp-glibc/deploy/release/mp13xsip-v10-lvglsharp-release-20261230-121729/`
- Archive: `releases/mp13xsip-v10-lvglsharp-release-20261230-rc1/mp13xsip-v10-lvglsharp-release-20261230-121729.tar.gz`
- Archive SHA256: `4ed101d819693b166c7ed32baa4bad6efa1d2a9ebb0e2b8335e234e1dc3624f9`
- Build log SHA256: `8dbe2035a80ec4be52b793da135c6a60737c0e7ebcc24c40f75753e836ad6572`
- `check-image.sh` log SHA256: `fe2a40da81602954b8e710d34de760d7856c52ab6b851d33ba3a2e7d05a1f2de`
- Package `SHA256SUMS` file SHA256: `24c1d9c259fa91df5c7f796b74b150f54f08048ee245df57d4f2a4ebfc9cf9ac`
- `FlashLayout_emmc_v10-lvglsharp-release.tsv`: `0a7d536b39054954f8435bb544f13cc7a83f82ce883a0df38c4e4cdbe77c9652`
- `bootfs.ext4`: `a03236841ac55380d5f8742e821fa226b07dc770497f0a788a1d49f3677a5e88`
- `rootfs.ext4`: `31587346aa71b06f39fdba5beff3f5af194e8651b1efc33a6450b2fa48909792`
- `vendorfs.ext4`: `c6eabf1f0552a1d662efe379fba47ff284b6fc9a85ef4e78b6786989c3685b88`
- `userfs.ext4`: `5b0c79bd3fb7478db09ae6419b05e18ea276d0592e8a69521e72c6b5f3846a59`
- `tf-a-...-optee-emmc.stm32`: `4de368a9a4273d11bc792ba450902742ce4bf25b1c6f2b88c2c8fc9c2e8e2a79`
- `tf-a-...-optee-programmer-usb.stm32`: `93fcaa69e2397ca27c7f82d32cc802ce0bb671c1390e9160dca420be26b546b2`
- `fip-...-optee-emmc.bin` (also FIP-B): `3cc51a154999eb8b41de543fa0c11adc933cdf0d8589d2d9072ce2a3ba1f7ed5`
- `fip-...-optee-programmer-usb.bin`: `7584ec264cd8985136728e168c79f9699ac1675dcc9417a6c107804761c46f69`
- `metadata.bin`: `9e09f19235656770a70528845c2a728f6a9cc79a786fe86bbe29772caa89c901`
- OP-TEE pager inside all three FIPs (unpacked `tos_extra1`): `ab3ba773c575c1503a184513333ccd0f0c894d0c217e8067da89d7f3a66da5d6`, 586840 bytes — byte-identical to the previously known-good FIP pager.

## What was verified offline (`check-image.sh` -> `IMAGE_CHECK_PASS`)

- rootfs contains all menu dependencies: early-init/dashboard helpers, `aplay`, LVGLSharp app/font/service,
  terminal/SDR scripts, music/video scripts, build-time-generated `demo_chime.wav` (48 kHz/16-bit/stereo),
  `video.rgb565` (3 s 800x480 RGB565), `video.wav`, `mp135_pf12_wave_smp.ko`,
  `mp135_adc_stream_5ms.ko`, `adc_capture`, `snd-pwm-dac.ko`; no `juebieshu.wav` / `dotnet-demo*`.
- All demo modules report `vermagic=6.6.129` matching the image kernel.
- Dashboard binary contains `06  LVGLSharp`, no `juebieshu` reference, and all `/root`/`/usr/bin`/`/opt/lvglsharp-demo` paths it references exist in rootfs.
- systemd defaults: `mp135-pf12-adc.service` in `basic.target.wants`; `mp13-dashboard.service` and `lvglsharp-demo.service` not default-enabled; `time-sync.timer` enabled.
- bootfs `extlinux.conf`: `init=/usr/bin/v10-early-init` (no `gk-early-init`); DTB present.
- All FIPs contain default OP-TEE config (`OP-TEE version` string present); TSV references all exist and are non-empty.
- Self-contained TSV: 0x01/0x03 use this build's V10 USB programmer TF-A/FIP; 0x04/0x05 TF-A; 0x06/0x07 metadata; 0x08/0x09 FIP-A/B; 0x10..0x13 images; no old borrowed boot files.

## Root-cause notes for the three reported issues

1. Missing demo dependencies: sources existed under `meta-mp135/recipes-kernel/mp135-v10-demo/files/` but had no recipe;
   media/scripts were not installed by `v10-demo-assets`; `alsa-utils` was not in the V10 image. Fixed by adding
   `mp135-v10-demo.bb`, installing scripts, generating legally redistributable media at build time, adding `alsa-utils`,
   and wiring `check-image.sh` into `build.sh --image`.
2. CubeProgrammer 0x01/0x03 loop + 3. normal boot 0x74 / `Booting BL32` reset: shared root cause — the V10 OP-TEE
   inherited GK's unconditional `CFG_TEE_CORE_LOG_LEVEL=0 CFG_STM32MP_PROVISIONING=n`; the resulting pager (554064 bytes,
   no log strings) differs from the known-good pager (586840 bytes). Flags are now gated on `GK_MP135_FASTBOOT=1`;
   rebuilt V10 pager is byte-identical to the known-good one and present in both programmer and eMMC FIPs.
   **This hypothesis is strongly supported by binary comparison but still requires board confirmation.**

## Pending hardware acceptance checklist (must pass before final tag)

- [ ] From a clean workspace using `repo init -b release` and `REPRODUCE_V10_LVGLSHARP.md`, full `./build.sh --image` succeeds from fresh build dir (no borrowed sstate/tmp).
- [x] Automatic final image/menu/module/service/OP-TEE/TSV checks pass (`check-image.sh`).
- [ ] Flash blank eMMC using only this release's TSV; 0x01/0x03 does not loop; full 0x01..0x13 completes.
- [ ] Multiple cold boots and warm resets show no `Reset reason (0x74)` loop; full serial log saved; LCD enters dashboard.
- [ ] Verify 01 MUSIC, 02 TERMINAL, 03 VIDEO, 04 SCOPE, 05 SDR, 06 LVGLSharp interaction and return to dashboard.
- [ ] Independent developer reproduces in another clean environment.
- [ ] Save serial/CubeProgrammer logs and board results here; then tag final `v10-demo-release-YYYYMMDD`.

## Known limitations

- Hardware validation pending due to unreachable board; no real-board result is claimed for this build.
- Clean-workspace build from scratch has not been rerun after these fixes (this artifact was built incrementally in the existing V10 build dir after refreshing layers).
- `pwm_mp3_loop.sh` is a compatibility wrapper that plays the redistributable WAV (`demo_chime.wav`); no MP3 decoder/media is shipped.
