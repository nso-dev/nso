#!/bin/sh
T=/home/vulto/mnt/nso/.scratch/orient3
cd $T
echo DISPLAY=$DISPLAY
case "$DISPLAY" in :1|:97) exit 2;; esac
gdb -batch -ex 'set pagination off' -ex 'handle SIGPIPE nostop noprint' -ex run -ex 'bt 25' -ex 'info registers rip' -ex 'x/6i $rip' --args ./nso > $T/gdb.log 2>&1 &
G=$!
/home/vulto/mk64-raylib-work/hostrun/xkeys < $T/k.txt
sleep 2
pkill -f 'orient3/nso' 2>/dev/null; pkill -f 'gdb -batch.*\./nso' 2>/dev/null
wait $G 2>/dev/null
