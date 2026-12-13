/* portget_ui.h - PC ports NSO gets ready in the background: download / build jobs per port asset
 * and their ROM checks. Part of main.c's single translation unit: main.c includes it at this point
 * of the file, after everything it uses. */
#ifndef NSO_PORTGET_UI_H
#define NSO_PORTGET_UI_H

/* ---- PC ports NSO gets ready in the background (the PC Ports tab's A or "PC port" in the
 * info menu). Binary ports download their checked release and adapter; build ports download checked
 * source and compile locally against the user's verified ROM. NSO_PORTS_URL overrides the release
 * asset prefix. ---- */
typedef enum { PG_IDLE = 0, PG_BUSY, PG_FAIL } PgState;
#define PG_MAX 8
static PgState pgState[PG_MAX];
static NsoProc pgProc[PG_MAX];
#ifndef NSO_VERSION
#define NSO_VERSION "0.2.3"
#endif
static const char *PortGet_Script =
    "set -e\n"
    "url=$1; dest=$2; file=$3; gurl=$4; gsha=$5; gbin=$6\n"
    "mkdir -p \"$dest\"\n"
    "tmp=$(mktemp -d \"$dest/.nso-get.XXXXXX\")\n"
    "trap 'rm -rf \"$tmp\"' EXIT\n"
    "if [ ! -x \"$dest/$gbin\" ]; then\n"
    "  curl -fsSL --max-time 600 --retry 2 -A nso -o \"$tmp/g.tar.gz\" \"$gurl\"\n"
    "  echo \"$gsha  $tmp/g.tar.gz\" | sha256sum -c --status\n"
    "  mkdir \"$tmp/g\"\n"
    "  tar --no-same-owner -xzf \"$tmp/g.tar.gz\" -C \"$tmp/g\"\n"
    "  top=${gbin%%/*}\n"
    "  [ -f \"$tmp/g/$gbin\" ] && [ -x \"$tmp/g/$gbin\" ]\n"
    "  rm -rf \"$dest/$top\"\n"
    "  mv \"$tmp/g/$top\" \"$dest/$top\"\n"
    "fi\n"
    "if [ ! -s \"$dest/$file\" ]; then\n"
    "  curl -fsSL --max-time 600 --retry 2 -A nso -o \"$tmp/p.tar.gz\" \"$url\"\n"
    "  mkdir \"$tmp/x\"\n"
    "  tar --no-same-owner --no-same-permissions -xzf \"$tmp/p.tar.gz\" -C \"$tmp/x\"\n"
    "  f=$(find \"$tmp/x\" -mindepth 1 -maxdepth 2 -type f -name \"$file\" | head -n 1)\n"
    "  [ -n \"$f\" ] && [ -s \"$f\" ]\n"
    "  [ \"$(head -c 4 \"$f\" | tail -c 3)\" = ELF ]\n"
    "  chmod 644 \"$f\"\n"
    "  mv -f \"$f\" \"$dest/$file\"\n"
    "fi\n";

/* A "build" port (SM64, Star Fox 64, Mario Kart 64, SMBR): its recipe (systems/<system>/<id>/nso-build.sh in stage, written from
 * portsrc.h) names the tools it needs first (missing ones -> missing.txt, exit 21); then the official
 * source at its pin (sha256 checked) is built with NSO's module sources against the user's ROM (a
 * symlink, only read). Only the recipe's $outs stay in dest (the module last, so a half install is
 * never "ready"); the source, the build and the stage are deleted. Output -> dest/build.log, kept on
 * failure. */
