# V10 demo runtime scripts/assets

Source of truth for files installed into the V10 demo rootfs images.

Runtime scripts:
- `files/root/mp13-sdr-once.sh`: one-shot SDR service wrapper (PF12 / 5 MS/s).
  Restores PF12 finite-capture + dashboard on exit.
- `files/root/adc/use-5ms.sh`: `adc_capture -c 6` (PF12/INP6).
- `files/root/pwm-dac-load.sh`: load `snd-pwm-dac.ko`, brief card wait.
- `files/root/pwm_wav_loop.sh` / `pwm_wav_loop_stop.sh`: loop/stop the redistributable
  demo WAV (`/root/demo_chime.wav`, 48kHz/16-bit/stereo) through the PWM DAC ALSA card.
- `files/root/pwm_mp3_loop.sh` (legacy compatibility name, loops the demo WAV) /
  `pwm_mp3_loop_stop.sh` (stops legacy loops/mpg123).
- `files/root/mp13-video-play.sh`: plays `/root/video.rgb565` (generated 3 s 800x480
  RGB565 geometric clip) with `/root/video.wav` via `/usr/bin/mp13-video`.
- `files/gen_demo_media.py`: build-time generator for the legally redistributable
  `/root/demo_chime.wav`, `/root/video.wav`, `/root/video.rgb565`; no third-party
  music/video (`juebieshu.wav`, `duanfa.mp3`, 188MB video) is shipped.
- `mp135-v10-demo.bb` (sibling recipe): compiles PF12/5MS/PWM-DAC kernel modules
  against the current kernel plus `/root/adc/adc_capture`; `alsa-utils` supplies `aplay`.

Orientation + fast boot (2026-12-18, panel profile 2026-12-19):
- `files/usr/bin/v10-early-init`: kernel `init=` helper. Mounts proc/sys/dev,
  loads the display stack, launches `v10-bootanim` in the background while
  systemd boots, then execs `/lib/systemd/systemd` immediately (no idle wait).
  Panel orientation is read from kernel DTB `/chosen` properties
  `v10,panel-flip-x/y` + `v10,panel-invert-x/y`; early-init writes the unified
  `/etc/v10-panel-flip` (`FLIP_*`, `INVERT_*`, `GK_*` lines) and exports `GK_*`
  for bootanim/dashboard-run. Older DTBs without these properties fall back to
  the existing `/etc/v10-panel-flip`. After `fb0` is ready it writes backlight
  brightness=2/10 (PWM table 22/255 ≈ 8.6%; kernel DTB default 0 prevents boot
  flash and keeps 5V 1A supply margin). It also runs the dashboard supervisor
  in a forked child (same /dev/v10-dashboard.* protocol) so the 337 KB
  `v10-dashboard-run` binary is not cold-loaded on the boot path; the external
  binary is kept as fallback/compatibility.
  `v10-bootanim` uses 6 VSYNC frames + 5 ms hold (fast logo, 5" panel measured
  logo-done 0.69 s, dashboard-ready 0.74 s). `mp13-dashboard` skips the
  FBIO_WAITFORVSYNC probe in fb_open, uses one-step 50% fade, scans /proc once
  for music, and reports BRIGHT 2/10.
- `files/usr/bin/v10-dashboard-run` / `v10-dashboard-run.c`: static early
  dashboard supervisor; prefers inherited `GK_*` env, otherwise reads
  `/etc/v10-panel-flip` with all four FLIP/INVERT fields.
- `files/usr/share/v10-logo.{rgb565,xrgb8888}`: 800x480 数核智能 boot mark
  (generated from dashboard `logo_bits.h`), used by v10-bootanim.
- `files/etc/systemd/system/mp13-dashboard.service`: starts as early as
  possible (`DefaultDependencies=no`), uses
  `EnvironmentFile=-/etc/v10-panel-flip` instead of hardcoded 7in/5in env.
  The static 数核智能 logo animation runs from early init in parallel with
  systemd; dashboard does init + fade-out and draws immediately.
- `files/etc/systemd/system/mp135-pf12-adc.service`: DefaultDependencies=no;
  no longer gates the dashboard (PF12 only needed when SCOPE is opened).
