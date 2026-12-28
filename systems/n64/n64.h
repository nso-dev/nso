/* n64.h - STB-style N64 system module: platform entry and game catalog. */
#ifndef N64_H
#define N64_H

#include "nso.h"

extern PlatformEntry n64_platform;
extern GameEntry     n64_games[];
extern const int     n64_game_count;

#endif /* N64_H */

#ifdef N64_IMPLEMENTATION
#ifndef N64_IMPLEMENTATION_ONCE
#define N64_IMPLEMENTATION_ONCE

PlatformEntry n64_platform = {
    .id = "n64",
    .name = "N64",
    .imagePath = "systems/n64/assets/n64.png",
    .orient = SLOT_ORIENT_USA,   /* wide US covers; a tall cover sets its own orient */
};

GameEntry n64_games[] = {
    {
        .title = "Super Mario 64",
        .boxartPath = "systems/n64/games/sm64/sm64.png",
        .dir = "systems/n64/games/sm64",
        .binary = "libsm64mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/n64/games/sm64/saves",
        .embeddedModule = true,
    },
};

const int n64_game_count = (int)(sizeof(n64_games) / sizeof(n64_games[0]));

#endif /* N64_IMPLEMENTATION_ONCE */
#endif /* N64_IMPLEMENTATION */
