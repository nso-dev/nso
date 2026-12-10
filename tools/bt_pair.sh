#!/bin/sh
# bt_pair.sh LOG MAC - pair, trust and connect one Bluetooth device for the Controllers screen.
# LOG gets "STEP pair|trust|connect" lines, bluetoothctl's output and a last "RESULT ok|fail".
log=$1
mac=$2
command -v bluetoothctl >/dev/null 2>&1 || exit 127
: >"$log"
say() { printf '%s\n' "$*" >>"$log"; }
has() { bluetoothctl info "$mac" 2>/dev/null | grep -q "$1: yes"; }
bluetoothctl power on >/dev/null 2>&1
bluetoothctl --timeout 30 scan on >/dev/null 2>&1 &
scan=$!
say "STEP pair"
has Paired || bluetoothctl --timeout 20 pair "$mac" >>"$log" 2>&1
if ! has Paired; then kill "$scan" 2>/dev/null; say "RESULT fail"; exit 1; fi
say "STEP trust"
has Trusted || bluetoothctl trust "$mac" >>"$log" 2>&1
say "STEP connect"
has Connected || bluetoothctl --timeout 15 connect "$mac" >>"$log" 2>&1
kill "$scan" 2>/dev/null
if has Connected; then say "RESULT ok"; exit 0; fi
say "RESULT fail"
exit 1
