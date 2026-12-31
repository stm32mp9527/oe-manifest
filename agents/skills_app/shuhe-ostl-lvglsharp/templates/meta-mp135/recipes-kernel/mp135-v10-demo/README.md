# MP13xSIP V10 demo drivers/tools (source of truth)

Current V10 ADC5 single-ended baseline (restored 2026-12-22 pre-flash state):
- SDR: **PB1 / ADC1_INP5 / channel 5** (`shuhe,channels = <5>`);
- SCOPE: **PF12 / ADC1_INP6 / channel 6** (`shuhe,scope-channel = <6>`);
- PF12 + PB1 both ANALOG in `adc1_in0_pins_a`; `&ethernet1` (end0) disabled; end1 works.

Files:
- `mp135_adc_stream.c` (+ `mp135_adc_stream_uapi.h`, `mp135_adc_math.h`):
  out-of-tree high-rate ADC stream driver (`driver-final`, matches rootfs
  `/root/adc/mp135_adc_stream_5ms.ko`). It reads `shuhe,channels` from DT;
  user space selects channel 5 via DTB or `adc_capture -c 5` (SDR does not pass
  `-c`; it uses DTB channel 5). Source is unchanged from the proven Dec-21 driver.
- `mp135_pf12_wave.c`: finite-waveform sysfs driver for the dashboard
  oscilloscope (`/root/mp135_pf12_wave_smp.ko`). Reads `shuhe,scope-channel`
  (probe log should say `ch6`), supports `samples=20000/30000`; source unchanged.
- `snd-pwm-dac.c`: PWM DAC ALSA driver (`/root/snd-pwm-dac.ko`), restored
  2026-12-22 version supporting **16000 Hz and 48000 Hz**, with the XRUN hard-lock
  fix and hrtimer catch-up (`hrtimer_forward` with cap) needed by SDR 16 kHz audio.
- `adc_capture.c`: zero-copy ring reader, restored 2026-12-22 version:
  no `poll(EPOLLERR)` busy loop, writes directly to the FIFO in 64 KB chunks,
  handles SIGTERM/SIGINT gracefully and prints driver statistics.

Build notes: modules are built against
`build-container/tmp-glibc/work-shared/mp13xsip-v10-adc/kernel-build-artifacts`
with the `arm-ostl-linux-gnueabi` cross toolchain; `adc_capture.c` links
`mp135_adc_stream_uapi.h`. `gk-sdr-radio` source is the 2026-12-22 optimized
version (3.947 MS/s SMP=1, CIC R=16 + FIR, 16 kHz audio, 0.5 s ALSA/1 MB pipe/4 s
ring, 4th-order CIC R=6 + 16K FFT search, full-channel CNR) and is compiled by
`lcd-fix.bb` with `-DNO_ADC_ENTER -fno-tree-vectorize` so `/root/mp13-sdr-once.sh`
owns the ADC module switch and codegen matches the proven pre-flash binary.

2026-12-18 real-board fixes:
- `snd-pwm-dac.c` hard-lock root cause: when ALSA detected an XRUN inside the
  hrtimer callback, `snd_pcm_period_elapsed()` called driver `trigger(STOP)`,
  which called `hrtimer_cancel()` from inside the currently running timer
  callback.  On non-RT hrtimer that spins forever with IRQs disabled (whole
  board dead, serial silent).  Fix: STOP skips `hrtimer_cancel()` when
  `in_interrupt()`, and the callback returns `HRTIMER_NORESTART` when
  `running` was cleared by an in-callback stop.
- `adc_capture.c`: stop using poll() to wait for ring data because the driver
  sets EPOLLERR permanently after one gap, which caused a busy spin; instead
  poll the mmap'd head pointer with a 1 ms sleep (ring holds 105 ms).
- `gk_sdr_radio.c`: drain the 5 MS/s FIFO continuously (no fixed 20 ms sleep;
  read up to 16 blocks/loop) so the delivered rate stays ~4.996 MS/s instead
  of 4.45 MS/s; optimized product-detector loop with local state and whole
  16-sample groups (CPU ~43% at 5 MS/s); close ADC before waiting for aplay on
  exit so shutdown does not overflow the ring.


## ADC5 differential board variant (2026-12-21)

- Reworked V10 exposes PB1/PB0 as ADC5P/ADC5N:
  `PB1 = ADC1_INP5`, `PB0 = ADC1_INN5` (RM0475 Fig.197, differential channel 5,
  fast channel). PB0/PB1 are shared with ETH1 RGMII RXD2/RXD3, so the variant
  DTB disables `&ethernet1` (end0) and uses `adc1_in5_diff_pins_a`.
- DTB `adc-stream@48003000` properties for the variant:
  `pinctrl-0 = <&adc1_in5_diff_pins_a>; shuhe,channels = <5>;
  shuhe,diff-mask = <0x20>;` (bit 5 = DIFSEL channel 5). Standard boards omit
  `shuhe,diff-mask` and keep channel 6/PF12 single-ended behavior unchanged.
- `mp135_adc_stream.c` and `mp135_pf12_wave.c` now parse `shuhe,diff-mask` and
  write `ADC_DIFSEL` while ADEN=0; when differential bits are set they also run
  differential offset calibration (`CR.ADCALDIF=1`, `ADCAL`).
- Differential result is unsigned offset-binary per RM0475 26.4.7:
  VINP=VINN -> raw 0x800 (2048); centered signed difference = raw - 2048 = 0.
  `adc5_check` prints both raw and centered statistics; with PB0/PB1 shorted:
  raw mean ~2047.3, centered mean ~ -0.7 LSB (min/max ~ -6..+4 LSB noise),
  5 MS/s capture zero overruns/gaps/lost.
- `use-5ms.sh` no longer passes `-c 6`; it uses the DT channel so both standard
  (6) and ADC5 diff (5) variants work. SDR UI `gk_sdr_radio.c` /
  `gk_sdr_dashboard_lcd.c` also no longer pass `-c 6`; they use the DTB channel
  too (rebuilt `gk-sdr-radio` SHA `b66488ec…`).
