#!/bin/sh
# perfgate.sh - NSO's performance gate for an in-process PC port: the port run on its own and the same
# port inside NSO, same scene (the boot sequence: logos, then the title), same FPS setting, each silent
# (SDL_AUDIODRIVER=dummy; NSO's master volume 0 under NSO_PERF_LOG), at the lowest CPU / IO priority,
# and closed right after. By default both run on a private off-screen X server (Xvfb: no window on the
# user's screen; Mesa renders there in software, the same for both); GATE_DISPLAY=x runs them on
# $DISPLAY instead (the real GPU; windows on that screen). Prints the picture intervals (mean / p99 /
# max ms, hitches = intervals over 1.5 frame budgets, the budget being the FPS setting's or the
# standalone run's mean if slower) for both, NSO's rewind snapshots and audio underruns, and PASS /
# FAIL: NSO's mean within 5% of the port's own, no NSO hitch, no underrun.
# Usage: tools/perfgate/perfgate.sh <port> [fps]     ports: mm
# Env: KEEP=1 keeps the logs and the scratch folder. GATE_DISPLAY (xvfb, or x: $DISPLAY), WARM (s, default 20),
#      SECS (s measured, default 25), NSO (the nso binary, default ./nso), O2R_DIR (the port's game
#      archive folder, default ~/downloads/nso-0.2.1-linux-x86_64/systems/n64/2s2h).
set -u
port=${1:-}; fps=${2:-60}
root=$(cd "$(dirname "$0")/../.." && pwd)
if [ "${GATE_DISPLAY:-xvfb}" = xvfb ] && [ -z "${PERFGATE_INNER:-}" ]; then
    exec env PERFGATE_INNER=1 nice -n 19 ionice -c3 xvfb-run -a -s "-screen 0 ${GATE_SCREEN:-1920x1080}x24" "$0" "$@"
fi
[ -n "${PERFGATE_INNER:-}" ] || exec env PERFGATE_INNER=1 nice -n 19 ionice -c3 "$0" "$@"
: "${DISPLAY:?}" "${XAUTHORITY:=/run/user/$(id -u)/Xauthority}" "${WARM:=20}" "${SECS:=25}"
: "${NSO:=$root/nso}" "${O2R_DIR:=$HOME/downloads/nso-0.2.1-linux-x86_64/systems/n64/2s2h}"
export DISPLAY XAUTHORITY
case $port in
mm)
    sa_exe=$root/repos/n64/2s2h-src/build-nso/mm/2s2h.elf
    mod_dir=$root/systems/n64/2s2h
    tiles="Legend of Zelda: Majora's Mask|Majora's Mask"; data=saves/n64/mm; cfgkey=n64.mm_data; sys=2
    json=2ship2harkinian.json ;;
*) echo "usage: $0 mm [fps]" >&2; exit 2 ;;
esac
[ -x "$sa_exe" ] || { echo "perfgate: build the port's own exe first ($sa_exe)" >&2; exit 2; }
cc -std=c23 -O2 -fPIC -shared -o "${TMPDIR:-/tmp}/perfgate-swaplog.so" "$root/tools/perfgate/swaplog.c" -ldl || exit 2
tmp=$(mktemp -d "${TMPDIR:-/tmp}/perfgate.XXXXXX")
trap '[ -n "${KEEP:-}" ] && echo "kept $tmp" || rm -rf "$tmp"; rm -f "${TMPDIR:-/tmp}/perfgate-swaplog.so"' EXIT

