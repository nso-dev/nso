/* sysmod.h - loads each installed system's own module library (systems/<id>/lib<id>core.so) and
 * reads the data descriptor it exports (sdk/nsomod.h, nsomod_system(): theme colors, music catalog,
 * controller line art, audio adapter). NSO includes no system files; a system whose library is
 * missing contributes nothing. Loaded once at startup, after the systems are discovered (SysMod_LoadAll in main.c). */
#ifndef NSO_SYSMOD_H
#define NSO_SYSMOD_H

#include <dlfcn.h>
#include <stdio.h>
#include "../sdk/nsomod.h"

#define SYSMOD_MAX 16
static const NsomodSystemDesc *sysMods[SYSMOD_MAX];
static int sysModCount;
static void *sysModHandles[SYSMOD_MAX];
static const NsomodControllerDesc *sysModControllers[SYSMOD_MAX];

/* SysMod_LoadAll() is in main.c, after the systems[] discovery. */

static const NsomodSystemDesc *SysMod_Find(const char *id) {
    for (int i = 0; i < sysModCount; i++)
        if (sysMods[i]->id && !strcmp(sysMods[i]->id, id)) return sysMods[i];
    return NULL;
}

static const NsomodControllerDesc *SysMod_Controller(const char *id) {
    for (int i = 0; id && i < sysModCount; i++)
        if (sysMods[i]->id && !strcmp(sysMods[i]->id, id)) return sysModControllers[i];
    return NULL;
}

#define NSOMOD_MODULES_UNLOADED_ENTRY "nsomod_modules_unloaded"

typedef void (*nsomod_modules_unloaded_fn)(void);

/* Close a game module and let the shared system cores drop references to
 * anything that was actually unloaded. */
static void SysMod_CloseModule(void *so)
{
    dlclose(so);
    for (int i = 0; i < sysModCount; i++) {
        nsomod_modules_unloaded_fn cleanup =
            (nsomod_modules_unloaded_fn)dlsym(sysModHandles[i], NSOMOD_MODULES_UNLOADED_ENTRY);
        if (cleanup) cleanup();
    }
}

/* The audio adapter of the system that provides one (NES), or NULL. */
static const NsomodSystemDesc *SysMod_AudioAdapter(void) {
    for (int i = 0; i < sysModCount; i++)
        if (sysMods[i]->audio_bind && sysMods[i]->audio_read) return sysMods[i];
    return NULL;
}

#endif /* NSO_SYSMOD_H */
