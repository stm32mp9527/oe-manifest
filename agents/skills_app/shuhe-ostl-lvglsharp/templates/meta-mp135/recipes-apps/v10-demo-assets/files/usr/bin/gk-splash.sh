#!/bin/sh
# GK boot logo for MP13xSIP V10 800x480 framebuffer.
# Logo files are stored upright (logical).  Orientation is applied at runtime
# via GK_FLIP_X / GK_FLIP_Y (7" panel: GK_FLIP_X=0 GK_FLIP_Y=1; 5": 0/0).
# mp13-logo also honors the fb stride (line_length=1664 on V10).
PATH=/usr/sbin:/usr/bin:/sbin:/bin
export PATH
[ -f /etc/v10-panel-flip ] && . /etc/v10-panel-flip
export GK_FLIP_X=${GK_FLIP_X:-${FLIP_X:-0}}
export GK_FLIP_Y=${GK_FLIP_Y:-${FLIP_Y:-0}}

# Load all display modules in one kmod invocation (faster than 4 forks).
/sbin/modprobe -a panel-simple pwm_bl pwm-stm32 stm-drm >/dev/null 2>&1 || {
    for m in panel-simple pwm_bl pwm-stm32 stm-drm; do
        /sbin/modprobe "$m" >/dev/null 2>&1 || true
    done
}

i=0
while [ ! -c /dev/fb0 ] && [ "$i" -lt 80 ]; do
    sleep 0.1
    i=$((i + 1))
done
[ -c /dev/fb0 ] || exit 0

BPP=$(cat /sys/class/graphics/fb0/bits_per_pixel 2>/dev/null)
SIZE=$(cat /sys/class/graphics/fb0/virtual_size 2>/dev/null)
XRES=${SIZE%,*}
YRES=${SIZE#*,}

case "$BPP" in
    32) LOGO=/usr/share/gk-logo.xrgb8888 ;;
    16) LOGO=/usr/share/gk-logo.rgb565 ;;
    *)  LOGO="" ;;
esac

if [ -n "$XRES" ] && [ -n "$YRES" ] && [ -n "$BPP" ]; then
    BYTES=$((XRES * YRES * BPP / 8))
    COUNT=$(((BYTES + 4095) / 4096))
    # Clear the power-on garbage first; if the logo is missing the panel
    # stays black instead of showing random lines.
    dd if=/dev/zero of=/dev/fb0 bs=4096 count="$COUNT" 2>/dev/null || true
    if [ -n "$LOGO" ] && [ -f "$LOGO" ]; then
        if [ -x /usr/bin/mp13-logo ]; then
            GK_FLIP_X=${GK_FLIP_X:-0} GK_FLIP_Y=${GK_FLIP_Y:-0} \
                /usr/bin/mp13-logo "$LOGO" 2>/dev/null || true
        elif [ "$(stat -c %s "$LOGO" 2>/dev/null)" = "$BYTES" ]; then
            cat "$LOGO" > /dev/fb0 2>/dev/null || true
        fi
    fi
fi

# Keep the logo visible briefly; the dashboard then takes over.
sleep 0.2
exit 0
