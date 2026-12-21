/* nes.h - STB-style NES system module */
#ifndef NES_H
#define NES_H

#include "nso.h"
#include "sfx.h"

extern PlatformEntry nes_platform;
extern GameEntry     nes_games[];
extern const int     nes_game_count;

#endif /* NES_H */

#ifdef NES_IMPLEMENTATION
#ifndef NES_IMPLEMENTATION_ONCE
#define NES_IMPLEMENTATION_ONCE

#include "launch.h"

PlatformEntry nes_platform = {
    .id = "nes",
    .name = "NES",
    .imagePath = "systems/nes/assets/nes.png",
    .orient = SLOT_ORIENT_JAPAN,
    .openSoundPath = "systems/nes/assets/nes_open.ogg",
};

GameEntry nes_games[] = {
    {   /* PC Ports builds this module from the user's verified ROM. */
        .title = "Super Mario Bros",
        .boxartPath = "systems/nes/games/smbr/smb.png",
        .dir = "systems/nes/games/smbr",
        .binary = "libsmbrmod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/smbr/saves",
        .embeddedModule = true,
    },
    {
        .title = "Contra",
        .boxartPath = "systems/nes/games/contra/contra.png",
        .dir = "systems/nes/games/contra",
        .binary = "libcontramod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/contra/saves",
        .embeddedModule = true,
    },
    {
        .title = "Mega Man",
        .boxartPath = "systems/nes/games/megaman/mm1.png",
        .dir = "systems/nes/games/megaman",
        .binary = "libmegamanmod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/megaman/saves",
        .embeddedModule = true,
    },
    {
        .title = "Mega Man 2",
        .boxartPath = "systems/nes/games/megaman2/mm2.png",
        .dir = "systems/nes/games/megaman2",
        .binary = "libmegaman2mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/megaman2/saves",
        .embeddedModule = true,
    },
    {
        .title = "Mega Man 3",
        .boxartPath = "systems/nes/games/megaman3/mm3.png",
        .dir = "systems/nes/games/megaman3",
        .binary = "libmegaman3mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/megaman3/saves",
        .embeddedModule = true,
    },
    {
        .title = "Mega Man 4",
        .boxartPath = "systems/nes/games/megaman4/mm4.png",
        .dir = "systems/nes/games/megaman4",
        .binary = "libmegaman4mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/megaman4/saves",
        .embeddedModule = true,
    },
    {
        .title = "Mega Man 5",
        .boxartPath = "systems/nes/games/megaman5/mm5.png",
        .dir = "systems/nes/games/megaman5",
        .binary = "libmegaman5mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/megaman5/saves",
        .embeddedModule = true,
    },
    {
        .title = "Mega Man 6",
        .boxartPath = "systems/nes/games/megaman6/mm6.png",
        .dir = "systems/nes/games/megaman6",
        .binary = "libmegaman6mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/megaman6/saves",
        .embeddedModule = true,
    },
    {
        .title = "Ninja Gaiden",
        .boxartPath = "systems/nes/games/ninjagaiden/ng.png",
        .dir = "systems/nes/games/ninjagaiden",
        .binary = "libninjagaidenmod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/ninjagaiden/saves",
        .embeddedModule = true,
    },
    {
        .title = "Ninja Gaiden 2",
        .boxartPath = "systems/nes/games/ninjagaiden2/ng2.png",
        .dir = "systems/nes/games/ninjagaiden2",
        .binary = "libninjagaiden2mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/ninjagaiden2/saves",
        .embeddedModule = true,
    },
    {
        .title = "Ninja Gaiden 3",
        .boxartPath = "systems/nes/games/ninjagaiden3/ng3.png",
        .dir = "systems/nes/games/ninjagaiden3",
        .binary = "libninjagaiden3mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/ninjagaiden3/saves",
        .embeddedModule = true,
    },
    {
        .title = "Super C",
        .boxartPath = "systems/nes/games/superc/superc.png",
        .dir = "systems/nes/games/superc",
        .binary = "libsupercmod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/superc/saves",
        .embeddedModule = true,
    },
    {
        .title = "Abadox",
        .boxartPath = "systems/nes/games/abadox/abadox.png",
        .dir = "systems/nes/games/abadox",
        .binary = "libabadoxmod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/abadox/saves",
        .embeddedModule = true,
    },
    {
        .title = "1942",
        .boxartPath = "systems/nes/games/1942/1942.png",
        .dir = "systems/nes/games/1942",
        .binary = "lib1942mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/1942/saves",
        .embeddedModule = true,
    },
    {
        .title = "Galaga",
        .boxartPath = "systems/nes/games/galaga/galaga.png",
        .dir = "systems/nes/games/galaga",
        .binary = "libgalagamod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/galaga/saves",
        .embeddedModule = true,
    },
    {
        .title = "Magic Carpet",
        .boxartPath = "systems/nes/games/magiccarpet/magiccarpet.png",
        .dir = "systems/nes/games/magiccarpet",
        .binary = "libmagiccarpetmod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/magiccarpet/saves",
        .embeddedModule = true,
    },
    {
        .title = "Gradius",
        .boxartPath = "systems/nes/games/gradius/gradius.png",
        .dir = "systems/nes/games/gradius",
        .binary = "libgradiusmod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/gradius/saves",
        .embeddedModule = true,
    },
    {
        .title = "Super Mario Bros. 3",
        .boxartPath = "systems/nes/games/smb3/smb3.png",
        .dir = "systems/nes/games/smb3",
        .binary = "libsmb3mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/smb3/saves",
        .embeddedModule = true,
    },
    {
        .title = "Super Mario Bros. 2",
        .boxartPath = "systems/nes/games/smb2/smb2.png",
        .dir = "systems/nes/games/smb2",
        .binary = "libsmb2mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/smb2/saves",
        .embeddedModule = true,
    },
    {
        .title = "Batman: Return of the Joker",
        .boxartPath = "systems/nes/games/batmanjoker/batmanjoker.png",
        .dir = "systems/nes/games/batmanjoker",
        .binary = "libbatmanjokermod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/batmanjoker/saves",
        .embeddedModule = true,
    },
    {
        .title = "Alpha Mission",
        .boxartPath = "systems/nes/games/alpha/alpha.png",
        .dir = "systems/nes/games/alpha",
        .binary = "libalphamod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/alpha/saves",
        .embeddedModule = true,
    },
    {
        .title = "Tiger-Heli",
        .boxartPath = "systems/nes/games/tigerheli/tigerheli.png",
        .dir = "systems/nes/games/tigerheli",
        .binary = "libtigerhelimod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/tigerheli/saves",
        .embeddedModule = true,
    },
    {
        .title = "Gun Smoke",
        .boxartPath = "systems/nes/games/gunsmoke/gunsmoke.png",
        .dir = "systems/nes/games/gunsmoke",
        .binary = "libgunsmokemod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/gunsmoke/saves",
        .embeddedModule = true,
    },
    {
        .title = "Battletoads",
        .boxartPath = "systems/nes/games/battletoads/battletoads.png",
        .dir = "systems/nes/games/battletoads",
        .binary = "libbattletoadsmod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/battletoads/saves",
        .embeddedModule = true,
    },
    {
        .title = "Battletoads Double Dragon",
        .boxartPath = "systems/nes/games/btdd/btdd.png",
        .dir = "systems/nes/games/btdd",
        .binary = "libbtddmod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/btdd/saves",
        .embeddedModule = true,
    },
    {
        .title = "Castlevania",
        .boxartPath = "systems/nes/games/castlevania/castlevania.png",
        .dir = "systems/nes/games/castlevania",
        .binary = "libcastlevaniamod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/castlevania/saves",
        .embeddedModule = true,
    },
    {
        .title = "Castlevania II: Simon's Quest",
        .boxartPath = "systems/nes/games/castlevania2/castlevania2.png",
        .dir = "systems/nes/games/castlevania2",
        .binary = "libcv2mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/castlevania2/saves",
        .embeddedModule = true,
    },
    {
        .title = "Castlevania III: Dracula's Curse",
        .boxartPath = "systems/nes/games/castlevania3/castlevania3.png",
        .dir = "systems/nes/games/castlevania3",
        .binary = "libcv3mod.so",
        .orient = SLOT_ORIENT_INHERIT,
        .stateDir = "systems/nes/games/castlevania3/saves",
        .embeddedModule = true,
    },
};

const int nes_game_count = (int)(sizeof(nes_games) / sizeof(nes_games[0]));

const char *GetDataPath(const char *relativePath);

static void Nes_PlayOpenSound(void)
{
    Sfx_Play((SfxId)SFX_NES);
}

#endif /* NES_IMPLEMENTATION_ONCE */
#endif /* NES_IMPLEMENTATION */
