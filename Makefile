CC ?= cc
CFLAGS := -std=c23 -Wall -Wextra -Isrc -Wextra -Werror -O3
SRC := src/main.c src/menu_launcher.c src/n64pad.c src/jspad.c
HDRS := src/nso.h src/launch.h src/scrape.h src/systems/nes.h src/systems/snes.h \
	src/systems/n64.h src/systems/gamecube.h src/systems/megadrive.h src/savestate.h src/repos.h src/lang.h src/order.h \
	src/embed.h src/sfx.h src/menu_launcher.h systems/nsomod.h src/sort.h src/sortpanel.h src/gridlayout.h
HDRS += src/gamesel.h src/gamesel_ui.h src/hide.h src/fav.h src/covers.h src/sneslist.h src/syslist.h
HDRS += src/status.h src/statuspanel.h src/enteranim.h src/rewindanim.h src/rewind.h src/crtgeom.h src/crtparams.h src/n64pad.h
HDRS += src/update.h src/padmap.h src/padui.h src/jspad.h src/version.h src/version_ui.h src/sysstatus.h
HDRS += src/romid.h src/catpick.h src/portget.h src/portsrc.h src/portset.h
# built into nso (portsrc.h): the PC Ports tab builds SM64 and Star Fox 64 from them on the user's machine
HDRS += systems/nsomod.h systems/n64/sm64/Makefile systems/n64/sm64/sm64mod.c systems/n64/sm64/sm64glue.c systems/n64/sm64/reloc.h systems/n64/sm64/nso-build.sh
HDRS += systems/n64/starship/Makefile systems/n64/starship/starshipmod.cpp systems/n64/starship/addpic.sh systems/n64/starship/nso-build.sh
HDRS += systems/n64/spaghettikart/Makefile systems/n64/spaghettikart/spaghettimod.cpp systems/n64/spaghettikart/addpic.sh
HDRS += systems/n64/spaghettikart/nsoheap.cpp systems/n64/spaghettikart/nsoheap.h systems/n64/spaghettikart/heap.syms
HDRS += systems/n64/spaghettikart/nso_noextern.h
HDRS += systems/n64/spaghettikart/nso-build.sh
HDRS += systems/n64/2s2h/Makefile systems/n64/2s2h/nso-build.sh systems/nsorw.cpp systems/nsorw.h
HDRS += systems/nes/smbr/nso-build.sh

ifeq ($(OS),Windows_NT)
WINCC := $(CC)
else
WINCC := x86_64-w64-mingw32-gcc
endif
# `make windows CC=...` overrides the cross compiler.
ifeq ($(origin CC),command line)
WINCC := $(CC)
endif

.PHONY: all linux windows embed check test clean release port-assets

all: linux

linux: nso nso-norumble.so

# Shared raylib (systems/nsomod.h): nso links raylib whole and exports raylib's API (and only it), so
# a port module calls NSO's own raylib / rlgl in NSO's GL context without linking raylib itself.
RAYLIB_INC ?= /usr/local/include
RAYLIB_DYNLIST := build-release/raylib.dynlist
RAYLIB_WHOLE := -Wl,--whole-archive -lraylib -Wl,--no-whole-archive
RAYLIB_EXPORT := -Wl,--dynamic-list=$(RAYLIB_DYNLIST)

$(RAYLIB_DYNLIST): tools/raylib-dynlist.sh $(RAYLIB_INC)/raylib.h $(RAYLIB_INC)/rlgl.h
	mkdir -p build-release
	sh tools/raylib-dynlist.sh $@ $(RAYLIB_INC)/raylib.h $(RAYLIB_INC)/rlgl.h

nso: $(SRC) $(HDRS) $(RAYLIB_DYNLIST)
	$(CC) $(CFLAGS) -pthread -o nso $(SRC) $(RAYLIB_WHOLE) $(RAYLIB_EXPORT) -lm -ldl -lX11 -lXtst -lXext

