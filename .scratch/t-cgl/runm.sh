#!/bin/sh
# runm.sh MODDIR OUT
export HOME=$PWD/home PULSE_SERVER=none ALSA_CONFIG_PATH=/dev/null LIBGL_ALWAYS_SOFTWARE=1 NSO_EMBED_MODE=1
M=$1
timeout 170 xvfb-run -a -s "-screen 0 1280x960x24" ../../embed/spaghettikart/build/mk64run $M/libspaghettikartmod.so $M --fps 30 --frames 1750 --script race.txt --shot 300:$PWD/$2a.png --shot 900:$PWD/$2b.png --shot 1700:$PWD/$2.png --stats 5 --mute > $2.log 2>&1
echo rc $?
