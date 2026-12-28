#!/bin/sh
# Load the PWM DAC ALSA module on demand (no boot autostart).
if grep -q PWMDAC /proc/asound/cards 2>/dev/null; then
    exit 0
fi
/sbin/modprobe snd-pcm 2>/dev/null
/sbin/modprobe snd 2>/dev/null
/sbin/insmod /root/snd-pwm-dac.ko 2>/dev/null
# Wait for the card node only as long as needed (usually immediate).
i=0
while [ "$i" -lt 10 ]; do
    grep -q PWMDAC /proc/asound/cards 2>/dev/null && exit 0
    sleep 0.05
    i=$((i + 1))
done
exit 0