static const char *PortGet_BuildScript =
    "dest=$1; source=$2; gsha=$3; rom=$4; stage=$5; recipe=$6; raylib=$7\n"
    "log=\"$dest/build.log\"; miss=\"$dest/missing.txt\"\n"
    "mkdir -p \"$dest\" || exit 1\n"
    "rm -f \"$miss\"\n"
    "exec >\"$log\" 2>&1\n"
    "case $dest in *' '*) at=${TMPDIR:-/tmp} ;; *) at=$dest ;; esac\n"   /* make cannot take spaces */
    "tmp=$(mktemp -d \"$at/.nso-build.XXXXXX\") || exit 1\n"
    "trap 'rm -rf \"$tmp\" \"$stage\"' EXIT\n"
    "need=''\n"
    "have() { command -v \"$1\" >/dev/null 2>&1 || need=\"$need $1\"; }\n"
    "chk() {\n"
    "  printf '#include <%s>\\nint main(void) { return 0; }\\n' \"$1\" >\"$tmp/t.c\"\n"
    "  cc $2 -o \"$tmp/t\" \"$tmp/t.c\" $3 >/dev/null 2>&1 || need=\"$need $4\"\n"
    "}\n"
    "fetch() {\n"
    "  echo \"source: $1\"\n"
    "  curl -fsSL --max-time 900 --retry 2 -A nso -o \"$tmp/a.tar.gz\" \"$1\"\n"
    "  echo \"$2  $tmp/a.tar.gz\" | sha256sum -c\n"
    "  mkdir -p \"$3\"\n"
    "  tar --no-same-owner -xzf \"$tmp/a.tar.gz\" -C \"$3\" --strip-components=1\n"
    "  rm -f \"$tmp/a.tar.gz\"\n"
    "}\n"
    "if [ -d \"$source\" ]; then :; else for c in curl tar sha256sum; do have \"$c\"; done; fi\n"
    ". \"$stage/$recipe\" || exit 1\n"
    "nso_need\n"
    "if [ -n \"$need\" ]; then\n"
    "  echo \"missing:$need\"\n"
    "  echo \"${need# }\" >\"$miss\"\n"
    "  exit 21\n"
    "fi\n"
    "set -e\n"
    "mkdir \"$tmp/nso\" \"$tmp/out\"\n"
    "if command -v nso_source >/dev/null 2>&1; then nso_source; else fetch \"$source\" \"$gsha\" \"$tmp/src\"; fi\n"
    "/bin/cp -R \"$stage/.\" \"$tmp/nso/\"\n"
    "jobs=${NSO_BUILD_JOBS:-$(nproc 2>/dev/null || echo 2)}\n"
    "nso_build\n"
    "for f in $outs; do\n"
    "  [ -s \"$tmp/out/$f\" ]\n"
    "  case $f in *.so) [ \"$(head -c 4 \"$tmp/out/$f\" | tail -c 3)\" = ELF ] ;; esac\n"
    "  /bin/cp -f \"$tmp/out/$f\" \"$dest/.$f.new\"\n"
    "done\n"
    "for f in $outs; do mv -f \"$dest/.$f.new\" \"$dest/$f\"; done\n"
    "rm -f \"$log\"\n";

static int PortGet_Index(const PortAsset *a) { return a ? (int)(a - port_assets) : -1; }

static bool PortGet_Ready(const PortAsset *a)
{
    char rel[512], bin[512];
    if (!a) return false;
    snprintf(rel, sizeof(rel), "%s/%s", a->dir, a->file);
    snprintf(bin, sizeof(bin), "%s/%s", a->dir, a->gameBin);
    return FileExists(GetDataPath(rel)) && FileExists(GetDataPath(bin));
}

static PgState PortGet_State(const PortAsset *a)
{
    int i = PortGet_Index(a);
    return (i >= 0 && i < PG_MAX) ? pgState[i] : PG_IDLE;
}


/* Writes NSO's module sources of a build port (portsrc.h) under stage for the build script. */
static bool PortGet_WriteStage(const PortSrc *src, const char *stage)
{
    for (int k = 0; src && k < src->count; k++) {
        char path[2400], dir[2400];
        snprintf(path, sizeof(path), "%s/%s", stage, src->files[k].path);
        snprintf(dir, sizeof(dir), "%s", path);
        char *slash = strrchr(dir, '/');
        if (slash) { *slash = '\0'; EnsureDirectoryTree(dir); }
        FILE *f = fopen(path, "wb");
        if (!f) return false;
        bool ok = fwrite(src->files[k].data, 1, src->files[k].size, f) == src->files[k].size;
        if (fclose(f) != 0) ok = false;
        if (!ok) return false;
    }
    return src != NULL;
}

static void PortGet_Start(const PortAsset *a)
{
#ifndef _WIN32
    int i = PortGet_Index(a);
    char url[4096], dest[2112], prefix[700];
    const char *env = getenv("NSO_PORTS_URL");
    char *argv[11];
    if (i < 0 || i >= PG_MAX || pgState[i] == PG_BUSY || PortGet_Ready(a)) return;
    if (a->build) {
        char rom[2048], stage[2200], localSource[2200], sourceFile[2400];
        char *bargv[12];
        const PortSrc *src = PortSrc_For(a->id);
        const char *source = a->gameUrl;
        if (!src || !PortGet_RomSeen(a, rom, sizeof(rom))) return;
        if (a->sourceDir && a->sourceDir[0]) {
            snprintf(localSource, sizeof(localSource), "%s/%s", GetBaseDirectory(), a->sourceDir);
            snprintf(sourceFile, sizeof(sourceFile), "%s/nobuild.c", localSource);
            if (DirectoryExists(localSource) && FileExists(sourceFile)) source = localSource;
        }
        if (source && !strstr(source, "://") && source[0] != '/') {
            snprintf(prefix, sizeof(prefix), "%s", env && env[0] ? env : UPDATE_URL_PREFIX "releases/download/");
            snprintf(url, sizeof(url), "%sv%s/%s", prefix, NSO_VERSION, source);
            source = url;
        }
        snprintf(dest, sizeof(dest), "%s", GetDataPath(a->dir));
        snprintf(stage, sizeof(stage), "%s/.nso-compat", dest);
        EnsureDirectoryTree(dest);
        if (!PortGet_WriteStage(src, stage)) { pgState[i] = PG_FAIL; return; }
        bargv[0] = "sh"; bargv[1] = "-c"; bargv[2] = (char *)PortGet_BuildScript; bargv[3] = "nso-port-build";
        bargv[4] = dest; bargv[5] = (char *)source; bargv[6] = (char *)a->gameSha256; bargv[7] = rom;
        bargv[8] = stage; bargv[9] = (char *)src->recipe; bargv[10] = (char *)RAYLIB_VERSION; bargv[11] = NULL;
        pgProc[i] = NsoSpawnArgv(NULL, bargv);
        pgState[i] = NsoProcOk(pgProc[i]) ? PG_BUSY : PG_FAIL;
        return;
    }
    snprintf(prefix, sizeof(prefix), "%s", env && env[0] ? env : UPDATE_URL_PREFIX "releases/download/");
    if (!PortGet_Url(prefix, NSO_VERSION, a, url, sizeof(url))) return;
    snprintf(dest, sizeof(dest), "%s", GetDataPath(a->dir));
    argv[0] = "sh"; argv[1] = "-c"; argv[2] = (char *)PortGet_Script; argv[3] = "nso-port-get";
    argv[4] = url; argv[5] = dest; argv[6] = (char *)a->file;
    argv[7] = (char *)a->gameUrl; argv[8] = (char *)a->gameSha256; argv[9] = (char *)a->gameBin; argv[10] = NULL;
    pgProc[i] = NsoSpawnArgv(NULL, argv);
    pgState[i] = NsoProcOk(pgProc[i]) ? PG_BUSY : PG_FAIL;
#else
    (void)a;
#endif
}

