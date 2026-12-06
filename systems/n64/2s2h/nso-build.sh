# systems/n64/2s2h/nso-build.sh - Majora's Mask (2 Ship 2 Harkinian) recipe for the PC Ports tab's build (portget.h).
# Sourced by NSO's build script (src/main.c PortGet_BuildScript), which gives: $tmp (scratch,
# deleted after), $tmp/src (2Ship's nso-dev source at its pin, sha256 checked: the NSO module is
# mm/2s2h/NsoModule.cpp there), $tmp/nso (these files), $tmp/out (what to keep), $rom (the user's
# US ROM, only read), $jobs, and the helpers have/chk/fetch. nso_need adds missing tools to $need;
# nso_build leaves $outs in $tmp/out.
#
# libultraship comes from nso-dev at tag nso-2s2h-2 (branch nso-2s2h: NSO's hooks on 2Ship's engine pin);
# OTRExporter and ZAPDTR stay at HarbourMasters at the commits 2Ship pins. 2Ship's CMake build fetches
# its other libraries itself (git) at the commits it pins. mm.o2r (the game's assets) is made from the
# ROM by 2Ship's own ExtractAssets (ZAPD), which also makes 2ship.o2r (the port's own assets).
outs='mm.o2r 2ship.o2r lib2shipmod.so'   # installed in this order: the module last
lus_url=https://github.com/nso-dev/libultraship/archive/refs/tags/nso-2s2h-2.tar.gz
lus_sha=5963cf290a9bd6d5215dd2f25b7077b7d02193a0493d20abca16867f8926e0a4
otrx_url=https://github.com/HarbourMasters/OTRExporter/archive/32e088e28c8cdd055d4bb8f3f219d33ad37963f3.tar.gz
otrx_sha=91a863f8899f2ebfc7868ccad4b5982ae416799c76358ce5b2c0edc11e42a672
zapd_url=https://github.com/HarbourMasters/ZAPDTR/archive/ee3397a365c5f350a60538c88f0643f155944836.tar.gz
zapd_sha=555cb887dcdf5b9c76fbd703a9928de8792bc3d816253696cd52c2d8f2826601
# dr_libs at the commit 2Ship's CMakeLists pins, as one archive (its git clone pulls ~100 MB of test submodules)
drlibs_url=https://github.com/mackron/dr_libs/archive/da35f9d6c7374a95353fd1df1d394d44ab66cf01.tar.gz
drlibs_sha=2704d347f480ca1bc92233fb01747e4550cc8031735b6ea62ca9990ebb8851ae

nso_need() {
    for c in cc c++ make cmake ninja git pkg-config python3; do have "$c"; done
    if command -v pkg-config >/dev/null 2>&1; then
        for m in sdl2 libzip nlohmann_json tinyxml2 spdlog libpng ogg vorbis opus opusfile; do
            pkg-config --exists "$m" || need="$need $m-dev"
        done
    fi
    if command -v cc >/dev/null 2>&1; then
        chk GL/gl.h '' -lGL OpenGL-dev
        chk X11/Xlib.h '' -lX11 X11-dev
        chk zlib.h '' -lz zlib-dev
        chk bzlib.h '' -lbz2 bzip2-dev
    fi
}

nso_build() {
    fetch "$lus_url" "$lus_sha" "$tmp/src/libultraship"
    fetch "$otrx_url" "$otrx_sha" "$tmp/src/OTRExporter"
    fetch "$zapd_url" "$zapd_sha" "$tmp/src/ZAPDTR"
    fetch "$drlibs_url" "$drlibs_sha" "$tmp/dr_libs"
    ln -s "$rom" "$tmp/src/mm/baserom.z64"
    nice -n 10 make -C "$tmp/nso/systems/n64/2s2h" MM="$tmp/src" JOBS="$jobs" \
        CMAKE_EXTRA="-DFETCHCONTENT_SOURCE_DIR_DR_LIBS=$tmp/dr_libs"
    nice -n 10 ninja -C "$tmp/src/build-nso" -j"$jobs" ExtractAssets
    rm -f "$tmp/src/mm/baserom.z64"
    /bin/cp -f "$tmp/src/mm/mm.o2r" "$tmp/src/mm/2ship.o2r" "$tmp/src/build-nso/mm/lib2shipmod.so" "$tmp/out/"
}
