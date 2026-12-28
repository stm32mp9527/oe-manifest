#!/bin/sh
# Real LCD terminal app owns /dev/fb0 and runs a shell on a PTY. The service's
# ExecStopPost restores the dashboard even if the app is killed.
[ -f /etc/v10-panel-flip ] && . /etc/v10-panel-flip
export GK_FLIP_X=${FLIP_X:-0} GK_FLIP_Y=${FLIP_Y:-0}
export GK_INVERT_X=${INVERT_X:-0} GK_INVERT_Y=${INVERT_Y:-$GK_FLIP_Y}
[ -x /usr/bin/v10-dashboard-stop ] && /usr/bin/v10-dashboard-stop
if [ -s /dev/v10-dashboard-sup.pid ] && kill -0 "$(cat /dev/v10-dashboard-sup.pid)" 2>/dev/null; then
    : # early supervisor paused
else
    systemctl stop mp13-dashboard.service 2>/dev/null
fi
exec /usr/bin/mp13-term
