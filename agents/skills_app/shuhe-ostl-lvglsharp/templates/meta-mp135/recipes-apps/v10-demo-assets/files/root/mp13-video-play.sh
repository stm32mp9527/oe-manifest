#!/bin/sh
# Play the generated 800x480 RGB565 demo clip (3 s) with demo audio.
/root/pwm_mp3_loop_stop.sh >/dev/null 2>&1
/root/pwm_wav_loop_stop.sh >/dev/null 2>&1
/root/pwm-dac-load.sh >/dev/null 2>&1

AUDIO=/root/video.wav
[ -f "$AUDIO" ] || AUDIO=/root/demo_chime.wav
APID=
if [ -f "$AUDIO" ]; then
    /usr/bin/aplay -q -D hw:PWMDAC,0 "$AUDIO" &
    APID=$!
fi

if [ -x /usr/bin/mp13-video ]; then
    VIDEO_BIN=/usr/bin/mp13-video
else
    VIDEO_BIN=/root/mp13-video
fi
"$VIDEO_BIN" /root/video.rgb565 15

if [ -n "$APID" ]; then
    kill "$APID" 2>/dev/null
    wait "$APID" 2>/dev/null
fi
