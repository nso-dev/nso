/* portget_ui.h - PC ports NSO gets ready in the background: build jobs per port asset and their
 * ROM checks. Part of main.c's single translation unit: main.c includes it at this point of the
 * file, after everything it uses.
 *
 * Every job runs in a C worker thread (the same pattern as the updater's) and nothing is downloaded
 * or compressed: a port's source is its checkout in systems/<system>/repos/<id> (uncompacted, dev
 * and release alike), copied minus .git and build, NSO's module adapter (sdk/nsomod.h) is
 * staged, and the port's own nobuild.c is spawned with fork/execvp - the compiler and nobuild are
 * the only programs run, and the port's repository holds its build recipe. */
#ifndef NSO_PORTGET_UI_H
#define NSO_PORTGET_UI_H

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* ---- PC ports NSO gets ready in the background (the PC Ports tab's A or "PC port" in the
 * info menu): build ports compile their own nobuild.c locally against the user's verified ROM. ---- */
typedef enum { PG_IDLE = 0, PG_BUSY, PG_FAIL } PgState;
#define PG_MAX 8
static PgState pgState[PG_MAX];
#ifndef NSO_VERSION
#define NSO_VERSION "0.2.3"
#endif

typedef struct {
    pthread_t th;
    atomic_bool finished, cancel;
    int index, result;
    char rom[2048];   /* the verified ROM of the port, found at start */
} PgJob;
static PgJob pgJob[PG_MAX];

static int PortGet_Index(const PortAsset *a) { return a ? (int)(a - port_assets) : -1; }
static bool PortGet_RomSeen(const PortAsset *a, char *dst, size_t n);
static void PortGet_Relist(const PortAsset *a);

static bool PortGet_Ready(const PortAsset *a)
{
    char rel[512];
    if (!a) return false;
    snprintf(rel, sizeof(rel), "%s/%s", a->dir, a->file);
    return FileExists(GetDataPath(rel));
}

static PgState PortGet_State(const PortAsset *a)
{
    int i = PortGet_Index(a);
    return (i >= 0 && i < PG_MAX) ? pgState[i] : PG_IDLE;
}

/* ---- job helpers ---- */

/* PATH has this tool? (the way execvp would look for it) */
static bool Pg_Have(const char *tool)
{
    char buf[4096];
    snprintf(buf, sizeof(buf), "%s", getenv("PATH") ? getenv("PATH") : "");
    for (char *tok = strtok(buf, ":"); tok; tok = strtok(NULL, ":")) {
        char cand[4200];
        if (!tok[0]) snprintf(cand, sizeof(cand), "./%s", tool);
        else snprintf(cand, sizeof(cand), "%s/%s", tok, tool);
        if (access(cand, X_OK) == 0) return true;
    }
    return false;
}

