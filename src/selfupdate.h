/* selfupdate.h - Self-update: the background check / install job (updcore.h) behind the Downloads
 * button; the Updates screen itself is upd_ui.h. Part of main.c's single translation unit: main.c
 * includes it at this point of the file, after everything it uses. */
#ifndef NSO_SELFUPDATE_H
#define NSO_SELFUPDATE_H

/* ---- Self-update (the dock's Updates icon). Once, at startup, a worker thread (updcore.h, plain C:
 * no curl, sh, tar or sha256sum process) asks the GitHub API for the latest nso-dev/nso release; if
 * its tag is newer than NSO_VERSION the Updates icon appears in the dock with an animated glow.
 * Pressing it updates everything installed: the installed systems and their games first
 * (UpdateAll_Start, downloads_ui.h), then NSO itself on the same worker: download the plain binary
 * (its bytes shown live) into a temp file inside the install dir, SHA-256 check when GitHub reports
 * one, ELF check, swap by rename with rollback; then NSO execv()s the new binary. Offline or on any
 * error nothing changes and the icon stays hidden.
 * Only the release build (NSO_RELEASE) installs: a dev tree never overwrites itself, except into
 * NSO_UPDATE_DIR (tests). NSO_UPDATE_API overrides the API URL (file:// or http:// mock for tests). ---- */
#ifndef NSO_VERSION
#define NSO_VERSION "0.2.3"
#endif
static bool nsoQuit = false;
static bool uaAll = false;   /* the Updates icon's update of everything installed is running (downloads_ui.h) */
typedef enum { UPD_IDLE = 0, UPD_CHECKING, UPD_LATEST, UPD_OFFLINE, UPD_AVAILABLE, UPD_INSTALLING, UPD_RESTARTING } UpdState;
typedef enum { UPD_STAGE_START = 0, UPD_STAGE_DOWNLOAD, UPD_STAGE_VERIFY, UPD_STAGE_INSTALL } UpdStage;
static UpdState updState = UPD_IDLE;
static UpdStage updStage;
static char updTag[64];
static UpdateInfo updInfo;
static long long updGot, updTotal;  /* bytes downloaded so far / the package's size */
static double updRestartAt;
static bool updFailed;              /* the last install failed (nothing changed) */
static UpdJob updJob;
static char updDest[2300];
static bool updAnyUrl;
static double updFailUntil;
static bool nsoRestart;
static char nsoSelfPath[2400];
static char **nsoArgv;

/* Where an update installs: the release's own folder; a dev build only into NSO_UPDATE_DIR. "" = none. */
static const char *Update_DestDir(void)
{
#ifndef _WIN32
    const char *t = getenv("NSO_UPDATE_DIR");
    if (t && t[0]) return t;
#ifdef NSO_RELEASE
    return NsoExeDir();
#endif
#endif
    return "";
}

static bool Update_CanInstall(void) { return Update_DestDir()[0] != '\0'; }

static void Update_Start(void)
{
    const char *api = getenv("NSO_UPDATE_API");
    if (updState == UPD_CHECKING || updState == UPD_INSTALLING || updState == UPD_RESTARTING) return;
    if (atomic_load(&updJob.running)) return;
    updAnyUrl = api && api[0];
    if (!updAnyUrl) api = UPDATE_API_LATEST;
    snprintf(updJob.url, sizeof(updJob.url), "%s", api);
    updJob.kind = UPDJ_CHECK;
    if (UpdJob_Start(&updJob)) updState = UPD_CHECKING;
    else if (updState != UPD_AVAILABLE) updState = UPD_OFFLINE;
}

static void Update_Poll(void)
{
    if (updState == UPD_RESTARTING) {   /* "Restarting NSO..." stays up a moment, then the new binary starts */
        if (GetTime() >= updRestartAt) { nsoRestart = true; nsoQuit = true; }
        return;
    }
    if (updState == UPD_INSTALLING) {   /* live progress straight from the worker */
        updStage = (UpdStage)atomic_load(&updJob.stage);
        updGot = atomic_load(&updJob.got);
        updTotal = atomic_load(&updJob.total);
    }
    if (!UpdJob_Done(&updJob)) return;
    if (updState == UPD_CHECKING) {
        UpdateInfo info;
        updState = UPD_OFFLINE;
        if (updJob.result == 0 && updJob.body && Update_ParseInfo(updJob.body, &info, updAnyUrl)) {
            updInfo = info;
            snprintf(updTag, sizeof(updTag), "%s", info.tag);
            if (Update_VersionNewer(info.tag, NSO_VERSION)) {
                updState = UPD_AVAILABLE;
                fprintf(stderr, "NSO: update %s available (running %s)\n", updTag, NSO_VERSION);
            } else {
                updState = UPD_LATEST;
            }
        }
        free(updJob.body);
        updJob.body = NULL;
        updJob.bodyN = updJob.bodyCap = 0;
    } else if (updJob.result == 0) {
        updStage = UPD_STAGE_INSTALL;
        updState = UPD_RESTARTING;
        updRestartAt = GetTime() + 1.2;
        snprintf(nsoSelfPath, sizeof(nsoSelfPath), "%s/nso", updDest);   /* the new binary */
    } else {
        fprintf(stderr, "NSO: update failed (code %d), nothing changed\n", updJob.result);
        updState = UPD_AVAILABLE;
        updFailed = true;
        updFailUntil = GetTime() + 5.0;
    }
}

/* The NSO part of an update: only does anything when an update is waiting and can be installed. */
static bool Update_Install(void)
{
    if (updState != UPD_AVAILABLE || !Update_CanInstall() || atomic_load(&updJob.running)) return false;
    snprintf(updDest, sizeof(updDest), "%s", Update_DestDir());
    snprintf(updJob.url, sizeof(updJob.url), "%s", updInfo.url);
    snprintf(updJob.digest, sizeof(updJob.digest), "%s", updInfo.digest);
    snprintf(updJob.dest, sizeof(updJob.dest), "%s", updDest);
    updJob.size = updInfo.size;
    updJob.kind = UPDJ_INSTALL;
    if (!UpdJob_Start(&updJob)) { updFailed = true; updFailUntil = GetTime() + 5.0; return false; }
    updState = UPD_INSTALLING;
    updStage = UPD_STAGE_START;
    updGot = 0;
    updTotal = updInfo.size;
    updFailed = false;
    updFailUntil = 0.0;
    return true;
}

static bool Update_Glow(void) { return updState == UPD_AVAILABLE || updState == UPD_INSTALLING || updState == UPD_RESTARTING; }

#endif
