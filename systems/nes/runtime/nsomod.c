/* Shared NSO module wrapper for all NESRecomp cycle ports.
 * Per-game metadata (NESCORE_CYC_GAME, NESCORE_CYC_ASSETS,
 * NESCORE_CYC_ASSETS_LEN, NESCORE_CYC_HEADER, NESCORE_CYC_ROM_DESC,
 * NESCORE_CYC_STATE_MAGIC, and optional GLUE_SNAP_SIZE) is passed via -D
 * flags by systems/nes/build.c. */
#define _GNU_SOURCE
#include "nescore_cyc.h"
