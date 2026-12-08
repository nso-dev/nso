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

/* Super Mario 64 (sm64ex) */
static const unsigned char portsrc_sm64_makefile[] = {
#embed "../systems/n64/sm64/Makefile"
};
static const unsigned char portsrc_sm64_mod[] = {
#embed "../systems/n64/sm64/sm64mod.c"
};
static const unsigned char portsrc_sm64_glue[] = {
#embed "../systems/n64/sm64/sm64glue.c"
};
static const unsigned char portsrc_sm64_reloc[] = {
#embed "../systems/n64/sm64/reloc.h"
};
static const unsigned char portsrc_sm64_recipe[] = {
#embed "../systems/n64/sm64/nso-build.sh"
};
static const PortSrcFile portsrc_sm64[] = {
    { "systems/n64/sm64/Makefile", portsrc_sm64_makefile, sizeof(portsrc_sm64_makefile) },
    { "systems/n64/sm64/sm64mod.c", portsrc_sm64_mod, sizeof(portsrc_sm64_mod) },
    { "systems/n64/sm64/sm64glue.c", portsrc_sm64_glue, sizeof(portsrc_sm64_glue) },
    { "systems/n64/sm64/reloc.h", portsrc_sm64_reloc, sizeof(portsrc_sm64_reloc) },
    { "systems/n64/sm64/nso-build.sh", portsrc_sm64_recipe, sizeof(portsrc_sm64_recipe) },
    { "systems/nsomod.h", portsrc_api, sizeof(portsrc_api) },
};

/* Star Fox 64 (Starship) */
static const unsigned char portsrc_ss_makefile[] = {
#embed "../systems/n64/starship/Makefile"
};
static const unsigned char portsrc_ss_mod[] = {
#embed "../systems/n64/starship/starshipmod.cpp"
};
static const unsigned char portsrc_ss_addpic[] = {
#embed "../systems/n64/starship/addpic.sh"
};
static const unsigned char portsrc_ss_recipe[] = {
#embed "../systems/n64/starship/nso-build.sh"
};
static const PortSrcFile portsrc_starship[] = {
    { "systems/n64/starship/Makefile", portsrc_ss_makefile, sizeof(portsrc_ss_makefile) },
    { "systems/n64/starship/starshipmod.cpp", portsrc_ss_mod, sizeof(portsrc_ss_mod) },
    { "systems/n64/starship/addpic.sh", portsrc_ss_addpic, sizeof(portsrc_ss_addpic) },
    { "systems/n64/starship/nso-build.sh", portsrc_ss_recipe, sizeof(portsrc_ss_recipe) },
    { "systems/nsomod.h", portsrc_api, sizeof(portsrc_api) },
};

