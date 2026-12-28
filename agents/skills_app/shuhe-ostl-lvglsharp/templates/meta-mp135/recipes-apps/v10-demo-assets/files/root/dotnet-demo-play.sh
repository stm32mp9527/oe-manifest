#!/bin/sh
# Run the .NET 8 direct-framebuffer demo on top of the dashboard.
# The dashboard is blocked in system() while this runs; the demo stays
# on screen until the user clicks EXIT or presses ESC/Q.
# screen until the user clicks EXIT or presses ESC/Q, then the dashboard
# redraws immediately afterwards.
PATH=/usr/sbin:/usr/bin:/sbin:/bin
export PATH
FLIP_X=0
FLIP_Y=1
[ -f /etc/v10-panel-flip ] && . /etc/v10-panel-flip
ARGS="--fb /dev/fb0 --fps 30"
[ "$FLIP_X" = "1" ] && ARGS="$ARGS --flip-x"
[ "$FLIP_Y" = "1" ] && ARGS="$ARGS --flip-y"
cd /root/dotnet-demo/fb-demo || exit 1
./dotnet-fb-demo $ARGS >/tmp/dotnet-demo.log 2>&1