# The port's data (settings, saves), one copy per run so both start alike: the FPS setting, fullscreen
home() {
    mkdir -p "$1"
    for f in "$O2R_DIR"/*.o2r; do ln -s "$f" "$1/"; done
    python3 - "$1/$json" "$fps" <<'PY'
import json, sys
p, fps = sys.argv[1], int(sys.argv[2])
d = {"CVars": {}, "Window": {}}
d["CVars"]["gInterpolationFPS"] = fps
d["CVars"].setdefault("gNso", {})["FpsSet"] = 1
d["CVars"].setdefault("gSettings", {})["Menu"] = {"Visible": 0}
d["Window"]["Fullscreen"] = {"Enabled": True}
d["Window"]["Backend"] = {"Id": 2, "Name": "OpenGL"}
json.dump(d, open(p, "w"), indent=4)
PY
}

run() {   # run <command...>: WARM + SECS + a few seconds, then closed
    "$@" >"$tmp/out.txt" 2>&1 &
    pid=$!
    sleep $((WARM + SECS + 20))
    kill -TERM $pid 2>/dev/null; sleep 3; kill -KILL $pid 2>/dev/null; wait $pid 2>/dev/null
}

# 1. the port on its own
home "$tmp/sa"
( cd "$(dirname "$sa_exe")" && run env SHIP_HOME="$tmp/sa" SDL_AUDIODRIVER=dummy PERF_LOG="$tmp/sa.log" \
  LD_PRELOAD="${TMPDIR:-/tmp}/perfgate-swaplog.so" "$sa_exe" )

# 2. the same port in NSO: a base folder with the tree's files, its own config and the port's data
base=$tmp/base; mkdir -p "$base/saves/$(dirname $data)" "$base/config"
for e in "$root"/*; do n=$(basename "$e"); case $n in config|saves|nso) ;; *) ln -s "$e" "$base/$n" ;; esac; done
cp -r "$root/config/." "$base/config/"
home "$base/$data"
sed -i "/^$cfgkey=/d; /^n64.show_controls=/d" "$base/config/nso.cfg"   # no controls card (it pauses the game)
printf '%s\n' "$cfgkey=$data" "n64.show_controls=0" >> "$base/config/nso.cfg"
# the port's tile first in the grid (its names: the port's and the ROM's), its PC port chosen
{ echo "$tiles" | tr '|' '\n'; grep -vxF "$(echo "$tiles" | tr '|' '\n')" "$base/config/order-n64.txt"; } > "$base/config/o.txt"
mv "$base/config/o.txt" "$base/config/order-n64.txt"
echo "$tiles" | tr '|' '\n' | sed 's/$/\tPC port/' >> "$base/config/versions-n64.txt"
# off-screen, Mesa renders in software: NSO's window without its 4x MSAA (a GPU does that for free;
# software GL takes tens of ms a picture for it, which is not the port's cost)
nomsaa=; [ "${GATE_DISPLAY:-xvfb}" = xvfb ] && nomsaa=NSO_PERF_NOMSAA=1
run env $nomsaa NSO_BASE_DIR="$base" NSO_AUTOSELECT=$sys NSO_AUTOLAUNCH=8 SDL_AUDIODRIVER=dummy NSO_PERF_LOG="$tmp/nso.log" "$NSO"
pkill -f "$base" 2>/dev/null

# 3. the numbers (from the first picture + WARM, SECS long)
stats() {   # stats <log> <name>: one line; "<mean ms> <hitches> <underruns>" into <log>.sum
    awk -v w="$WARM" -v s="$SECS" '
        $1 == "F" && $4 > 0 { if (!t0) t0 = $2; if ($2 < t0 + w || $2 > t0 + w + s) next
            if (last) print "D", ($2 - last) * 1000; last = $2; print "C", $3 }
        $1 == "S" && t0 && $2 >= t0 + w && $2 <= t0 + w + s { print "S", $3 }
        $1 == "U" && t0 && $2 >= t0 + w && $2 <= t0 + w + s { print "U", $3 }' "$1" | sort -k1,1 -k2,2n > "$1.v"
    awk -v fps="$fps" -v name="$2" -v sum="$1.sum" -v base="${3:-0}" '
        BEGIN { b = 1000 / fps; if (base > b) b = base }
        $1 == "D" { d[++n] = $2; t += $2; if ($2 > 1.5 * b) h++ }
        $1 == "C" { fc++; fs += $2; if ($2 > fm) fm = $2 }
        $1 == "S" { sn++; ss += $2; if ($2 > sm) sm = $2 }
        $1 == "U" { u++ }
        END { if (n < 10) { printf "%-10s no pictures logged\n", name; print 0, 1, 1 > sum; exit }
            p = int(n * 0.99); if (p < 1) p = 1
            printf "%-10s pictures %5d  mean %6.2f ms (%.1f fps)  p99 %6.2f  max %6.2f  hitches %d", name, n, t / n, 1000 * n / t, d[p], d[n], h
            if (fs > 0) printf "  frame() mean %.2f max %.2f ms", fs / fc, fm
            if (sn) printf "  snapshots %d (mean %.2f max %.2f ms)", sn, ss / sn, sm
            if (name == "nso") printf "  underruns %d", u
            printf "\n"; print t / n, h + 0, u + 0 > sum }' "$1.v"
}
echo "perfgate $port at $fps fps, ${SECS}s after ${WARM}s:"
stats "$tmp/sa.log" standalone
read sam sah sau < "$tmp/sa.log.sum"
stats "$tmp/nso.log" nso "$sam"
read nm nh nu < "$tmp/nso.log.sum"
if awk -v a="$sam" -v b="$nm" 'BEGIN { exit !(a > 0 && b > 0 && b <= a * 1.05) }' && [ "$nh" = 0 ] && [ "$nu" = 0 ]; then
    echo PASS; exit 0
fi
echo FAIL; exit 1
