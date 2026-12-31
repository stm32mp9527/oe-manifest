# MP13xSIP V10 LVGLSharp demo release record

## Current release: `v10-demo-release-20261231`

Status: **离线完整构建/镜像检查通过；V10 实板（5 寸小屏）已验证启动、仪表盘、音频、终端、视频、示波器、SDR、LVGLSharp 交互与退出返回。**
Old `v10-demo-release-20261230-rc1`（以及对应 `20261230` 包）已废弃：它带有 FIP/U-Boot DTB 与模块被 strip 的问题，请勿使用；本记录与 `release` 分支为修复后的正式版本。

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
- Kernel: `linux-stm32mp` 6.6.129; U-Boot `v2023.10-stm32mp-r3.1-rc3` (SRCREV pinned `4bcb055...`)
- TF-A: `v2.10.24-stm32mp-r3.1`; OP-TEE `4.0.0-stm32mp-r3.1` (V10 default config, pager sha256 `ab3ba773...`)
- FIP HW_CONFIG: ST `stm32mp135f-test` DTB sha256 `ea100937...` (proven U-Boot control DTB; see fixes below)
- LVGLSharp demo: `lvglsharp-demo 1.0-r0.21` (.NET 10, linux-arm R2R); dashboard `mp13-dashboard 1.0-r0.7`
- Demo modules/tool: `mp135-v10-demo` (vermagic `6.6.129`, unstripped `.symtab`); `alsa-utils` (`aplay`)
- Panel default: **5" small panel** (`v10,ltdc-rotation = <0x01>`, `v10,panel-invert-y = <0>`); 7" panel via `lcd-sync 7 && reboot`

## Final build artifact (clean incremental full-image build, `build.sh --image` RC=0)

- Package directory: `tmp-glibc/deploy/release/mp13xsip-v10-lvglsharp-release-20261231-163943/`
- Archive: `releases/v10-demo-release-20261231/mp13xsip-v10-lvglsharp-release-20261231-163943.tar.gz`
- Archive SHA256: `a0c17782c3b78af41a06e5ca7a7f2139018756fbfc1e2bc768695f7cd290b3a0`
- `build-release.log` SHA256: `480e5dc34536cafcbdeadefbd430914fb4f13119b55da65a9289ff0212718188`
- `check-image.log` SHA256: `f01d450162732ae577f94941ff5493ad7ce91baf31b48316f732af06acab492c`
- `SHA256SUMS.package` SHA256: `d2666d8d9fdb78382442b80ff54c2bed582da8d243c4984f760c1c2bc9edf3d9`
- `FlashLayout_emmc_v10-lvglsharp-release.tsv`: `0a7d536b39054954f8435bb544f13cc7a83f82ce883a0df38c4e4cdbe77c9652`
- `bootfs.ext4`: `ba4a4387a23a56f70a12970fe65d579941243ee6b882993cfe847666b745b8c4`
- `rootfs.ext4`: `94dcb4a78f98b8130e8ff74dae2f33b9fcffbd276a9f3b90530fb65a221bcf5f`
- `vendorfs.ext4`: `9d0304b0584d872bb2ec88ea2346f57c4eb26e79228394c068620a8f0f2b9a4e`
- `userfs.ext4`: `239b5e502511f8d14be32eae2361d9579f54cf94dcd8d82ffef4bd2789e3f1d4`
- `tf-a-...-optee-emmc.stm32`: `4de368a9a4273d11bc792ba450902742ce4bf25b1c6f2b88c2c8fc9c2e8e2a79`
- `tf-a-...-optee-programmer-usb.stm32`: `93fcaa69e2397ca27c7f82d32cc802ce0bb671c1390e9160dca420be26b546b2`
- `fip-...-optee-emmc.bin` (also FIP-B): `605d1b7d0e7f58dece81751109b2a7597ed982d35f1f513ca6a333fc63cfc477`
- `fip-...-optee-programmer-usb.bin`: `9745308dd132ee65295e006b418160f99d5f9ba7b139f977ccba9a7c3699a852`
- `metadata.bin`: `9e09f19235656770a70528845c2a728f6a9cc79a786fe86bbe29772caa89c901`

## Fixes validated on hardware (2026-12-31)

