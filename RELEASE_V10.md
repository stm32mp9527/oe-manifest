# MP13xSIP V10 LVGLSharp demo release record

## Current release: `v10-demo-release-20261231` (package `20261231-183302`)

Status: **离线完整构建/镜像检查通过；SDR 已切换为短波 5–15 MHz 版，字体/第三方/项目 GPL 许可文本已随镜像安装。V10 5 寸小屏实板的启动、仪表盘、01–03、06 LVGLSharp、2026-12-22 SCOPE/DTB 基线已在此前同基线包上验证；最终短波包 `183302` 尚未重烧实板复测（构建时板子正被并行会话占用），需在板子空闲时补做一次短波 SDR 上板/退出复测。**

当前正式包：`mp13xsip-v10-lvglsharp-release-20261231-183302`（取代同日 `163943`、中波 SDR 的 `174803` 及中间包 `182108`/`182641`；旧 `v10-demo-release-20261230-rc1` 也已废弃）。
`183302` 与 `174803` 的差异：`gk-sdr-radio` 由 2026-12-22 中波版本切换为 2026-12-24 短波 5–15 MHz 源码（移除第三方机型名 `2000OK`），并在 rootfs 安装完整许可文件/声明；DTB、SCOPE、驱动、其他演示与 LVGLSharp 保持已验证基线。

> 注意：`release` 分支后续提交 `f366bb3`（`feat(lvglsharp): replace 06 demo with 3D pixel Starry Night airplane game`）更新了 06 LVGLSharp 应用；`183302` 归档及上述实板证据对应此前的短波/许可基线，从 `release` 最新 HEAD 重新构建会包含新的 06 应用。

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
- SDR: **shortwave 5–15 MHz** 2026-12-24 source (`V10 SDR / SW 5-15 MHz`, 5 kHz raster; 5 MS/s ADC baseband folded across four 2.5 MHz Nyquist zones; 2nd-order CIC R=20 + 64-tap FIR ÷5 + 81-tap channel FIR; 48 kHz stereo audio; 32768-point search FFT across shortwave meter bands; third-party `2000OK` brand strings removed); built with `-DNO_ADC_ENTER -fno-tree-vectorize`
- SCOPE: PF12 finite waveform driver reads `shuhe,scope-channel` (ch6), supports `samples=30000`; dashboard scope code: 3-point median/64-point boxcar/AC detrend/2px/linear trigger (unchanged 2026-12-22 source)
- Panel default: **5" small panel** (`v10,ltdc-rotation=<0x01>`, `v10,panel-invert-y=<0>`); 7" via `lcd-sync 7 && reboot`; restored panel DTBs `panel-5.dtb` SHA256 `1d93a8c79ed17d4e0ee921ec6675808560d67d9d086a20ef7de677f53af26da4`, `panel-7.dtb` SHA256 `a820df60230e3470f4b3a32e84076b56eb1b0b8f1b4c9674c6e617b6394da4e1`
- License compliance files: `/opt/lvglsharp-demo/THIRD-PARTY-NOTICES.md` + `/opt/lvglsharp-demo/licenses/{NotoSansSC-OFL.txt,SixLabors-LICENSE.txt,Apache-2.0.txt,LVGLSharp-MIT.txt,LVGL-MIT.txt,dotnet-LICENSE.txt,dotnet-THIRD-PARTY-NOTICES.txt,font8x8-PUBLIC-DOMAIN.txt,GPL-2.0.txt}`; repository root `THIRD-PARTY-NOTICES.md`

## Final build artifact (incremental full-image build, `build.sh --image` RC=0, `check-image.sh` PASS)