# Self-contained binary: NSO UI assets (fonts, system cards, icons, UI
# sounds) are embedded; scrapable game box arts/covers are not. raylib is
# linked statically. glibc, OpenGL and X11 stay dynamic. Dev `nso` is unchanged.
RELEASE_OPTIONAL_ASSETS := assets/images/n64_controller.png
RELEASE_ASSETS := 	assets/fonts/NotoSansCJKkr-Regular.otf 	assets/fonts/SymbolsNerdFont-Regular.ttf 	assets/fonts/LICENSE-NotoSansCJK.txt 	assets/fonts/LICENSE-NerdFonts.txt 		assets/images/ui/download.png 	assets/images/ui/gamecube-lines.png 	assets/images/ui/gear.png 	assets/images/ui/gear1.png 	assets/images/ui/pad-gamecube.png 	assets/images/ui/pad-n64.png 	assets/images/ui/pad-nes.png 	assets/images/ui/pad-snes.png 	assets/images/systems/nes/nes.png 	assets/images/systems/snes/snes.png 	assets/images/systems/n64/n64.png 	assets/images/systems/gamecube/gamecube.png 	assets/images/systems/megadrive/megadrive.png 	assets/data/snes-titles.txt 	assets/data/gamecube-titles.txt 	assets/data/megadrive-titles.txt 	assets/sounds/navigate.ogg 	assets/sounds/click.ogg 	assets/sounds/pluck.ogg 	assets/sounds/coin.ogg 	assets/sounds/audio.ogg 	assets/sounds/snes_open.wav 	assets/sounds/nes_open.wav 	shaders/crtgeom.glsl

RELEASE_LIBS := -L/usr/local/lib -Wl,-Bstatic $(RAYLIB_WHOLE) -Wl,-Bdynamic $(RAYLIB_EXPORT) -lGL -lX11 -lXtst -lXext -lm -ldl -lpthread

build-release/assets.pack: Makefile tools/pack-assets.py $(RELEASE_ASSETS) $(wildcard $(RELEASE_OPTIONAL_ASSETS))
	mkdir -p build-release
	python3 tools/pack-assets.py $@ $(RELEASE_ASSETS) $(wildcard $(RELEASE_OPTIONAL_ASSETS))

build-release/assets-pack.o: tools/assets-pack.S build-release/assets.pack
	$(CC) -c -o $@ tools/assets-pack.S

VERSION ?= 0.2.2
RELEASE_NAME := nso-$(VERSION)-linux-x86_64
SMBR_SOURCE_ASSET := dist/ports/nso-smbr-source.tar.gz
SMBR_SOURCE_FILES := LICENSE core/apu.c core/ppu.c core/sha1.c core/smb.c core/smb.h core/smb_code.c core/smb_const.h core/state.c include/nsomod.h module/export.map module/nsomod.c module/raylib.h nobuild.c tools/romsha.c

release: port-assets dist/$(RELEASE_NAME).tar.gz

dist/nso: $(SRC) $(HDRS) src/assetpack.c src/assetpack.h build-release/assets-pack.o $(RAYLIB_DYNLIST) $(SMBR_SOURCE_ASSET) $(SMBR_SOURCE_ASSET).sha256
	mkdir -p dist
	$(CC) $(CFLAGS) -DNSO_RELEASE -DNSO_VERSION=\"$(VERSION)\" -DNSO_SMBR_SOURCE_SHA256=\"$(shell sha256sum $(SMBR_SOURCE_ASSET) | cut -d' ' -f1)\" -pthread -o dist/nso $(SRC) src/assetpack.c 		build-release/assets-pack.o $(RELEASE_LIBS)

# mupen64plus (the N64 ROMs), third-party, GPL-2.0-or-later: mupen64plus-core, -ui-console,
# -audio-sdl, -input-sdl and -rsp-hle (github.com/mupen64plus) and the GLideN64 video plugin
# (github.com/gonetz/GLideN64), each its own git checkout at the repo root like mednafen/.
# `make mupen64plus` builds them in place (NSO's dev build runs them from there).
MUPEN_API := $(CURDIR)/mupen64plus-core/src/api
MUPEN_BIN := mupen64plus-ui-console/projects/unix/mupen64plus mupen64plus-core/projects/unix/libmupen64plus.so.2 \
	GLideN64/build/plugin/Release/mupen64plus-video-GLideN64.so mupen64plus-audio-sdl/projects/unix/mupen64plus-audio-sdl.so \
	mupen64plus-input-sdl/projects/unix/mupen64plus-input-sdl.so mupen64plus-rsp-hle/projects/unix/mupen64plus-rsp-hle.so
MUPEN_DATA := mupen64plus-core/data/mupen64plus.ini mupen64plus-core/data/font.ttf \
	mupen64plus-input-sdl/data/InputAutoCfg.ini GLideN64/ini/GLideN64.custom.ini

