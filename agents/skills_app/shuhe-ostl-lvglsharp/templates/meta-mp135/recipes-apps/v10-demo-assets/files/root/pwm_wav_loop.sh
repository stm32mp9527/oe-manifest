#!/bin/sh
/root/pwm-dac-load.sh >/dev/null 2>&1
# Loop the legally redistributable demo WAV through the PWM DAC ALSA card.
# Card: PWMDAC (snd-pwm-dac.ko), 48kHz/16-bit/stereo WAV.
# usage: pwm_wav_loop.sh [wav_file]
WAV=${1:-/root/demo_chime.wav}
while true; do
    /usr/bin/aplay -q -D hw:PWMDAC,0 "$WAV"
    rc=$?
    if [ "$rc" -ne 0 ]; then
        echo "aplay failed rc=$rc" >&2
        sleep 2
    else
        sleep 0.3
    fi
done