- Package directory: `tmp-glibc/deploy/release/mp13xsip-v10-lvglsharp-release-20261231-183302/`
- Archive: `releases/v10-demo-release-20261231/mp13xsip-v10-lvglsharp-release-20261231-183302.tar.gz`
- Archive SHA256: `84177c9987ec46f93191316fde76e5d3ee4b4e7cb0e5c12b4fbcfd736f95bd19`
- `build-release-183302.log` SHA256: `5dfd4c3c6c6af4a7808c064e1cbd001ffac45068e8303bf9d8b1e0bd56a1706a`
- `check-image-183302.log` SHA256: `de3eaa99909784f4cd7ddfc80bbf5490e0a56d1093e5dd665f61a332cece0e91`
- Package `SHA256SUMS` (saved as `SHA256SUMS-183302.package`) SHA256: `293b36f00c4d88d8ac6c5b61d89299d45928fef6ba1c4bfd95b6c019f5537f38`
- `FlashLayout_emmc_v10-lvglsharp-release.tsv`: `0a7d536b39054954f8435bb544f13cc7a83f82ce883a0df38c4e4cdbe77c9652`
- `README-V10-RELEASE.md`: `340123e6a6f7246c847de03e521e49325a60015637db31319ed97fa342134fcb`
- `bootfs.ext4`: `213989d5cee868b3be7e4c9da591acbe9b409b445a2395b09741e94c2f095c22`
- `rootfs.ext4`: `9281fe53d880662bd60cdbadbf2a4c638ec985949a956e2f6ad65ec501709058`
- `vendorfs.ext4`: `6daa05882ce0ff60214d437156a5408e98c91af8ec1e008b6d933cd1dd264c2b`
- `userfs.ext4`: `710457b872bafaf76751b59b4613f9985be9768952061a29151a1eaf24de2c86`
- `tf-a-...-optee-emmc.stm32`: `4de368a9a4273d11bc792ba450902742ce4bf25b1c6f2b88c2c8fc9c2e8e2a79`
- `tf-a-...-optee-programmer-usb.stm32`: `93fcaa69e2397ca27c7f82d32cc802ce0bb671c1390e9160dca420be26b546b2`
- `fip-...-optee-emmc.bin` (also FIP-B): `605d1b7d0e7f58dece81751109b2a7597ed982d35f1f513ca6a333fc63cfc477`
- `fip-...-optee-programmer-usb.bin`: `9745308dd132ee65295e006b418160f99d5f9ba7b139f977ccba9a7c3699a852`
- `metadata.bin`: `9e09f19235656770a70528845c2a728f6a9cc79a786fe86bbe29772caa89c901`

## Fixes in this release line

1. **USB flashing / normal-boot `0x74` reset loop**: root cause was U-Boot HW_CONFIG built from the kernel-derived V10 `u-boot.dts`; BL2/OP-TEE finished, then U-Boot failed and watchdog reset to `0x74` (CubeProgrammer saw ROM DFU return and looped 0x01/0x03). Fixed in `u-boot-stm32mp_%.bbappend`: V10 U-Boot/FIP uses the ST `stm32mp135f-test` control DTB (built by recipe, sha256 `ea100937...`), while kernel/TF-A/OP-TEE keep their V10 DTS. Rebuilt programmer/eMMC FIPs boot U-Boot `USB download gadget`; full TSV `0x01..0x13` flashed with CubeProgrammer CLI RC=0, no 0x01/0x03 loop.
2. **OP-TEE config**: V10 keeps default OP-TEE (`CFG_TEE_CORE_LOG_LEVEL=2`); GK fast-boot flags isolated to `GK_MP135_FASTBOOT=1`. OP-TEE pager sha256 `ab3ba773...` matches the known-good pager and logs `Primary CPU switching to normal world boot` on serial.
3. **Stripped kernel modules**: `/root/*.ko` are outside `/lib/modules`, so Yocto package stripping removed `.symtab` (`module has no symbols (stripped?)`), breaking PWM audio and ADC modules. `mp135-v10-demo.bb` now sets `INHIBIT_PACKAGE_STRIP=1` / `INHIBIT_PACKAGE_DEBUG_SPLIT=1`; `check-image.sh` verifies `.symtab` presence and vermagic.
4. **5" small-screen orientation + panel baseline**: default `kernel.dts` `/chosen` profile is 5" (`v10,ltdc-rotation=<0x01>`, `v10,panel-invert-y=<0>`); panel-5/panel-7 DTBs are restored to the proven 2026-12-22 baseline (`1d93a8c7…` / `a820df60…`); `lcd-sync` resolves actual bootfs DTB from `/extlinux/extlinux.conf`.
5. **Demo media/scripts/drivers**: build-time generated legal `demo_chime.wav`, `video.wav`, `video.rgb565`; all music/video/terminal/SDR scripts; PF12/5MS/PWM-DAC modules + `adc_capture`; `alsa-utils`; `check-image.sh` validates rootfs/menu/modules/services/init/OP-TEE/TSV/dashboard references and that old third-party media (`juebieshu.wav`, `duanfa.mp3`) are absent.
6. **Terminal stop hang**: `mp13-term` now terminates its PTY shell process group with SIGTERM then fallback SIGKILL; `mp13-terminal.service` has `TimeoutStopSec=5`; dashboard resume works quickly. (`mp13-sdr-once.service` keeps its original definition with no extra `TimeoutStopSec`.)
7. **SDR/SCOPE hardware baseline**:
   - DTB: `kernel.dts` + `stm32mp13-test-pinctrl.dtsi` use ADC5 single-ended config — `PB1=ADC1_INP5` + `PF12=ADC1_INP6` both ANALOG via `adc1_in0_pins_a`, `adc-stream@48003000` `shuhe,channels=<5>`, `shuhe,scope-channel=<6>`, `&ethernet1` disabled (end0 unavailable), ADC1 IIO `channel@12` added, thermal 90/105 °C; bootfs default 5" profile unchanged.
   - `gk-sdr-radio`: package `174803` restored the 2026-12-22 medium-wave binary; final `183302` replaces its source with the 2026-12-24 **shortwave 5–15 MHz** version (`V10 SDR / SW 5-15 MHz`), removes all `2000OK` strings, and builds it with `-DNO_ADC_ENTER -fno-tree-vectorize` so the service script owns module switching.
   - `snd-pwm-dac.c`: supports 16000/48000 Hz and hrtimer catch-up (`hrtimer_forward`/cap), required by both SCOPE/dashboard audio and 48 kHz shortwave SDR audio.
   - `adc_capture.c`: writes directly to the FIFO in 64 KB chunks, handles SIGTERM gracefully and prints driver stats.
   - `panel-5/7.dtb` restored; dashboard 06 LVGLSharp entry and legal demo media paths kept.
   - `check-image.sh` now requires bootfs DTB `shuhe,channels=<0x05>`, `shuhe,scope-channel=<0x06>`, rootfs panel-5/7 hashes matching the 2026-12-22 baseline, and `/usr/bin/gk-sdr-radio` containing `SW 5-15 MHz` while not containing `2000OK` or old medium-wave `SPECTRUM  0.1 - 1.7 MHz`.