.PHONY: mupen64plus
mupen64plus:
	$(MAKE) -C mupen64plus-core/projects/unix all
	for p in ui-console audio-sdl input-sdl rsp-hle; do $(MAKE) -C mupen64plus-$$p/projects/unix all APIDIR=$(MUPEN_API) || exit 1; done
	cmake -S GLideN64/src -B GLideN64/build -DMUPENPLUSAPI=On -DCMAKE_BUILD_TYPE=Release
	cmake --build GLideN64/build --parallel

# Release layout: mupen64plus/ next to nso (src/main.c NsoBundledMupen): the front end, the core,
# the plugins, data/ and every project's license.
build-release/mupen64plus: $(MUPEN_BIN) $(MUPEN_DATA)
	rm -rf $@ && mkdir -p $@/data $@/LICENSES
	cp -f $(MUPEN_BIN) $@/
	cp -f $(MUPEN_DATA) $@/data/
	for p in core ui-console audio-sdl input-sdl rsp-hle; do cp -f mupen64plus-$$p/LICENSES $@/LICENSES/mupen64plus-$$p.txt; done
	cp -f GLideN64/LICENSE $@/LICENSES/GLideN64.txt

# Layout: nso, the bundled Mednafen, the bundled mupen64plus/ folder and nso-norumble.so (LD_PRELOAD
# when Rumble is off). Mednafen is built out-of-tree; copy the binary to
# build-release/mednafen first (see the release notes).
dist/$(RELEASE_NAME).tar.gz: dist/nso nso-norumble.so README.md CHANGELOG.md build-release/mupen64plus
	@test -x build-release/mednafen || { echo "make release: missing build-release/mednafen"; exit 1; }
	mkdir -p dist/$(RELEASE_NAME)
	cp -f dist/nso nso-norumble.so build-release/mednafen README.md CHANGELOG.md dist/$(RELEASE_NAME)/
	rm -rf dist/$(RELEASE_NAME)/mupen64plus && cp -rf build-release/mupen64plus dist/$(RELEASE_NAME)/
	chmod +x dist/$(RELEASE_NAME)/nso dist/$(RELEASE_NAME)/mednafen
	tar -C dist -czf $@ $(RELEASE_NAME)
	@echo "Wrote $@"

# PC Ports build from the user's ROM (src/portget.h). The SMBR source asset is source-only:
# the ROM is never included. Attach both it and the main NSO tarball to the vVERSION release;
# NSO downloads the verified archive and compiles systems/nes/smbr/libsmbrmod.so on the user's PC.
# The archive is an allowlist so ignored ROMs, .git data and build products cannot enter the release.
PORT_ASSETS := $(SMBR_SOURCE_ASSET) $(SMBR_SOURCE_ASSET).sha256
port-assets: $(PORT_ASSETS)

$(SMBR_SOURCE_ASSET): $(addprefix repos/nes/smbr/,$(SMBR_SOURCE_FILES))
	@test -f repos/nes/smbr/nobuild.c || { echo "make port-assets: missing repos/nes/smbr"; exit 1; }
	mkdir -p dist/ports
	tar -C repos/nes -czf $@ $(addprefix smbr/,$(SMBR_SOURCE_FILES))
	@echo "Wrote $@"

$(SMBR_SOURCE_ASSET).sha256: $(SMBR_SOURCE_ASSET)
	sha256sum $< > $@
	@echo "Wrote $@"

# Preloaded into external games when Rumble is off (src/norumble.c).
nso-norumble.so: src/norumble.c
	$(CC) $(CFLAGS) -shared -fPIC -o $@ $<

# In-process modules: SMBR is built from the user's ROM through PC Ports; Mega Man 3
# (repos/nes/mm3-recomp), SMW, Star Fox SNES recomp, sm64ex, and AeroGauge
# (repos/n64/aerogauge-recomp, which carries its NSO adapter), and Star Fox 64
# (Starship, systems/n64/starship). Mario Kart 64 (systems/n64/spaghettikart) is built only by its
# nso-build.sh (PC Ports tab), which patches a clean pinned source first.
embed:
	$(MAKE) -C systems/nes/mm3
	$(MAKE) -C systems/snes/smw
	cmake -S repos/snes/starfox-recomp -B repos/snes/starfox-recomp/build -DCMAKE_BUILD_TYPE=Release
	cmake --build repos/snes/starfox-recomp/build --target StarFoxNSOMod --parallel
	$(MAKE) -C systems/n64/sm64 install
	$(MAKE) -C systems/n64/starship install
	cmake -S repos/n64/aerogauge-recomp -B repos/n64/aerogauge-recomp/build -DCMAKE_BUILD_TYPE=Release
	cmake --build repos/n64/aerogauge-recomp/build --target aerogauge_nso --parallel

