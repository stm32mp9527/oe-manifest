# MP13xSIP V10 LVGLSharp demo release record

## Current release: `v10-demo-release-20261231`

Status: **离线完整构建/镜像检查通过；V10 5 寸小屏实板已验证启动、仪表盘、音频、终端、视频、SDR/SCOPE（2026-12-22 烧录前基线恢复）、LVGLSharp 交互与退出返回。**
本记录对应修复后的 `20261231-174803` 包（取代同日的 `20261231-163943`，后者未恢复 SDR/SCOPE 基线，请勿再使用）。
旧 `v10-demo-release-20261230-rc1` 已废弃：它带有 FIP/U-Boot DTB 与模块被 strip 的问题。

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
- LVGLSharp demo: `lvglsharp-demo 1.0-r0.21` (.NET 10, linux-arm R2R); dashboard `mp13-dashboard 1.0-r0.7` (06 LVGLSharp entry preserved; SCOPE code is the 2026-12-22 baseline source)
- Demo modules/tool: `mp135-v10-demo` (vermagic `6.6.129`, unstripped `.symtab`); `alsa-utils` (`aplay`)
- ADC/SDR/SCOPE hardware baseline: **ADC5 single-ended reworked V10** — `PB1=ADC1_INP5` (SDR channel 5), `PF12=ADC1_INP6` (SCOPE channel 6); `adc-stream@48003000` uses `shuhe,channels=<5>`, `shuhe,scope-channel=<6>`; `&ethernet1` (end0) disabled, `end1=10.0.1.102/24` works; thermal passive 90 °C/critical 105 °C
- SDR: 2026-12-22 optimized source (ADC 3.947 MS/s SMP=1, 2nd-order CIC R=16 + 64-tap FIR ÷5 + 81-tap channel FIR, 16 kHz stereo, 256-point spectral subtraction, 0.5 s ALSA/1 MB pipe/4 s ring, 4th-order CIC R=6 + 16K FFT search, full-channel CNR); built with `-DNO_ADC_ENTER -fno-tree-vectorize`
- SCOPE: PF12 finite waveform driver reads `shuhe,scope-channel` (ch6), supports `samples=30000`; dashboard scope code: 3-point median/64-point boxcar/AC detrend/2px/linear trigger (unchanged 2026-12-22 source)
- Panel default: **5" small panel** (`v10,ltdc-rotation=<0x01>`, `v10,panel-invert-y=<0>`); 7" via `lcd-sync 7 && reboot`; restored panel DTBs `panel-5.dtb` SHA256 `1d93a8c79ed17d4e0ee921ec6675808560d67d9d086a20ef7de677f53af26da4`, `panel-7.dtb` SHA256 `a820df60230e3470f4b3a32e84076b56eb1b0b8f1b4c9674c6e617b6394da4e1`

## Final build artifact (incremental full-image build, `build.sh --image` RC=0, `check-image.sh` PASS)

- Package directory: `tmp-glibc/deploy/release/mp13xsip-v10-lvglsharp-release-20261231-174803/`
- Archive: `releases/v10-demo-release-20261231/mp13xsip-v10-lvglsharp-release-20261231-174803.tar.gz`
- Archive SHA256: `1e475e4a92c6688083ea5feb3b8368e220745de1ff8299b1dde4b044e6c25612`
- `build-release.log` SHA256: `1f7674140d47e3022c1726cb140d6ab611f54fd371e8285435f8a8c9b83f1e21`
- `check-image.log` SHA256: `bbea1985fc86b2b1b99bbbd5d574e87db49b04fa7dfd7571c48f61586c065744`
- `SHA256SUMS.package` (release `SHA256SUMS`) SHA256: `2f13745702353216b6c1c5e1b4879758a171abae5bdd93e122e3b50a32e8bdb5`
- `FlashLayout_emmc_v10-lvglsharp-release.tsv`: `0a7d536b39054954f8435bb544f13cc7a83f82ce883a0df38c4e4cdbe77c9652`
- `bootfs.ext4`: `a1ec48b94db8cecdedadbb82ec6ebbf6462b9d5e790471bd46ae10afb41528d3`
- `rootfs.ext4`: `5c5899dd61caa9e04a2b721291cf076157f40fcd99f3aa72212c253a7797a87d`
- `vendorfs.ext4`: `c8c2e85ed8479b07b3c9b6e3d14b90162dde46bf172200eee0a1543d3d244b7c`
- `userfs.ext4`: `52098cc03e4e5d0ee458c6bf82c91c066f9d04cf72f28af621145c02cf25f7da`
- `tf-a-...-optee-emmc.stm32`: `4de368a9a4273d11bc792ba450902742ce4bf25b1c6f2b88c2c8fc9c2e8e2a79`
- `tf-a-...-optee-programmer-usb.stm32`: `93fcaa69e2397ca27c7f82d32cc802ce0bb671c1390e9160dca420be26b546b2`
- `fip-...-optee-emmc.bin` (also FIP-B): `605d1b7d0e7f58dece81751109b2a7597ed982d35f1f513ca6a333fc63cfc477`
- `fip-...-optee-programmer-usb.bin`: `9745308dd132ee65295e006b418160f99d5f9ba7b139f977ccba9a7c3699a852`
- `metadata.bin`: `9e09f19235656770a70528845c2a728f6a9cc79a786fe86bbe29772caa89c901`