8. **Font/asset/third-party license audit and packaging**:
   - **Noto Sans SC Regular** (UI font, © 2014-2020 Adobe): SIL OFL 1.1; complete `NotoSansSC-OFL.txt` installed (copyright, Noto trademark note and full OFL text); Noto is a Google trademark used only to name the font.
   - **SixLabors.Fonts 2.1.3 / ImageSharp 3.1.12 / ImageSharp.Drawing 2.1.7**: transitive LVGLSharp dependencies with no direct app PackageReference; Six Labors Split License 1.0 grants Apache-2.0 for Transitive Package Dependencies; both `SixLabors-LICENSE.txt` and `Apache-2.0.txt` installed. Do not add direct SixLabors PackageReferences without re-licensing review.
   - **LVGLSharp 9.5.1** (© IoTSharp contributors, MIT) and **LVGL** (© LVGL Kft, MIT): `LVGLSharp-MIT.txt`, `LVGL-MIT.txt`.
   - **.NET 10 runtime/host/ASP.NET Core 10.0.16** (© Microsoft, MIT): `dotnet-LICENSE.txt` and Microsoft's verbatim `dotnet-THIRD-PARTY-NOTICES.txt`.
   - **font8x8_basic.h**: Daniel Hepper / Marcel Sondaar / IBM public-domain VGA fonts, Public Domain (`font8x8-PUBLIC-DOMAIN.txt`, source header retained).
   - **Project GPL-2.0 sources/modules** (including `gk_sdr_radio.c`): `GPL-2.0.txt`; corresponding source is in the manifest repo templates tree.
   - **Demo audio/video**: `demo_chime.wav`, `video.wav`, `video.rgb565` are synthesized by `gen_demo_media.py`; final rootfs has no `juebieshu.wav`, `duanfa.mp3`, external video or `2000OK` branding. Dashboard/SDR/SCOPE/terminal/video graphics and the 数核智能 boot logo are project C sources/bitmaps.
   - `lvglsharp-demo_1.0.bb` installs the notices/licenses; `check-image.sh` verifies all nine license files exist in rootfs; repository root `THIRD-PARTY-NOTICES.md` documents everything.

## Verification results (V10 board, 5" HE050NA-01F small panel)

