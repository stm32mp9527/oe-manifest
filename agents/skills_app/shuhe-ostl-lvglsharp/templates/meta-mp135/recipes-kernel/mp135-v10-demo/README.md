# MP13xSIP V10 demo drivers/tools (source of truth)

V10 ADC analog input is **PF12 / ADC1_INP6 / channel 6** (40-pin header), never PC0.

Files:
- `mp135_adc_stream.c` (+ `mp135_adc_stream_uapi.h`, `mp135_adc_math.h`):
  out-of-tree 5 MS/s ADC stream driver (`driver-final`, matches rootfs
  `/root/adc/mp135_adc_stream_5ms.ko`). It reads `shuhe,channels` from DT;
  user space must select channel 6 (`adc_capture -c 6`) or omit `-c`.
- `mp135_pf12_wave.c`: finite-waveform sysfs driver for the dashboard
  oscilloscope (`/root/mp135_pf12_wave_smp.ko`). Hard-coded SQR1 channel 6.
- `snd-pwm-dac.c`: PWM DAC ALSA driver (`/root/snd-pwm-dac.ko`).
  Fixed 2026-12-18: use `hrtimer_forward_now()` so a late callback skips
  missed 48 kHz periods instead of catch-up storming and starving the A7.
- `adc_capture.c`: zero-copy ring reader. Fixed 2026-12-18: detect FIFO
  output and use a 64 KB stdio buffer instead of 1 MB, so SDR receives
  blocks without 100 ms batching.

Build notes: modules are built against
`build-container/tmp-glibc/work-shared/mp13xsip-v10-adc/kernel-build-artifacts`
with the `arm-ostl-linux-gnueabi` cross toolchain; `adc_capture.c` links
`mp135_adc_stream_uapi.h`.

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
