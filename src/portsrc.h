/* portsrc.h - NSO's module adapters and build recipes embedded in nso. The PC Ports tab
 * writes them to a staging folder and compiles build ports locally from their checked source
 * archive and the user's ROM. */
#ifndef NSO_PORTSRC_H
#define NSO_PORTSRC_H

#include <stddef.h>
#include <string.h>

typedef struct {
    const char *path;   /* relative to the staging folder */
    const unsigned char *data;
    size_t size;
} PortSrcFile;

typedef struct {
    const char *id;       /* PortAsset.id */
    const char *recipe;   /* its nso-build.sh, relative to the staging folder */
    const PortSrcFile *files;
    int count;
} PortSrc;

static const unsigned char portsrc_api[] = {
#embed "../systems/nsomod.h"
};

/* SMBR source is downloaded from its pinned repository only on request; its small build recipe is embedded. */
static const unsigned char portsrc_smbr_recipe[] = {
#embed "../systems/nes/smbr/nso-build.sh"
};
static const PortSrcFile portsrc_smbr[] = {
    { "systems/nes/smbr/nso-build.sh", portsrc_smbr_recipe, sizeof(portsrc_smbr_recipe) },
    { "systems/nsomod.h", portsrc_api, sizeof(portsrc_api) },
};

#define PORTSRC_N(a) ((int)(sizeof(a) / sizeof((a)[0])))
static const PortSrc portsrcs[] = {
    { "smbr", "systems/nes/smbr/nso-build.sh", portsrc_smbr, PORTSRC_N(portsrc_smbr) },
};

/* The sources of the build port with this PortAsset id, or NULL. */
static const PortSrc *PortSrc_For(const char *id)
{
    for (int i = 0; id && i < PORTSRC_N(portsrcs); i++)
        if (strcmp(portsrcs[i].id, id) == 0) return &portsrcs[i];
    return NULL;
}

#endif /* NSO_PORTSRC_H */
