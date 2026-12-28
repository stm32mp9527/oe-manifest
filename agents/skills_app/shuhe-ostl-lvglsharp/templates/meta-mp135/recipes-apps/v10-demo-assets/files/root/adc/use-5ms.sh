#!/bin/sh
# V10 ADC stream: channel/differential mode come from the DTB.
# Standard V10: PF12 / ADC1_INP6 (channel 6). Modified ADC5 board:
# PB1/PB0 = ADC1_INP5/INN5 differential channel 5 (shuhe,diff-mask=<0x20>).
rmmod mp135_pf12_wave 2>/dev/null || true
echo > /sys/bus/platform/devices/48003000.adc-stream/driver_override
rmmod mp135_adc_stream 2>/dev/null || true
insmod /root/adc/mp135_adc_stream_5ms.ko || exit 1
echo "ADC1_K=$(cat /sys/kernel/debug/clk/adc1_k/clk_rate 2>/dev/null)"
/root/adc/adc_capture -s 2 /dev/null
