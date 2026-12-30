#!/bin/sh
# Stop the PWM DAC WAV loop and any running aplay process.
self=$$
for p in $(pgrep -f '/root/pwm_wav_loop.sh' 2>/dev/null); do
    [ "$p" = "$self" ] && continue
    kill -9 "$p" 2>/dev/null
done
for p in $(pgrep -f '/usr/bin/aplay' 2>/dev/null); do
    kill -9 "$p" 2>/dev/null
done
echo stopped
