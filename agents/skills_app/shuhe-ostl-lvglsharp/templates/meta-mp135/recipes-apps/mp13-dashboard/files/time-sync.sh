#!/bin/sh
# Sync the MP13 clock from the host PC (UTC endpoint).
# Runs from a timer, never blocks boot.  The dashboard has no clock.
PATH=/usr/sbin:/usr/bin:/sbin:/bin
export PATH

rm -f /run/time-sync.ok
[ -e /dev/rtc0 ] || mknod /dev/rtc0 c 253 0 2>/dev/null

i=0
while [ "$i" -lt 30 ]; do
    for H in 10.0.0.200 10.0.0.10 10.0.0.1; do
        T=$(wget -q -T 2 -O - http://$H:8080/time 2>/dev/null)
        if [ -n "$T" ]; then
            if date -u -s "$T" >/dev/null 2>&1; then
                echo "$T" > /run/time-sync.ok
                hwclock -u -w -f /dev/rtc0 >/dev/null 2>&1 || true
                logger -t time-sync "synced to $T UTC (source $H)"
                exit 0
            fi
        fi
    done
    i=$((i + 1))
    sleep 2
done

logger -t time-sync "no host time server reachable"
exit 0
