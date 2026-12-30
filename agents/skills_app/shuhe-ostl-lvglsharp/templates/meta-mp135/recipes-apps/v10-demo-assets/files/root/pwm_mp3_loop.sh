#!/bin/sh
# Legacy compatibility name. The V10 demo carries no third-party MP3; keep
# callers working by looping the legally redistributable demo WAV instead.
WAV=${1:-/root/demo_chime.wav}
case "$WAV" in
    *.mp3) WAV=/root/demo_chime.wav ;;
esac
exec /root/pwm_wav_loop.sh "$WAV"
