#!/bin/sh
# Compatibility stop helper for legacy MP3 loop scripts.
self=$$
for p in $(pgrep -f '/root/pwm_mp3_loop.sh' 2>/dev/null); do
    [ "$p" = "$self" ] && continue
    kill -9 "$p" 2>/dev/null
done
for p in $(pgrep -f '/usr/bin/mpg123' 2>/dev/null); do
    kill -9 "$p" 2>/dev/null
done
echo stopped
