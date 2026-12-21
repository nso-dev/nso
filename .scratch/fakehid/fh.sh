#!/bin/sh
# test only: fh.sh start <id> [name] | fh.sh send <id> <cmd> | fh.sh kill <id>
d=/tmp/fh-$2
case "$1" in
start) rm -rf $d; mkdir -p $d; mkfifo -m 644 $d/in; setsid sleep 3600 > $d/in < /dev/null & echo $! > $d/holder
       setsid doas -n /home/vulto/mnt/nso/.scratch/fakehid/fakehid "${3:-Test HID Pad}" "02:00:00:00:00:0$2" $4 < $d/in > $d/log 2>&1 &
       sleep 1.5; cat $d/log ;;
send) echo "$3" > $d/in ;;
kill) p=$(pgrep -f "fakehid ${3:-Test HID Pad} 02:00:00:00:00:0$2" -x -n); for q in $(pgrep -f "^\./fakehid|/fakehid/fakehid .* 02:00:00:00:00:0$2"); do [ "$(cat /proc/$q/comm)" = fakehid ] && doas -n kill -9 $q; done; kill $(cat $d/holder) 2>/dev/null ;;
stop) kill $(cat $d/holder) 2>/dev/null; for q in $(pgrep -f "02:00:00:00:00:0$2"); do doas -n kill $q 2>/dev/null; done ;;
esac