/* A port just got ready: its card was left out of the shown grid by "Hide unplayable" (on by
 * default) when the grid was listed, so list the shown system again, like Select games does. */
static void PortGet_Relist(const PortAsset *a)
{
    if (!a || currentState != MOSAIC) return;   /* other screens list it again on the way back */
    for (int r = 0; r < nso_repo_count; r++) {
        if (strcmp(nso_repos[r].dir, a->repoDir) != 0) continue;
        if (strcmp(nso_repos[r].system, ActiveSystem()->platform->id) == 0) {
            CoverLoader_Stop();
            Hide_Resync(true);
            CoverLoader_Start();
        }
        return;
    }
}

static void PortGet_Poll(void)
{
#ifndef _WIN32
    for (int i = 0; i < port_asset_count && i < PG_MAX; i++) {
        int code = 0;
        if (pgState[i] != PG_BUSY || !NsoSpawnExited(&pgProc[i], &code)) continue;
        pgProc[i] = NsoProcNone();
        pgState[i] = (code == 0 && PortGet_Ready(&port_assets[i])) ? PG_IDLE : PG_FAIL;
        if (pgState[i] == PG_FAIL) fprintf(stderr, "NSO: could not get %s ready (exit %d)\n", port_assets[i].id, code);
        else PortGet_Relist(&port_assets[i]);
    }
#endif
}

/* The game's own ROM: roms/<System>/ first (by SHA-1), else the config key's file if it is that ROM. */
static bool PortGet_Rom(const PortAsset *a, const char *cfgValue, char *dst, size_t n)
{
    if (!a) return false;
    if (PortGet_FindRom(a, GetDataPath(a->romDir), dst, n)) return true;
    if (cfgValue && cfgValue[0]) {
        snprintf(dst, n, "%s", cfgValue[0] == '/' ? cfgValue : GetDataPath(cfgValue));
        if (PortGet_RomOk(a, dst)) return true;
    }
    dst[0] = '\0';
    return false;
}

/* PortGet_Rom (no config key) for UI checks every frame: an N64 ROM is 8 MiB, so the answer is
 * looked up again at most every 2 s per port. */
static bool PortGet_RomSeen(const PortAsset *a, char *dst, size_t n)
{
    static double at[PG_MAX];
    static bool ok[PG_MAX], seen[PG_MAX];
    static char path[PG_MAX][1024];
    int i = PortGet_Index(a);
    if (i < 0 || i >= PG_MAX) return PortGet_Rom(a, NULL, dst, n);
    double now = GetTime();
    if (!seen[i] || now - at[i] > 2.0 || now < at[i]) {
        ok[i] = PortGet_Rom(a, NULL, path[i], sizeof(path[i]));
        if (!ok[i] && a->sourceDir && a->sourceDir[0]) {
            char root[2112];
            snprintf(root, sizeof(root), "%s/%s", GetBaseDirectory(), a->sourceDir);
            ok[i] = PortGet_FindRom(a, root, path[i], sizeof(path[i]));
        }
        at[i] = now;
        seen[i] = true;
    }
    snprintf(dst, n, "%s", ok[i] ? path[i] : "");
    return ok[i];
}

/* Why a build port failed: the tools it is missing (its missing.txt), if that was it. */
static bool PortGet_Missing(const PortAsset *a, char *dst, size_t n)
{
    char rel[512];
    if (!a || !a->build || n == 0) return false;
    snprintf(rel, sizeof(rel), "%s/missing.txt", a->dir);
    FILE *f = fopen(GetDataPath(rel), "r");
    dst[0] = '\0';
    if (!f) return false;
    if (!fgets(dst, (int)n, f)) dst[0] = '\0';
    fclose(f);
    dst[strcspn(dst, "\r\n")] = '\0';
    return dst[0] != '\0';
}

#endif