# Build SoH from source so Zelda's NSO save-state bridge is present.
soh-nso:
	cmake -S repos/n64/soh-src -B repos/n64/soh-src/build-cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
	cmake --build repos/n64/soh-src/build-cmake --target soh GenerateSohOtr --parallel 4
	cmake -E copy_if_different repos/n64/soh-src/build-cmake/soh/soh.o2r repos/n64/soh/soh.o2r

windows:
	$(WINCC) $(CFLAGS) -o nso.exe $(SRC) -lraylib -lopengl32 -lgdi32 -lwinmm -lpthread

# Unit tests only: headless, audio muted (no sound device is opened).
check: export SDL_AUDIODRIVER = dummy
check: export PULSE_SERVER = none
check: export ALSA_CONFIG_PATH = /dev/null
check: src/scrape_test.c src/scrape.h src/savestate_test.c src/savestate.h \
		src/repos_test.c src/repos.h tools/repo_sync.sh src/lang_test.c src/lang.h \
		src/launch_test.c src/launch.h src/input_test.c src/nso.h src/n64pad.h \
		src/order_test.c src/order.h src/gridlayout_test.c src/gridlayout.h src/embed_test.c src/embed.h systems/nsomod.h \
		src/sfx_test.c src/sfx.h src/sort_test.c src/sort.h src/catalog_test.c src/systems/nes.h \
		src/systems/snes.h src/systems/n64.h src/systems/gamecube.h src/systems/megadrive.h \
		systems/n64/sm64/reloc_test.c systems/n64/sm64/reloc.h src/padmap_test.c src/padmap.h \
		src/version_test.c src/version.h src/version_scan_test.c src/sysstatus_test.c src/sysstatus.h \
		src/update_test.c src/update.h
	mkdir -p tests
	$(CC) $(CFLAGS) -o tests/scrape_test src/scrape_test.c
	./tests/scrape_test
	$(CC) $(CFLAGS) -o tests/romid_test src/romid_test.c
	./tests/romid_test
	$(CC) $(CFLAGS) -o tests/update_test src/update_test.c
	./tests/update_test
	$(CC) $(CFLAGS) -o tests/savestate_test src/savestate_test.c
	./tests/savestate_test
	$(CC) $(CFLAGS) -o tests/repos_test src/repos_test.c
	./tests/repos_test
	$(CC) $(CFLAGS) -o tests/portget_test src/portget_test.c
	./tests/portget_test
	$(CC) $(CFLAGS) -o tests/lang_test src/lang_test.c
	./tests/lang_test
	$(CC) $(CFLAGS) -o tests/launch_test src/launch_test.c -lm
	./tests/launch_test
	$(CC) $(CFLAGS) -o tests/input_test src/input_test.c
	./tests/input_test
	$(CC) $(CFLAGS) -o tests/order_test src/order_test.c
	./tests/order_test
	$(CC) $(CFLAGS) -o tests/gridlayout_test src/gridlayout_test.c -lm
	./tests/gridlayout_test
	$(CC) $(CFLAGS) -o tests/sort_test src/sort_test.c
	./tests/sort_test
	$(CC) $(CFLAGS) -o tests/catalog_test src/catalog_test.c
	./tests/catalog_test
	$(CC) $(CFLAGS) -o tests/gamesel_test src/gamesel_test.c
	./tests/gamesel_test
	$(CC) $(CFLAGS) -o tests/sneslist_test src/sneslist_test.c
	./tests/sneslist_test
	$(CC) $(CFLAGS) -o tests/hide_test src/hide_test.c
	./tests/hide_test
	$(CC) $(CFLAGS) -o tests/fav_test src/fav_test.c
	./tests/fav_test
	$(CC) $(CFLAGS) -o tests/covers_test src/covers_test.c
	./tests/covers_test
	$(CC) $(CFLAGS) -o tests/coverreveal_test src/coverreveal_test.c
	./tests/coverreveal_test
	$(CC) $(CFLAGS) -o tests/status_test src/status_test.c
	./tests/status_test
	$(CC) $(CFLAGS) -o tests/sysstatus_test src/sysstatus_test.c
	./tests/sysstatus_test
	$(CC) $(CFLAGS) -o tests/enteranim_test src/enteranim_test.c -lm
	./tests/enteranim_test
	$(CC) $(CFLAGS) -o tests/rewindanim_test src/rewindanim_test.c -lm
	./tests/rewindanim_test
	$(CC) $(CFLAGS) -o tests/hideanim_test src/hideanim_test.c -lm
	./tests/hideanim_test
	$(CC) $(CFLAGS) -o tests/embed_test src/embed_test.c -lm
	./tests/embed_test
	$(CC) $(CFLAGS) -fPIC -shared -o tests/sharedrl_testmod.so src/sharedrl_testmod.c
	# linked as dist/nso is (static raylib, its API exported); the dev nso uses libraylib.so if there is one
	$(CC) $(CFLAGS) -pthread -o tests/sharedrl_test src/sharedrl_test.c $(RELEASE_LIBS)
	./tests/sharedrl_test ./tests/sharedrl_testmod.so
	nm -D --defined-only tests/sharedrl_test | grep -qw rlDrawRenderBatchActive   # exports rlgl
	nm -D --defined-only tests/sharedrl_test | grep -qw LoadRenderTexture         # and raylib
	! nm -D --defined-only tests/sharedrl_test | grep -qw main                    # and nothing of its own
	$(CC) $(CFLAGS) -o tests/sfx_test src/sfx_test.c -lraylib -lm
	./tests/sfx_test
	$(CC) $(CFLAGS) -o tests/sm64reloc_test systems/n64/sm64/reloc_test.c
	./tests/sm64reloc_test
	$(CC) $(CFLAGS) -o tests/padmap_test src/padmap_test.c
	./tests/padmap_test
	$(CC) $(CFLAGS) -o tests/crtparams_test src/crtparams_test.c -lm
	./tests/crtparams_test
	$(CC) $(CFLAGS) -o tests/portset_test src/portset_test.c
	./tests/portset_test
	$(CC) $(CFLAGS) -o tests/version_test src/version_test.c
	./tests/version_test
	$(CC) $(CFLAGS) -o tests/version_scan_test src/version_scan_test.c
	./tests/version_scan_test