1. **USB flashing / normal-boot `0x74` reset loop**: root cause was U-Boot HW_CONFIG built from the kernel-derived V10 `u-boot.dts`; BL2/OP-TEE finished, then U-Boot failed and watchdog reset to `0x74` (CubeProgrammer saw ROM DFU return and looped 0x01/0x03). Fixed in `u-boot-stm32mp_%.bbappend`: V10 U-Boot/FIP uses the ST `stm32mp135f-test` control DTB (built by recipe, sha256 `ea100937...`), while kernel/TF-A/OP-TEE keep their V10 DTS. Rebuilt programmer/eMMC FIPs boot U-Boot `USB download gadget`; full TSV `0x01..0x13` flashed with CubeProgrammer CLI RC=0, no 0x01/0x03 loop.
2. **OP-TEE config**: V10 keeps default OP-TEE (`CFG_TEE_CORE_LOG_LEVEL=2`); GK fast-boot flags isolated to `GK_MP135_FASTBOOT=1`. OP-TEE pager sha256 `ab3ba773...` matches the known-good pager and logs `Primary CPU switching to normal world boot` on serial.
3. **Stripped kernel modules**: `/root/*.ko` are outside `/lib/modules`, so Yocto package stripping removed `.symtab` (`module has no symbols (stripped?)`), breaking PWM audio and ADC modules. `mp135-v10-demo.bb` now sets `INHIBIT_PACKAGE_STRIP=1` / `INHIBIT_PACKAGE_DEBUG_SPLIT=1`; `check-image.sh` verifies `.symtab` presence and vermagic.
4. **5" small-screen orientation**: default `kernel.dts` `/chosen` profile is now 5" (`v10,ltdc-rotation=<0x01>`, `v10,panel-invert-y=<0>`); panel-5/panel-7 DTBs regenerated from current DTS; `lcd-sync` resolves actual bootfs DTB from `/extlinux/extlinux.conf` (supports `stm32mp135f-mp13xsip-v10-adc.dtb` and legacy `-dmaprio.dtb`).
5. **Demo media/scripts/drivers** (from previous feedback): build-time generated legal `demo_chime.wav`, `video.wav`, `video.rgb565`; all music/video/terminal/SDR scripts; PF12/5MS/PWM-DAC modules + `adc_capture`; `alsa-utils`; `check-image.sh` validates rootfs/menu/modules/services/init/OP-TEE/TSV/dashboard references.
6. **Terminal stop hang**: `mp13-term` now terminates its PTY shell process group with SIGTERM then fallback SIGKILL; terminal/SDR units have `TimeoutStopSec=5`; dashboard resume works quickly.

## Hardware verification results (V10 board, 5" HE050NA-01F small panel)

- Full flash: CubeProgrammer CLI with `FlashLayout_emmc_v10-lvglsharp-release.tsv` completed `0x01`→`0x03`→`0x04`..`0x13` all `Start operation done successfully`, RC=0; no 0x01/0x03 loop.
- Normal boot: full serial log captured (`NOTICE: BL2... Booting BL32`, OP-TEE normal world, U-Boot test DT, `Starting kernel ...`, Linux 6.6.129, auto login); `/proc/cmdline` includes `init=/usr/bin/v10-early-init`; serial console root shell works. Warm `reboot` shows `Reset reason (0x74)` once and boots normally (0x74 is the PSCI software-reboot reason here, not a stuck loop).
- Dashboard: brightness `2`; single `/usr/bin/mp13-dashboard` + supervisor; `lvglsharp-demo.service` disabled; 800x480 screenshot upright on 5" panel.
- 01 MUSIC: `PWMDAC` card present, `aplay` plays `demo_chime.wav`, loop script starts/stops cleanly.
- 02 TERMINAL: `mp13-term` starts, LCD terminal screenshot, `systemctl stop` returns dashboard in ≤2s.
- 03 VIDEO: `mp13-video` plays generated RGB565 clip with `aplay` audio; returns dashboard.
- 04 SCOPE: PF12 module loads; scope page renders live waveform (screenshot); toggles back to dashboard.
- 05 SDR: one-shot service loads `mp135_adc_stream_5ms.ko`, `gk-sdr-radio` + `adc_capture -s 3600 /run/gk-adc.fifo` run, screenshot captured; stop restores PF12 module and dashboard.
- 06 LVGLSharp: dashboard 06 button / virtual mouse click starts service; UI shows HELLO SHUHE; SEND EVENT increments `LVGLSharp button events` and changes HELLO color/text; EXIT button logs `exit requested via UI button` and resumes dashboard.
- Evidence screenshots/logs retained in internal deliverables: `mp13xsip-v10-lvglsharp-release-20261231-163943/` plus board logs (`flash-*.log`, `boot-fixed5in-serial.log`, `fb-*.png`).
- Note: full TSV flash validation was performed with package `20261231-155400` (identical TF-A/FIP/partition layout and kernel logic); final `20261231-163943` passed `check-image.sh` and its updated rootfs/bootfs payload (panel DTBs, unstripped modules, lcd-sync, mp13-term, units) was deployed to the board and verified as above. Reflashing exact final tarball on blank eMMC is recommended before external delivery if a fresh board is available.

## Known limitations / notes

- Board serial console has no USB keyboard/mouse attached by default; menu actions were exercised through the dashboard's built-in `/tmp/mp13-ui.cmd`/keyboard event path and virtual uinput mouse (same action/input code as clicking); with a real USB mouse the same `event1` relative-pointer path is used by dashboard/LVGLSharp.
- Player does not carry third-party music/video; `pwm_mp3_loop.sh` is a compatibility wrapper around the generated demo WAV.
- `smcwd watchdog`/`stm32-cpufreq` chassis warnings in kernel log come from the ST test U-Boot control DT vs V10 kernel DT; this was also present on the known-good pairing and does not affect demo functions.