/* Run argv with no shell in cwd; the child's stderr lands in logFd; envAdds are NAME=VALUE. */
static int Pg_Run(char *const argv[], const char *cwd, const char *const *envAdds, int logFd)
{
    pid_t pid = fork();
    int status = 0;
    if (pid < 0) return -1;
    if (pid == 0) {
        if (cwd && chdir(cwd) != 0) _exit(127);
        if (logFd >= 0 && logFd != 2) dup2(logFd, 2);
        for (const char *const *e = envAdds; e && *e; e++) {
            const char *eq = strchr(*e, '=');
            if (eq) setenv(*e, eq + 1, 1);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* Copy a source tree (the port's checkout): everything except .git and build (downloads.h). */
static bool Pg_CopyTree(const char *src, const char *dst)
{
    EnsureDirectoryTree(dst);
    return Dl_CopyTree(src, dst, false, NULL);
}

/* A fresh temp dir under dest (TMPDIR when dest has spaces, which mkdtemp handles poorly). */
static bool Pg_Mkdtemp(const char *dest, const char *prefix, char *out, size_t n)
{
    char at[2200], pat[2300];
    if (strchr(dest, ' ')) snprintf(at, sizeof(at), "%s", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    else snprintf(at, sizeof(at), "%s", dest);
    if (snprintf(pat, sizeof(pat), "%s/%sXXXXXX", at, prefix) >= (int)sizeof(pat)) return false;
    return mkdtemp(pat) != NULL && snprintf(out, n, "%s", pat) < (int)n;
}

/* <id> in upper case, for the port's <ID>_RAYLIB_VERSION variable. */
static void Pg_IdUpper(const char *id, char *out, size_t n)
{
    size_t i = 0;
    if (!out || n == 0) return;
    for (; id && id[i] && i + 1 < n; i++) out[i] = (char)toupper((unsigned char)id[i]);
    out[i] = '\0';
}

/* ---- the job ---- */

/* The port's repository URL (repos.h), or "" when it has none. */
static const char *Pg_Url(const PortAsset *a)
{
    for (int r = 0; a && r < nso_repo_count; r++)
        if (!strcmp(nso_repos[r].dir, a->repoDir)) return nso_repos[r].url ? nso_repos[r].url : "";
    return "";
}

/* Puts the port's source in its /tmp folder (PortGet_SourcePath), fresh each build: cloned from its
 * repository, or, for a port without a URL, copied from its local source tree (a->sourceDir) when
 * that is there. The folder is disposable and removed after the build. */
static bool Pg_FetchSource(const PortAsset *a, int logFd)
{
    char src[2200], parent[2200];
    if (!PortGet_SourcePath(a, src, sizeof(src))) return false;
    UpdRmTree(src);
    snprintf(parent, sizeof(parent), "%s", src);
    char *slash = strrchr(parent, '/');
    if (slash) *slash = 0;
    EnsureDirectoryTree(parent);
    const char *url = Pg_Url(a);
    if (url[0]) {
        if (!Pg_Have("git")) {
            dprintf(logFd, "NSO: git is needed to download %s\n", url);
            return false;
        }
        char *argv[7] = { "git", "clone", "--quiet", "--depth", "1", (char *)url, src };
        if (Pg_Run(argv, NULL, NULL, logFd) != 0) {
            dprintf(logFd, "NSO: could not clone %s into %s\n", url, src);
            return false;
        }
        return true;
    }
    if (a->sourceDir && a->sourceDir[0]) {
        char from[2200];
        snprintf(from, sizeof(from), "%s/%s", GetBaseDirectory(), a->sourceDir);
        if (DirectoryExists(from)) return Pg_CopyTree(from, src);
    }
    return false;
}

/* A build port: the port's own nobuild.c from its checkout, spawned from C. Nothing is downloaded
 * and nothing is compressed; only NSO's module adapter is staged. */
static bool Pg_Build(const PortAsset *a, PgJob *j)
{
    char dest[2112], tmp[2200], src[2400], local[2200], nob[2400], logp[2200], miss[2200];
    char idUp[64], envRay[128], envNso[2400], hdr[2400];
    const char *const envAdds[3] = { envRay, envNso, NULL };
    bool ok = true;
    int logFd;
    if (snprintf(dest, sizeof(dest), "%s", GetDataPath(a->dir)) >= (int)sizeof(dest)) return false;
    EnsureDirectoryTree(dest);
    snprintf(miss, sizeof(miss), "%s/missing.txt", dest);
    unlink(miss);
    if (!Pg_Mkdtemp(dest, ".nso-build.", tmp, sizeof(tmp))) return false;
    snprintf(logp, sizeof(logp), "%s/build.log", dest);
    logFd = open(logp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (logFd < 0) { UpdRmTree(tmp); return false; }
    /* the source tree: the port's clone in /tmp (Pg_FetchSource), copied minus .git and build */
    if (Pg_FetchSource(a, logFd)) {
        if (!PortGet_SourcePath(a, local, sizeof(local))) local[0] = 0;
        snprintf(nob, sizeof(nob), "%s/nobuild.c", local);
        snprintf(src, sizeof(src), "%s/src", tmp);
        if (!DirectoryExists(local) || !FileExists(nob)) {
            dprintf(logFd, "NSO: the port checkout is missing: %s\n"
                           "Clone it there (its nobuild.c is the build recipe) and start again.\n", local);
            ok = false;
        } else if (!Pg_CopyTree(local, src)) {
            ok = false;
        }
    } else ok = false;
    if (ok && !Pg_Have("cc")) {
        FILE *f = fopen(miss, "w");
        if (f) { fputs("cc\n", f); fclose(f); }
        ok = false;
    }
    if (ok) {   /* NSO's module adapter, staged where nobuild finds it through NSO_DIR */
        char dir[2400];
        snprintf(dir, sizeof(dir), "%s/nso/sdk", tmp);
        EnsureDirectoryTree(dir);
        snprintf(hdr, sizeof(hdr), "%s/nso/sdk/nsomod.h", tmp);
        FILE *f = fopen(hdr, "wb");
        if (!f || fwrite(portsrc_api, 1, sizeof(portsrc_api), f) != sizeof(portsrc_api)
            || fclose(f) != 0) ok = false;
        /* NSO's shared module glue, staged beside the adapter */
        if (ok) {
            char from[2400];
            snprintf(from, sizeof(from), "%s/sdk/nsomod_glue.h", GetBaseDirectory());
            snprintf(hdr, sizeof(hdr), "%s/nso/sdk/nsomod_glue.h", tmp);
            if (Ss_CopyFile(from, hdr) != 0) ok = false;
        }
        /* NSO's nobuild.h, staged beside it: the port's nobuild.c includes it from NSO_DIR */
        if (ok) {
            char from[2400];
            snprintf(from, sizeof(from), "%s/nobuild.h", GetBaseDirectory());
            snprintf(hdr, sizeof(hdr), "%s/nso/nobuild.h", tmp);
            if (Ss_CopyFile(from, hdr) != 0) ok = false;
        }
    }
    if (ok) {   /* nobuild, then the module */
        Pg_IdUpper(a->id, idUp, sizeof(idUp));
        snprintf(envRay, sizeof(envRay), "%s_RAYLIB_VERSION=%s", idUp, RAYLIB_VERSION);
        snprintf(envNso, sizeof(envNso), "NSO_DIR=%s/nso", tmp);
        char inc[2400];
        snprintf(inc, sizeof(inc), "-I%s/nso", tmp);
        char *argv1[11] = { "cc", "-std=c23", "-Wall", "-Wextra", "-Werror", inc, "-o", "nobuild", "nobuild.c", NULL };
        char *nobArgv[8];
        int na = 0;
        nobArgv[na++] = "./nobuild";
        nobArgv[na++] = "module";
        nobArgv[na++] = j->rom;
        nobArgv[na] = NULL;
        if (Pg_Run(argv1, src, envAdds, logFd) != 0) ok = false;
        if (ok && Pg_Run(nobArgv, src, envAdds, logFd) != 0) ok = false;
    }
    if (ok) {   /* the module out of build/, into the port's folder */
        char out[2400], neu[2200], fin[2200];
        uint8_t buf[65536];
        size_t n;
        FILE *in, *o;
        snprintf(out, sizeof(out), "%s/src/build/%s", tmp, a->file);
        snprintf(neu, sizeof(neu), "%s/.%s.new", dest, a->file);
        in = fopen(out, "rb");
        o = in ? fopen(neu, "wb") : NULL;
        if (!in || !o) ok = false;
        else {
            while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
                if (fwrite(buf, 1, n, o) != n) { ok = false; break; }
            fclose(in);
            if (fclose(o) != 0) ok = false;
        }
        snprintf(fin, sizeof(fin), "%s/%s", dest, a->file);
        if (ok && (!strstr(a->file, ".so") || UpdIsElf(neu)) && rename(neu, fin) != 0) ok = false;
        if (!ok) unlink(neu);
    }
    close(logFd);
    if (ok) unlink(logp);
    UpdRmTree(tmp);
    if (PortGet_SourcePath(a, src, sizeof(src))) UpdRmTree(src);   /* the /tmp clone is disposable */
    return ok;
}

static void *Pg_Worker(void *arg)
{
    PgJob *j = arg;
    const PortAsset *a = &port_assets[j->index];
    if (atomic_load(&j->cancel)) j->result = PG_FAIL;
    else j->result = Pg_Build(a, j) ? PG_IDLE : PG_FAIL;
    atomic_store(&j->finished, true);
    return NULL;
}

static void PortGet_Start(const PortAsset *a)
{
#ifndef _WIN32
    int i = PortGet_Index(a);
    if (i < 0 || i >= PG_MAX || pgState[i] == PG_BUSY || PortGet_Ready(a)) return;
    pgJob[i].index = i;
    pgJob[i].result = PG_FAIL;
    atomic_store(&pgJob[i].finished, false);
    atomic_store(&pgJob[i].cancel, false);
    pgJob[i].rom[0] = '\0';
    if (!PortGet_RomSeen(a, pgJob[i].rom, sizeof(pgJob[i].rom))) return;
    pgState[i] = PG_BUSY;
    if (pthread_create(&pgJob[i].th, NULL, Pg_Worker, &pgJob[i]) != 0) pgState[i] = PG_FAIL;
#else
    (void)a;
#endif
}

static void PortGet_Poll(void)
{
#ifndef _WIN32
    for (int i = 0; i < port_asset_count && i < PG_MAX; i++) {
        if (pgState[i] != PG_BUSY || !atomic_load(&pgJob[i].finished)) continue;
        pgState[i] = (PgState)pgJob[i].result;
        if (pgState[i] == PG_FAIL) fprintf(stderr, "NSO: could not get %s ready\n", port_assets[i].id);
        else PortGet_Relist(&port_assets[i]);
    }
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

/* The game's own ROM: systems/<id>/roms/ first (by SHA-1), else the config key's file if it is that ROM. */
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