- `files/etc/systemd/system/mp13-sdr-once.service`,
  `files/etc/systemd/system/mp13-terminal.service`,
  `files/etc/systemd/system/gk-splash.service`: all use
  `EnvironmentFile=-/etc/v10-panel-flip`; SDR/terminal scripts also source the
  file and export `GK_*` for manual launches.
- `files/usr/bin/gk-splash.sh`: legacy first logo; disabled in final image.

One rootfs works with 7in and 5in: each bootfs DTB carries its timing in
`panel-rgb/panel-timing` plus its panel profile in `/chosen`; no per-panel
service env edit is needed (7in: flip-y=1/invert-y=1, 5in: all 0).

Fast-boot iteration 2 (demoopt4):
- `files/usr/bin/v10-dashboard-run` / `v10-dashboard-stop`: early dashboard
  supervisor launched directly by v10-early-init (bypasses ~1.8s systemd
  unit-load path); stopped before SDR/TERMINAL; mp13-dashboard.service remains
  for explicit `systemctl start` after SDR/TERMINAL exits and is removed from
  basic.target.wants for auto-start.
- `files/root/mp13-sdr-once.sh` / `root/mp13-terminal.sh` call
  v10-dashboard-stop before taking over fb0.
- FIP-A/FIP-B U-Boot default environment patched `bootdelay=1` -> `0`
  (fip-5ms-vco900-olduboot.bin / fip-stm32mp135f-mp13xsip-v10-adc-optee-emmc.bin);
  `recipes-apps/lcd-fix/files/v10-uboot-bootdelay0.c` patches an existing saved
  u-boot-env record (CRC preserved, serial# kept) once in background at boot,
  since FlashLayout keeps u-boot-env row = none.

.NET demo button (demoopt6):
- 旧 .NET 8 演示（`/root/dotnet-demo`、`/root/dotnet-demo-play.sh`、`v10-dotnet-demo` 配方源）已移除；
  V10 默认开机进仪表盘（`mp13-dashboard` 右上角 `06 LVGLSharp`），由该按钮按需启动
  `meta-lvglsharp` 的 `lvglsharp-demo.service`（默认 disabled）；应用退出时调用
  `/usr/bin/v10-dashboard-resume` 回到仪表盘。
- `v10-demo-assets.bb` 编译安装 `/usr/bin/v10-early-init`、`v10-dashboard-{stop,resume,run}`（static ARM），
  安装面板/仪表盘脚本、`/etc/v10-panel-flip`、systemd units 与 logo；V10 kernel `init=` 由
  `MP135_EARLY_INIT=/usr/bin/v10-early-init` 控制。V10 DTS `default-brightness-level = <0>` 由
  `v10-early-init` 写 `/sys/class/backlight/panel-backlight/brightness=2` 点亮。
- Thermal trips raised further: kernel.dts cpu_alert 120000 / cpu_crit 125000
  (MP135 max junction 125 C); 7in/5in bootfs DTB updated separately.
- OP-TEE config regression (2026-12-30): the GK fast-boot flags
  `CFG_TEE_CORE_LOG_LEVEL=0 CFG_STM32MP_PROVISIONING=n` are now gated on
  `GK_MP135_FASTBOOT=1`; V10 keeps default OP-TEE (pager matches known-good
  `ab3ba773...`), fixing BL32 hang -> 0x74 reset loop and programmer 0x01/0x03 loop.
- Release workflow: `build.sh --image` runs `package-release.sh` (self-contained
  FlashLayout TSV using this build's programmer TF-A/FIP + FIP-A/B + all images,
  `SHA256SUMS`) and `check-image.sh` (rootfs/menu/modules/OP-TEE/TSV checks).

Small-panel default (2026-12-31):
- Current V10 board uses the 5" small panel; kernel.dts default /chosen profile is
  now `v10,ltdc-rotation = <0x01>`, `v10,panel-invert-y = <0>` (no 180-flip).
- `lcd-sync` now resolves the real bootfs DTB path from `/extlinux/extlinux.conf`
  (supports `stm32mp135f-mp13xsip-v10-adc.dtb` and legacy `-dmaprio.dtb`).
  Use `lcd-sync 7` + reboot for 7" panel, `lcd-sync 5` + reboot for 5".
- `mp135-v10-demo.bb` sets `INHIBIT_PACKAGE_STRIP=1` so `/root/*.ko` keep their
  symbol tables (otherwise kernel rejects `module has no symbols (stripped?)`).
