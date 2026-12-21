#!/bin/sh
T=/home/vulto/mnt/nso/.scratch/t-cgl; W=/home/vulto/mk64-raylib-work/hostrun
export HOME=$T/home XDG_DATA_HOME= XDG_CONFIG_HOME= PULSE_SERVER=none ALSA_CONFIG_PATH=/dev/null LIBGL_ALWAYS_SOFTWARE=1 NSO_AUTOSELECT=2
cd $T
xvfb-run -a -s "-screen 0 1920x1080x24" sh -c "LD_PRELOAD=$W/noinput.so ./nso & P=\$!; echo NSO_PID \$P; $W/xkeys < $T/$1; kill \$P; sleep 6; kill -9 \$P 2>/dev/null && echo NEEDED_KILL9; wait \$P" > $T/$2 2>&1