check: src/gamesel_test.c src/gamesel.h tools/game_install.sh src/sneslist_test.c src/sneslist.h src/syslist.h assets/data/snes-titles.txt assets/data/gamecube-titles.txt assets/data/megadrive-titles.txt src/hide_test.c src/hide.h src/fav_test.c src/fav.h src/covers_test.c src/covers.h src/coverreveal_test.c src/coverreveal.h
check: src/romid_test.c src/romid.h src/catpick.h src/portget_test.c src/portget.h
check: $(RAYLIB_DYNLIST) src/sharedrl_test.c src/sharedrl_testmod.c
check: src/crtparams_test.c src/crtparams.h src/portset_test.c src/portset.h src/status_test.c src/status.h src/sysstatus_test.c src/sysstatus.h src/enteranim_test.c src/enteranim.h src/rewindanim_test.c src/rewindanim.h src/hideanim_test.c src/hideanim.h

# Tests, then build and open NSO on DISPLAY=:1 (a copy already open there is closed first).
test: check nso nso-norumble.so
	@for p in $$(pgrep -x nso); do \
		if tr '\0' '\n' < /proc/$$p/environ 2>/dev/null | grep -qx 'DISPLAY=:1'; then kill $$p; fi; \
	done; sleep 1
	DISPLAY=:1 setsid nohup ./nso >/dev/null 2>&1 </dev/null &

clean:
	rm -f nso nso.exe nso-norumble.so tests/scrape_test tests/romid_test tests/update_test tests/savestate_test tests/repos_test tests/portget_test tests/lang_test tests/launch_test tests/input_test tests/order_test tests/gridlayout_test tests/embed_test tests/sfx_test tests/sm64reloc_test tests/sort_test tests/catalog_test tests/gamesel_test tests/sneslist_test tests/hide_test tests/fav_test tests/covers_test tests/coverreveal_test tests/status_test tests/enteranim_test tests/rewindanim_test tests/hideanim_test tests/padmap_test tests/crtparams_test tests/portset_test tests/version_test tests/version_scan_test tests/sysstatus_test tests/sharedrl_test tests/sharedrl_testmod.so
	rm -rf build-release dist/nso

.PHONY: embed soh-nso windows test clean release