- Build/check `20261231-183302`: `build.sh --image` RC=0, `check-image.sh` PASS (all 9 license files, shortwave SDR strings and brand-neutral check included), `sha256sum -c SHA256SUMS` inside package all OK. Rootfs dump verified `/usr/bin/gk-sdr-radio` contains `V10 SDR / SW 5-15 MHz` and no `2000OK`/medium-wave spectrum string; `GPL-2.0.txt` is 18092 bytes in rootfs.
- Board baseline verification (package `20261231-174803`, same DTB/SCOPE/LVGLSharp/drivers/other demos as final except SDR medium-wave and license files):
  - Serial console Linux boot; `/proc/cmdline` contains `init=/usr/bin/v10-early-init`; DTB update loaded cleanly; `dmesg`: `panel hardware rotation 0x1`; PF12 module probes `mp135_pf12_wave 48003000.adc-stream: ... ch6 diff=0x0, 20000 samples`; end1 comes up at `10.0.1.102/24`.
  - DTB property check on board (`od -x`): `shuhe,channels` = `0500`, `shuhe,scope-channel` = `0600`.
  - SCOPE: dashboard 04 SCOPE loads `mp135_pf12_wave` on PF12/ch6 and reads 30000-sample waveform (`dmesg`: `mp135_pf12_wave ... ch6 diff=0x0, 30000 samples`); scope source matches 2026-12-22 baseline (3-point median/64-point boxcar/AC detrend/2px/linear trigger).
  - SDR on `174803` (medium-wave 2026-12-22 build): `adc_capture -s 3600 -r 3947368 /run/gk-adc.fifo` + `/usr/bin/gk-sdr-radio`; `sdr-trace.log` showed `adc 3.95 MS/s`, `audio 15998..16155 fps`, `drops 0`, `ringmax 256`; after `kill -TERM $(pidof gk-sdr-radio)`: `sdr app exit 0`, `cleanup`, `5ms removed`, `pf12 restored`, `dashboard resumed`, PF12 re-probe `ch6 20000 samples`.
  - Dashboard/06 LVGLSharp/other demos verified in previous release pass (`flash`/boot/dashboard/MUSIC/TERMINAL/VIDEO/06 LVGLSharp SEND EVENT/EXIT); final package `check-image.sh` re-validated their files/refs.
- **Final `183302` shortwave board re-test pending**: the board was occupied by a parallel LVGLSharp session during final packaging, so `183302` was not flashed/re-tested on hardware. When board is free, expected shortwave result: UI header `V10 SDR / SW 5-15 MHz`, `sdr-trace.log` `adc ~5.0 MS/s`, `audio ~48000 fps`, `drops 0`; exit restores PF12/ch6 and dashboard; SCOPE still 30000 samples. Existing old shortwave binary/source from 2026-12-24 was the source of this switch.
- Flashing: full TSV `0x01`→`0x03`→`0x04`..`0x13` CubeProgrammer CLI flash was executed successfully on this V10 board with package `20261231-155400` (identical TF-A/FIP/bootfs partition layout and boot chain; RC=0, no 0x01/0x03 loop). Neither `174803` nor `183302` was re-flashed from blank eMMC because the BOOT switch was not moved to USB DFU; `174803` restored rootfs/bootfs files were deployed and rebooted for the baseline verification above.
- Evidence: local `/home/chao/workspace/deliverables/mp13xsip-v10-lvglsharp-release-20261231-183302/` (archive, build/check logs, package SHA256SUMS, board evidence when added) and server `releases/v10-demo-release-20261231/` (`ARTIFACTS-183302.sha256`).

## Known limitations / notes

- Final shortwave package `183302` needs the short board re-test listed above; do not claim it was flashed on V10 until that is done.
- Board serial console `root` shell is the reliable control path in this lab; network SSH on `10.0.1.102` was not answering banners during earlier tests even though ping/port 22 responded.
- Board serial console has no USB keyboard/mouse attached by default; menu actions can be exercised through the dashboard's `/tmp/mp13-ui.cmd`/keyboard event path and virtual uinput mouse; with a real USB mouse the same `event1` relative-pointer path is used by dashboard/LVGLSharp.
- Player/SDR/SCOPE do not carry third-party music, video, imagery or receiver-brand text; `pwm_mp3_loop.sh` is a compatibility wrapper around the generated demo WAV.
- `smcwd watchdog`/`stm32-cpufreq` chassis warnings in kernel log come from the ST test U-Boot control DT vs V10 kernel DT; this was also present on the known-good pairing and does not affect demo functions.
- Current image's DTB disables `&ethernet1` (end0) because PB0/PB1 are used by the ADC5 reworked input; this is required for the SDR/SCOPE baseline and matches the 2026-12-22 pre-flash image.
