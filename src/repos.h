/* repos.h - the PC Ports list: the ports NSO can get ready (portget.h does the work), per system.
 * Pure data and one lookup; unit-tested in repos_test.c. */
#ifndef NSO_REPOS_H
#define NSO_REPOS_H

typedef struct RepoEntry {
    const char *system;  /* PlatformEntry id: "nes", ... */
    const char *name;    /* label */
    const char *url;     /* optional remote repository; empty for local-only source */
    const char *dir;     /* NSO-relative install dir (= GameEntry.dir) */
    const char *deps;    /* dependencies */
    const char *build;   /* build script/file path */
    const char *rom;     /* ROM file path */
} RepoEntry;

extern const RepoEntry nso_repos[];
extern const int nso_repo_count;

/* Upper bound of nso_repos (statuspanel.h sizes its list with it). */
#define NSO_REPO_MAX 64

/* The ports listed for `system` (PlatformEntry id): their nso_repos indices in list order, at most
 * `max`; returns how many. */
int Repo_ListForSystem(const char *system, int *out, int max);

#endif /* NSO_REPOS_H */

#ifdef REPOS_IMPLEMENTATION
#ifndef REPOS_IMPLEMENTATION_ONCE
#define REPOS_IMPLEMENTATION_ONCE

#include <string.h>

/* PC Ports entries; a blank URL marks a source tree that must already be local. */
const RepoEntry nso_repos[] = {
    { "nes", "Super Mario Bros (SMBR)", "https://github.com/nso-dev/smbr.git",
      "systems/nes/games/smbr", "libsmbrmod.so", "", "" },
    { "nes", "Contra C Port", "",
      "systems/nes/games/contra", "libcontramod.so", "", "" },
    { "nes", "Mega Man", "",
      "systems/nes/games/megaman", "libmegamanmod.so", "", "" },
    { "nes", "Mega Man 2", "",
      "systems/nes/games/megaman2", "libmegaman2mod.so", "", "" },
    { "nes", "Mega Man 4", "",
      "systems/nes/games/megaman4", "libmegaman4mod.so", "", "" },
    { "nes", "Mega Man 5", "",
      "systems/nes/games/megaman5", "libmegaman5mod.so", "", "" },
    { "nes", "Mega Man 6", "",
      "systems/nes/games/megaman6", "libmegaman6mod.so", "", "" },
    { "nes", "Ninja Gaiden", "",
      "systems/nes/games/ninjagaiden", "libninjagaidenmod.so", "", "" },
    { "nes", "Ninja Gaiden 2", "",
      "systems/nes/games/ninjagaiden2", "libninjagaiden2mod.so", "", "" },
    { "nes", "Ninja Gaiden 3", "",
      "systems/nes/games/ninjagaiden3", "libninjagaiden3mod.so", "", "" },
    { "nes", "Super C", "",
      "systems/nes/games/superc", "libsupercmod.so", "", "" },
    { "nes", "Abadox", "",
      "systems/nes/games/abadox", "libabadoxmod.so", "", "" },
    { "nes", "1942", "",
      "systems/nes/games/1942", "lib1942mod.so", "", "" },
    { "nes", "Galaga", "",
      "systems/nes/games/galaga", "libgalagamod.so", "", "" },
    { "nes", "Magic Carpet", "",
      "systems/nes/games/magiccarpet", "libmagiccarpetmod.so", "", "" },
    { "nes", "Gradius", "",
      "systems/nes/games/gradius", "libgradiusmod.so", "", "" },
    { "nes", "Super Mario Bros. 3", "",
      "systems/nes/games/smb3", "libsmb3mod.so", "", "" },
    { "nes", "Super Mario Bros. 2", "",
      "systems/nes/games/smb2", "libsmb2mod.so", "", "" },
    { "nes", "Batman: Return of the Joker", "",
      "systems/nes/games/batmanjoker", "libbatmanjokermod.so", "", "" },
    { "nes", "Alpha Mission", "",
      "systems/nes/games/alpha", "libalphamod.so", "", "" },
    { "nes", "Tiger-Heli", "",
      "systems/nes/games/tigerheli", "libtigerhelimod.so", "", "" },
    { "nes", "Gun Smoke", "",
      "systems/nes/games/gunsmoke", "libgunsmokemod.so", "", "" },
    { "nes", "Battletoads", "",
      "systems/nes/games/battletoads", "libbattletoadsmod.so", "", "" },
    { "nes", "Battletoads Double Dragon", "",
      "systems/nes/games/btdd", "libbtddmod.so", "", "" },
    { "nes", "Castlevania", "",
      "systems/nes/games/castlevania", "libcastlevaniamod.so", "", "" },
    { "nes", "Castlevania II: Simon's Quest", "",
      "systems/nes/games/castlevania2", "libcv2mod.so", "", "" },
    { "nes", "Castlevania III: Dracula's Curse", "",
      "systems/nes/games/castlevania3", "libcv3mod.so", "", "" },
    { "nes", "Chip 'n Dale: Rescue Rangers", "",
      "systems/nes/games/chipndale", "libchipndalemod.so", "", "" },
    { "nes", "Darkwing Duck", "",
      "systems/nes/games/darkwing", "libdarkwingmod.so", "", "" },
    { "nes", "Double Dragon", "",
      "systems/nes/games/doubledragon", "libdoubledragonmod.so", "", "" },
    { "nes", "Double Dragon II: The Revenge", "",
      "systems/nes/games/doubledragon2", "libdoubledragon2mod.so", "", "" },
    { "nes", "Double Dragon III: The Sacred Stones", "",
      "systems/nes/games/doubledragon3", "libdoubledragon3mod.so", "", "" },
    { "nes", "Pac-Man", "",
      "systems/nes/games/pacman", "libpacmanmod.so", "", "" },
    { "nes", "Ms. Pac-Man", "",
      "systems/nes/games/mspacman", "libmspacmanmod.so", "", "" },
    { "nes", "Duck Hunt", "",
      "systems/nes/games/duckhunt", "libduckhuntmod.so", "", "" },
};
const int nso_repo_count = (int)(sizeof(nso_repos) / sizeof(nso_repos[0]));

int Repo_ListForSystem(const char *system, int *out, int max)
{
    int n = 0;
    if (!system || !out) return 0;
    for (int i = 0; i < nso_repo_count && n < max; i++)
        if (strcmp(nso_repos[i].system, system) == 0) out[n++] = i;
    return n;
}

#endif /* REPOS_IMPLEMENTATION_ONCE */
#endif /* REPOS_IMPLEMENTATION */
