#!/bin/sh
# bt_scan.sh OUT PID - Controllers > Search for Controllers: bluetoothctl's devices and their info
# into OUT (replaced whole), first without scanning, then after each 6 s scan, while NSO (PID) runs.
# NSO kills the process group when the screen closes; bluetoothd ends the scan with its client.
out=$1
nso=$2
command -v bluetoothctl >/dev/null 2>&1 || exit 127
bluetoothctl power on >/dev/null 2>&1
first=1
while kill -0 "$nso" 2>/dev/null; do
    [ "$first" = 1 ] || bluetoothctl --timeout 6 scan on >/dev/null 2>&1
    first=0
    {
        bluetoothctl devices
        bluetoothctl devices | while read -r _ mac _; do bluetoothctl info "$mac"; done
    } >"$out.tmp" 2>/dev/null
    mv -f "$out.tmp" "$out"
done
