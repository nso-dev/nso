#!/bin/sh
# NSO's PC Ports build recipe for SMBR. The release source archive contains code only.
nso_need() {
    command -v cc >/dev/null 2>&1 || need="$need cc"
}

nso_source() {
    if [ -d "$source" ]; then
        mkdir -p "$tmp/src"
        for f in LICENSE core/apu.c core/ppu.c core/sha1.c core/smb.c core/smb.h core/smb_code.c core/smb_const.h core/state.c include/nsomod.h module/export.map module/nsomod.c module/raylib.h nobuild.c nobuild.h tools/romsha.c; do
            mkdir -p "$tmp/src/$(dirname "$f")"
            cp -f "$source/$f" "$tmp/src/$f"
        done
    else
        fetch "$source" "$gsha" "$tmp/src"
    fi
}

outs="libsmbrmod.so"

nso_build() {
    (
        cd "$tmp/src"
        cc -std=c23 -Wall -Wextra -Werror -o nobuild nobuild.c
        SMBR_RAYLIB_VERSION="$raylib" NSO_DIR="$tmp/nso" ./nobuild module "$rom"
    )
    cp -f "$tmp/src/build/libsmbrmod.so" "$tmp/out/libsmbrmod.so"
}
