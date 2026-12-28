#!/bin/sh
# V10 one-shot SDR mode (PF12 / ADC1_INP6 / 5 MS/s).
#
# The dashboard must be completely stopped before the ADC driver is switched:
# the product scope keeps the PF12 capture path busy, and rmmod/insmod while
# it is live is what made the old in-process switch unreliable.  This script
# reproduces the known-good SDR-only boot sequence at runtime and restores the
# dashboard when the SDR UI exits (EXIT button or ESC).

[ -f /etc/v10-panel-flip ] && . /etc/v10-panel-flip
export GK_FLIP_X=${FLIP_X:-0} GK_FLIP_Y=${FLIP_Y:-0}
export GK_INVERT_X=${INVERT_X:-0} GK_INVERT_Y=${INVERT_Y:-$GK_FLIP_Y}

LOG=/root/sdr-trace.log
logmark() {
    read up rest < /proc/uptime 2>/dev/null
    echo "$up svc: $*" >> "$LOG" 2>/dev/null
}

cleanup() {
    trap - INT TERM EXIT
    logmark cleanup
    # Safety net: the UI normally waits for its capture child before exiting.
    pkill -f '/root/adc/[a]dc_capture' 2>/dev/null
    i=0
    while [ -d /sys/module/mp135_adc_stream ] && [ "$i" -lt 30 ]; do
        /sbin/rmmod mp135_adc_stream 2>/dev/null
        [ -d /sys/module/mp135_adc_stream ] || break
        sleep 0.02
        i=$((i + 1))
    done
    logmark 5ms removed
    # Restore the finite PF12 product module directly (same commands as
    # mp135-pf12-adc.service, avoiding two slow systemctl invocations).
    /sbin/insmod /root/mp135_pf12_wave_smp.ko samples=20000 smp=0 2>/dev/null
    echo mp135_pf12_wave > /sys/bus/platform/devices/48003000.adc-stream/driver_override 2>/dev/null
    echo 48003000.adc-stream > /sys/bus/platform/drivers/mp135_pf12_wave/bind 2>/dev/null
    logmark pf12 restored
    [ -x /usr/bin/v10-dashboard-resume ] && /usr/bin/v10-dashboard-resume
    logmark dashboard resumed
    exit 0
}
trap cleanup INT TERM EXIT

logmark start
# 1. Stop the UI first: release fb0, the scope capture and the ADC.
[ -x /usr/bin/v10-dashboard-stop ] && /usr/bin/v10-dashboard-stop
if [ -s /dev/v10-dashboard-sup.pid ] && kill -0 "$(cat /dev/v10-dashboard-sup.pid)" 2>/dev/null; then
    : # early supervisor paused; it will resume the dashboard on exit
else
    /bin/systemctl stop mp13-dashboard.service 2>/dev/null
fi
logmark dashboard stopped

# 2. Remove stale capture processes from an earlier aborted run.
pkill -f '/usr/bin/gk-sdr-radio' 2>/dev/null
pkill -f '/root/adc/[a]dc_capture' 2>/dev/null
i=0
while [ "$i" -lt 20 ] && ( pgrep -f '/root/adc/[a]dc_capture' >/dev/null 2>&1 || pgrep -f '/usr/bin/gk-sdr-radio' >/dev/null 2>&1 ); do
    sleep 0.01
    i=$((i + 1))
done

# 3. Switch to the 5 MS/s streaming driver (same order as gk-sdr.service).
i=0
while [ "$i" -lt 30 ]; do
    [ -d /sys/module/mp135_pf12_wave ] && /sbin/rmmod mp135_pf12_wave 2>/dev/null
    [ -d /sys/module/mp135_adc_stream ] && /sbin/rmmod mp135_adc_stream 2>/dev/null
    [ ! -d /sys/module/mp135_pf12_wave ] && [ ! -d /sys/module/mp135_adc_stream ] && break
    sleep 0.02
    i=$((i + 1))
done
echo > /sys/bus/platform/devices/48003000.adc-stream/driver_override 2>/dev/null
/sbin/insmod /root/adc/mp135_adc_stream_5ms.ko || { logmark 5ms insmod failed; exit 1; }
i=0
while [ ! -c /dev/mp135-adc0 ] && [ "$i" -lt 30 ]; do
    sleep 0.01
    i=$((i + 1))
done
logmark 5ms loaded

# 4. Keep exactly one capture per module load: the old self-test opened and
#    closed the ADC once, then the SDR app opened it again; the second stream
#    is what hung about a second after the UI appeared.  Only verify the device.
[ -c /dev/mp135-adc0 ] || { logmark adc device missing; exit 1; }
logmark adc device ok

# 5. Run the SDR UI.  Its adc_capture child opens /dev/mp135-adc0 with -c 6
#    (PF12 / ADC1_INP6).  The binary is built with NO_ADC_ENTER because this
#    service script owns the module switch.
logmark sdr app start
/usr/bin/gk-sdr-radio
logmark sdr app exit $?
