# systems/n64/2s2h/Makefile - builds lib2shipmod.so (Majora's Mask, 2 Ship 2 Harkinian) from a
# 2Ship tree with NSO's changes (the nso-dev pin, branch nso: mm/2s2h/NsoModule.cpp, NSO's
# suspend-point code in BenPort.cpp, the 2ship_nsomod CMake target) and libultraship at nso-dev's
# nso-2s2h (NSO's hooks: Fast3D draws into NSO's GL context). The port's own CMake build
# (build-nso) compiles everything; NSO_CORE_GL: the renderer runs in raylib's OpenGL 3.3 core context.
#
#   make          configure + build the module and 2ship.o2r (the port's own assets)
#   make install  both into systems/n64/2s2h (NSO's install folder, the Majora's Mask card); mm.o2r
#                 (the game's assets, made from the ROM) stays in the save folder (n64.mm_data)
#   make clean
MM  ?= ../../../repos/n64/2s2h-src
NSO := $(abspath ../../..)
MMA := $(abspath $(MM))
BN  := $(MMA)/build-nso
CMAKE_ARGS := -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DNSO_DIR=$(NSO) \
  -DCMAKE_C_FLAGS=-DNSO_CORE_GL -DCMAKE_CXX_FLAGS=-DNSO_CORE_GL
# more -D options (nso-build.sh: dr_libs from its pinned archive)
CMAKE_EXTRA ?=
CMAKE_ARGS += $(CMAKE_EXTRA)
JOBS ?=

.PHONY: all configure install clean
all: configure
	ninja -C $(BN) $(if $(JOBS),-j$(JOBS)) 2ship_nsomod Generate2ShipOtr

configure:
	@test -f "$(MM)/CMakeLists.txt" || { echo "2s2h: missing $(MM)"; exit 1; }
	@test -f $(BN)/build.ninja || cmake -S $(MMA) -B $(BN) $(CMAKE_ARGS)

install: all
	/bin/cp -f $(BN)/mm/lib2shipmod.so lib2shipmod.so
	/bin/cp -f $(BN)/mm/2ship.o2r 2ship.o2r

clean:
	rm -rf $(BN)