/* Mario Kart 64 (SpaghettiKart) */
static const unsigned char portsrc_sk_makefile[] = {
#embed "../systems/n64/spaghettikart/Makefile"
};
static const unsigned char portsrc_sk_mod[] = {
#embed "../systems/n64/spaghettikart/spaghettimod.cpp"
};
static const unsigned char portsrc_sk_addpic[] = {
#embed "../systems/n64/spaghettikart/addpic.sh"
};
static const unsigned char portsrc_sk_heap[] = {
#embed "../systems/n64/spaghettikart/nsoheap.cpp"
};
static const unsigned char portsrc_sk_heaph[] = {
#embed "../systems/n64/spaghettikart/nsoheap.h"
};
static const unsigned char portsrc_sk_heapsyms[] = {
#embed "../systems/n64/spaghettikart/heap.syms"
};
static const unsigned char portsrc_sk_noextern[] = {
#embed "../systems/n64/spaghettikart/nso_noextern.h"
};
static const unsigned char portsrc_sk_rlver[] = {
#embed "../systems/n64/spaghettikart/nsorlver.c"
};
static const unsigned char portsrc_sk_recipe[] = {
#embed "../systems/n64/spaghettikart/nso-build.sh"
};
static const PortSrcFile portsrc_spaghettikart[] = {
    { "systems/n64/spaghettikart/Makefile", portsrc_sk_makefile, sizeof(portsrc_sk_makefile) },
    { "systems/n64/spaghettikart/spaghettimod.cpp", portsrc_sk_mod, sizeof(portsrc_sk_mod) },
    { "systems/n64/spaghettikart/addpic.sh", portsrc_sk_addpic, sizeof(portsrc_sk_addpic) },
    { "systems/n64/spaghettikart/nsoheap.cpp", portsrc_sk_heap, sizeof(portsrc_sk_heap) },
    { "systems/n64/spaghettikart/nsoheap.h", portsrc_sk_heaph, sizeof(portsrc_sk_heaph) },
    { "systems/n64/spaghettikart/heap.syms", portsrc_sk_heapsyms, sizeof(portsrc_sk_heapsyms) },
    { "systems/n64/spaghettikart/nso_noextern.h", portsrc_sk_noextern, sizeof(portsrc_sk_noextern) },
    { "systems/n64/spaghettikart/nsorlver.c", portsrc_sk_rlver, sizeof(portsrc_sk_rlver) },
    { "systems/n64/spaghettikart/nso-build.sh", portsrc_sk_recipe, sizeof(portsrc_sk_recipe) },
    { "systems/nsomod.h", portsrc_api, sizeof(portsrc_api) },
};

/* Majora's Mask: the module itself is in the fork (mm/2s2h/NsoModule.cpp); here only the build */
static const unsigned char portsrc_mm_makefile[] = {
#embed "../systems/n64/2s2h/Makefile"
};
static const unsigned char portsrc_mm_recipe[] = {
#embed "../systems/n64/2s2h/nso-build.sh"
};
static const unsigned char portsrc_rw[] = {   /* NSO's shared rewind history (module side) */
#embed "../systems/nsorw.cpp"
};
static const unsigned char portsrc_rwh[] = {
#embed "../systems/nsorw.h"
};
static const PortSrcFile portsrc_2s2h[] = {
    { "systems/n64/2s2h/Makefile", portsrc_mm_makefile, sizeof(portsrc_mm_makefile) },
    { "systems/n64/2s2h/nso-build.sh", portsrc_mm_recipe, sizeof(portsrc_mm_recipe) },
    { "systems/nsomod.h", portsrc_api, sizeof(portsrc_api) },
    { "systems/nsorw.cpp", portsrc_rw, sizeof(portsrc_rw) },
    { "systems/nsorw.h", portsrc_rwh, sizeof(portsrc_rwh) },
};

#define PORTSRC_N(a) ((int)(sizeof(a) / sizeof((a)[0])))
static const PortSrc portsrcs[] = {
    { "smbr", "systems/nes/smbr/nso-build.sh", portsrc_smbr, PORTSRC_N(portsrc_smbr) },
    { "sm64", "systems/n64/sm64/nso-build.sh", portsrc_sm64, PORTSRC_N(portsrc_sm64) },
    { "starship", "systems/n64/starship/nso-build.sh", portsrc_starship, PORTSRC_N(portsrc_starship) },
    { "spaghettikart", "systems/n64/spaghettikart/nso-build.sh", portsrc_spaghettikart, PORTSRC_N(portsrc_spaghettikart) },
    { "2s2h", "systems/n64/2s2h/nso-build.sh", portsrc_2s2h, PORTSRC_N(portsrc_2s2h) },
};

/* The sources of the build port with this PortAsset id, or NULL. */
static const PortSrc *PortSrc_For(const char *id)
{
    for (int i = 0; id && i < PORTSRC_N(portsrcs); i++)
        if (strcmp(portsrcs[i].id, id) == 0) return &portsrcs[i];
    return NULL;
}

#endif /* NSO_PORTSRC_H */