## Fixes validated on hardware (2026-12-31)

1. **USB flashing / normal-boot `0x74` reset loop**: root cause was U-Boot HW_CONFIG built from the kernel-derived V10 `u-boot.dts`; BL2/OP-TEE finished, then U-Boot failed and watchdog reset to `0x74` (CubeProgrammer saw ROM DFU return and looped 0x01/0x03). Fixed in `u-boot-stm32mp_%.bbappend`: V10 U-Boot/FIP uses the ST `stm32mp135f-test` control DTB (built by recipe, sha256 `ea100937...`), while kernel/TF-A/OP-TEE keep their V10 DTS. Rebuilt programmer/eMMC FIPs boot U-Boot `USB download gadget`; full TSV `0x01..0x13` flashed with CubeProgrammer CLI RC=0, no 0x01/0x03 loop.
2. **OP-TEE config**: V10 keeps default OP-TEE (`CFG_TEE_CORE_LOG_LEVEL=2`); GK fast-boot flags isolated to `GK_MP135_FASTBOOT=1`. OP-TEE pager sha256 `ab3ba773...` matches the known-good pager and logs `Primary CPU switching to normal world boot` on serial.
3. **Stripped kernel modules**: `/root/*.ko` are outside `/lib/modules`, so Yocto package stripping removed `.symtab` (`module has no symbols (stripped?)`), breaking PWM audio and ADC modules. `mp135-v10-demo.bb` now sets `INHIBIT_PACKAGE_STRIP=1` / `INHIBIT_PACKAGE_DEBUG_SPLIT=1`; `check-image.sh` verifies `.symtab` presence and vermagic.
4. **5" small-screen orientation + panel baseline**: default `kernel.dts` `/chosen` profile is 5" (`v10,ltdc-rotation=<0x01>`, `v10,panel-invert-y=<0>`); panel-5/panel-7 DTBs are restored to the proven 2026-12-22 baseline (`1d93a8c7…` / `a820df60…`); `lcd-sync` resolves actual bootfs DTB from `/extlinux/extlinux.conf` (supports `stm32mp135f-mp13xsip-v10-adc.dtb` and legacy `-dmaprio.dtb`).
5. **Demo media/scripts/drivers**: build-time generated legal `demo_chime.wav`, `video.wav`, `video.rgb565`; all music/video/terminal/SDR scripts; PF12/5MS/PWM-DAC modules + `adc_capture`; `alsa-utils`; `check-image.sh` validates rootfs/menu/modules/services/init/OP-TEE/TSV/dashboard references.
6. **Terminal stop hang**: `mp13-term` now terminates its PTY shell process group with SIGTERM then fallback SIGKILL; `mp13-terminal.service` has `TimeoutStopSec=5`; dashboard resume works quickly. (`mp13-sdr-once.service` was returned to its original definition with no extra `TimeoutStopSec`.)
7. **SDR/SCOPE restored to pre-flash 2026-12-22 baseline** (root cause of user-reported regression after flashing the new image):
   - DTB: `kernel.dts` + `stm32mp13-test-pinctrl.dtsi` restored to ADC5 single-ended config — `PB1=ADC1_INP5` + `PF12=ADC1_INP6` both ANALOG via `adc1_in0_pins_a`, `adc-stream@48003000` `shuhe,channels=<5>`, `shuhe,scope-channel=<6>`, `&ethernet1` disabled (end0 unavailable), ADC1 IIO `channel@12` added, thermal 90/105 °C; bootfs default 5" profile unchanged.
   - `gk-sdr-radio`: restored source byte-for-byte equivalent to the proven 2026-12-22 `039f2337…` binary (verified `.text` identical under local host compile); installed binary built by `lcd-fix.bb` with `-DNO_ADC_ENTER -fno-tree-vectorize` so the service script owns module switching and NEON/VFPv4 codegen matches the proven image.
   - `snd-pwm-dac.c`: restored 2026-12-22 version supporting 16000/48000 Hz and hrtimer catch-up (`hrtimer_forward`/cap), fixing SDR 16 kHz audio.
   - `adc_capture.c`: restored 2026-12-22 version that writes directly to the FIFO in 64 KB chunks, handles SIGTERM gracefully and prints driver stats.
   - `mp135_adc_stream.c` / `mp135_pf12_wave.c` already matched the proven source; `mp135-sdr-once.service` extra `TimeoutStopSec=5` removed; `panel-5/7.dtb` restored; dashboard 06 LVGLSharp entry and legal demo media paths kept.
   - `check-image.sh` now additionally requires bootfs DTB `shuhe,channels=<0x05>`, `shuhe,scope-channel=<0x06>` and rootfs panel-5/7 hashes matching the 2026-12-22 baseline.

## Hardware verification results (V10 board, 5" HE050NA-01F small panel)

- Build/check: `bitbake shuhe-test-image-core` + `package-release.sh` + new `check-image.sh` RC=0 for `20261231-174803`; `sha256sum -c SHA256SUMS` inside package all OK.
- Flashing: full TSV `0x01`→`0x03`→`0x04`..`0x13` CubeProgrammer CLI flash was executed successfully on this V10 board with package `20261231-155400` (identical TF-A/FIP/bootfs partition layout and boot chain; RC=0, no 0x01/0x03 loop). The exact `174803` tarball was not re-flashed from blank eMMC because the board BOOT switch was not moved to USB DFU during this fix; its restored rootfs files and bootfs DTB (`996d98c6…`, semantically equal to old DTB config) were installed on the board and the board was rebooted to verify.
- Normal boot with restored DTB: serial console shows Linux boot, `/proc/cmdline` contains `init=/usr/bin/v10-early-init`; DTB update loaded (no kernel errors); `dmesg`: `panel hardware rotation 0x1`; PF12 module probe logs `mp135_pf12_wave 48003000.adc-stream: ... ch6 diff=0x0, 20000 samples`; end1 comes up at `10.0.1.102/24`.
- SDR (`systemctl start mp13-sdr-once.service`): `adc_capture -s 3600 -r 3947368 /run/gk-adc.fifo` + `/usr/bin/gk-sdr-radio` run; `sdr-trace.log` steady-state lines: `adc 3.95 MS/s`, `audio 15998..16155 fps`, `drops 0`, `ringmax 256`; `dmesg` shows `mp135-adc-stream 48003000...: fs=5000000 Hz` and `PWM DAC registered`; search logs show 4th-order CIC 16K scan candidates/no false lock; no overrun/gap. After `kill -TERM $(pidof gk-sdr-radio)`: `sdr app exit 0`, `cleanup`, `5ms removed`, `pf12 restored`, `dashboard resumed`; `dmesg` shows PF12 re-probe `ch6 20000 samples`; `mp13-dashboard` resumed.
- SCOPE: dashboard 04 SCOPE loads `mp135_pf12_wave` on PF12/ch6 and reads 30000-sample waveform (`dmesg`: `mp135_pf12_wave ... ch6 diff=0x0, 30000 samples`); dashboard process active on `/dev/fb0`; scope source verified identical to 2026-12-22 baseline (3-point median/64-point boxcar/AC detrend/2px/linear trigger).
- DTB property check on board (`od -x` little-endian): `shuhe,channels` = `0500`, `shuhe,scope-channel` = `0600`.
- Dashboard/06 LVGLSharp/other demos: verified in the previous release pass (`flash`/boot/dashboard/MUSIC/TERMINAL/VIDEO/06 LVGLSharp SEND EVENT/EXIT); restored files do not modify those paths; current build's `check-image.sh` re-validated them.
- Evidence: local `deliverables/mp13xsip-v10-lvglsharp-release-20261231-174803/` (logs/build evidence) and existing board evidence directory; serial transcripts captured during restore tests (`boot-restored.log` and console outputs).

## Known limitations / notes

- Board serial console `root` shell is the reliable control path in this lab; network SSH on `10.0.1.102` was not answering banners during this session even though ping/port 22 responded. Use serial or fix dropbear/board net if SSH needed.
- Board serial console has no USB keyboard/mouse attached by default; menu actions can be exercised through the dashboard's `/tmp/mp13-ui.cmd`/keyboard event path and virtual uinput mouse; with a real USB mouse the same `event1` relative-pointer path is used by dashboard/LVGLSharp.
- Player does not carry third-party music/video; `pwm_mp3_loop.sh` is a compatibility wrapper around the generated demo WAV.
- `smcwd watchdog`/`stm32-cpufreq` chassis warnings in kernel log come from the ST test U-Boot control DT vs V10 kernel DT; this was also present on the known-good pairing and does not affect demo functions.
- Current image's DTB disables `&ethernet1` (end0) because PB0/PB1 are used by the ADC5 reworked input; this is required for the restored SDR/SCOPE baseline and matches the 2026-12-22 pre-flash image.
