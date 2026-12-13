/* gamelaunch.h - Launching a game: external menus, CRT session, environment, pad ports, LaunchGame
 * (child process) and StartEmbeddedGame (in-process). Part of main.c's single translation unit:
 * main.c includes it at this point of the file, after everything it uses. */
#ifndef NSO_GAMELAUNCH_H
#define NSO_GAMELAUNCH_H

static bool GameHasExternalMenu(const GameEntry *game)
{
#ifndef _WIN32
    /* Module games already use embed.h directly; every child game can use the
     * generic X11 bridge unless it has its own external-menu implementation. */
    return game && (game->externalMenu || !game->embeddedModule);
#else
    (void)game;
    return false;
#endif
}

static bool GameUsesMenuLauncher(const GameEntry *game)
{
#ifndef _WIN32
    return game && !game->externalMenu && !game->embeddedModule;
#else
    (void)game;
    return false;
#endif
}

static bool GameMenuDirectory(char *out, size_t cap, const GameEntry *game)
{
    char relative[256];
    int n;
    if (!game || !out || cap == 0) return false;
    if (game->stateDir && game->stateDir[0]) {
        snprintf(relative, sizeof(relative), "%s", game->stateDir);
    } else {
        const char *system = ActiveSystem() && ActiveSystem()->platform
            ? ActiveSystem()->platform->id : "games";
        snprintf(relative, sizeof(relative), "saves/menu/%s/%d", system, launchingGameIdx);
    }
    n = snprintf(out, cap, "%s", GetDataPath(relative));
    return n > 0 && (size_t)n < cap;
}

static void EnsureDirectoryTree(const char *path)
{
    char current[1200];
    size_t len = strlen(path);
    if (!len || len >= sizeof(current)) return;
    memcpy(current, path, len + 1);
    for (char *p = current + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (!DirectoryExists(current)) MakeDirectory(current);
            *p = '/';
        }
    }
    if (!DirectoryExists(current)) MakeDirectory(current);
}

/* CRT Effect fine settings (crtparams.h): a game that can run it gets a session (even with the effect off, so the
 * Suspend Menu can switch it) with its own steps (config/crtgeom/<system>/<title slug>.cfg) over the system defaults
 * (config/crtgeom/<system>/_default.cfg), and its own on / off switch in nso.cfg (crteffect.<system>.<slug>) over
 * the system's toggle. runPath: Mednafen's params file, NULL for in-process games. */
static void CrtSessionEnd(void) {
    float stock[CRTP_COUNT];
    for (int i = 0; i < CRTP_COUNT; i++) stock[i] = crtParamInfo[i].def;
    CrtSession_End();
    CrtGeom_SetParams(stock, false);
    CrtGeom_SetVirtualHeight(0.0f);
}

/* rawFrames: the hosted port draws the frame NSO captures unfiltered, so NSO applies the look to its frozen frame.
 * live: a change of the switch shows at once (in-process games), else on the next launch. Returns whether the
 * effect is on for the game. */
/* A game's key in config names: its title in lower case, runs of other characters as one '-' ("game" if empty). */
static const char *GameSlug(const GameEntry *game, char *slug, size_t cap) {
    size_t n = 0;
    for (const char *t = game->title ? game->title : ""; *t && n + 1 < cap; t++) {
        unsigned char c = (unsigned char)*t;
        if (isalnum(c)) slug[n++] = (char)tolower(c);
        else if (n && slug[n - 1] != '-') slug[n++] = '-';
    }
    while (n && slug[n - 1] == '-') n--;
    slug[n] = '\0';
    if (!n) snprintf(slug, cap, "game");
    return slug;
}

/* The NES map the game plays with (padui.h gamePad): its own (Suspend Menu > Controller, nso.cfg
 * nes.game.<slug>.map.*) over the system's. Mednafen NES games and SMBR; none for the others. */
static void Pad_GameBegin(const GameEntry *game) {
    char slug[128], cfg[2112];
    gamePadPrefix[0] = '\0';
    gamePadTurbo = false;
    if (!SysIsNes(currentSystem) || !GameHasPadOverride(game)) return;
    snprintf(gamePadPrefix, sizeof(gamePadPrefix), "nes.game.%s", GameSlug(game, slug, sizeof(slug)));
    gamePadTurbo = game->mednafen && game->mednafen[0];
    Lang_ConfigPath(cfg, sizeof(cfg));
    char *text = Cfg_ReadAll(cfg);
    PadMap_LoadGame(&PADSYS_NES, gamePadPrefix, &nesPad, &gamePad, text);
    free(text);
}

static bool CrtSessionBegin(const GameEntry *game, const char *runPath, bool rawFrames, bool live, bool perGame) {
    char slug[128], gamePath[2048], defPath[2048], cfg[2112], effectKey[160];
    const char *sys = systems[currentSystem].platform->id;
    GameSlug(game, slug, sizeof(slug));
    snprintf(gamePath, sizeof(gamePath), "%s", GetDataPath(TextFormat("config/crtgeom/%s/%s.cfg", sys, slug)));
    snprintf(defPath, sizeof(defPath), "%s", GetDataPath(TextFormat("config/crtgeom/%s/_default.cfg", sys)));
    CrtSession_Begin(gamePath, defPath, runPath);
    Lang_ConfigPath(cfg, sizeof(cfg));
    snprintf(effectKey, sizeof(effectKey), "crteffect.%s.%s", sys, slug);
    CrtSession_SetEffect(cfg, effectKey, sysSettings[currentSystem].crtgeom, live, perGame);
    crtSession.rawFrames = rawFrames;
    CrtGeom_SetParams(crtSession.val, crtSession.angleSet);
    CrtGeom_SetVirtualHeight(rawFrames ? 480.0f : 0.0f);
    return crtSession.on;
}

/* Is the port's binary built with tools/soh-nsocrt.patch? It carries a marker string. */
static bool CrtHookBuilt(const char *binary) {
    static const char marker[] = "nso-crtgeom-hook-v1";
    const size_t mlen = sizeof(marker) - 1;
    FILE *f = fopen(binary, "rb");
    if (!f) return false;
    static unsigned char buf[1 << 16];
    size_t keep = 0;
    bool found = false;
    for (;;) {
        size_t n = fread(buf + keep, 1, sizeof(buf) - keep, f);
        if (n == 0) break;
        size_t total = keep + n;
        for (size_t i = 0; i + mlen <= total && !found; i++) {
            const unsigned char *at = memchr(buf + i, marker[0], total - mlen - i + 1);
            if (!at) break;
            i = (size_t)(at - buf);
            found = memcmp(at, marker, mlen) == 0;
        }
        if (found) break;
        keep = total >= mlen ? mlen - 1 : total;
        memmove(buf, buf + total - keep, keep);
    }
    fclose(f);
    return found;
}

/* GameEntry.env: set each NAME=VALUE for the next spawn ('@' = NSO-relative
 * path), then put NSO's own values back once the child has its copy. */
#define GAME_ENV_MAX 8
static char gameEnvSpec[512];
static char *gameEnvWords[GAME_ENV_MAX];
static char *gameEnvSaved[GAME_ENV_MAX];
static int gameEnvCount = 0;

/* The env word N64PAD_SDL (a game's env): with a pad the player typed N64 and taught C buttons
 * connected, an SDL port gets HIDAPI off (all of it: SDL's own drivers would read the pad their
 * way) and NSO's mapping of that pad instead (ctrl.h Ctrl_SdlN64Mapping). */
static const char *const n64SdlVars[5] = { "SDL_JOYSTICK_HIDAPI", "SDL_JOYSTICK_HIDAPI_SWITCH", "SDL_JOYSTICK_HIDAPI_JOY_CONS", "SDL_GAMECONTROLLERCONFIG", "SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS" };
static char *n64SdlSaved[5];
static bool n64SdlSet = false;

static void N64SdlEnvSet(void)
{
    static char config[4096];
    char merged[5120];
    const char *old;
    n64SdlSet = false;
    if (Ctl_SdlN64Config(config, sizeof(config)) <= 0) return;
    for (int i = 0; i < 5; i++) {
        old = getenv(n64SdlVars[i]);
        n64SdlSaved[i] = old ? strdup(old) : NULL;
    }
    old = n64SdlSaved[3];
    snprintf(merged, sizeof(merged), "%s%s%s", old ? old : "", old && old[0] ? "\n" : "", config);
    NsoSetEnv(n64SdlVars[0], "0");
    NsoSetEnv(n64SdlVars[1], "0");
    NsoSetEnv(n64SdlVars[2], "0");
    NsoSetEnv(n64SdlVars[3], merged);
    NsoSetEnv(n64SdlVars[4], "1");
    n64SdlSet = true;
}

static void N64SdlEnvRestore(void)
{
    if (!n64SdlSet) return;
    for (int i = 0; i < 5; i++) {
        NsoSetEnv(n64SdlVars[i], n64SdlSaved[i]);
        free(n64SdlSaved[i]);
        n64SdlSaved[i] = NULL;
    }
    n64SdlSet = false;
}

static void GameEnvSet(const GameEntry *game)
{
    gameEnvCount = 0;
    if (!game->env || !game->env[0]) return;
    if (strstr(game->env, "N64PAD_SDL")) N64SdlEnvSet();
    snprintf(gameEnvSpec, sizeof(gameEnvSpec), "%s", game->env);
    gameEnvCount = NsoSplitWords(gameEnvSpec, gameEnvWords, GAME_ENV_MAX);
    for (int i = 0; i < gameEnvCount; i++) {
        char *eq = strchr(gameEnvWords[i], '=');
        const char *old;
        if (!eq) { gameEnvSaved[i] = NULL; continue; }
        *eq = '\0';
        old = getenv(gameEnvWords[i]);
        gameEnvSaved[i] = old ? strdup(old) : NULL;
        if (eq[1] == '@') {
            char path[1200];
            snprintf(path, sizeof(path), "%s", GetDataPath(eq + 2));
            if (!DirectoryExists(path)) MakeDirectory(path);
            NsoSetEnv(gameEnvWords[i], path);
        } else {
            NsoSetEnv(gameEnvWords[i], eq + 1);
        }
    }
}

static void GameEnvRestore(void)
{
    N64SdlEnvRestore();
    for (int i = 0; i < gameEnvCount; i++) {
        NsoSetEnv(gameEnvWords[i], gameEnvSaved[i]);
        free(gameEnvSaved[i]);
        gameEnvSaved[i] = NULL;
    }
    gameEnvCount = 0;
}

/* Ports that read their controls from a file beside their executable get the custom controller
 * mapping (padmap.h) written into it before they start; the rest of the file is the port's own.
 *  - the NESRecomp ports (the -recomp folders of repos/nes): config.ini, player 1's
 *    [Keyboard.Player1] and [Gamepad.Player1] sections (SDL names);
 *  - the snesrecomp ports (the -recomp folders of repos/snes): keybinds.ini [player1], keyboard
 *    only (these ports have no pad mapping of their own);
 *  - zelda3 and sm: zelda3.ini / sm.ini, the Controls lines of [KeyMap] and [GamepadMap].
 * OpenMadoola and OpenDana keep their bindings in their own formats and are not touched. */
static void PadPort_Apply(const GameEntry *game, const char *gameDir) {
    static char oldText[65536], newText[70000];
    char path[2400], binDir[512], base[64], iniName[96];
    const char *slash, *name = NULL;
    int mode = 0;   /* 1 NES config.ini, 2 snesrecomp keybinds.ini, 3 zelda3 / sm ini */
    size_t n = 0;
    if (game->mednafen || game->embeddedModule || !game->dir || !game->binary) return;
    slash = strrchr(game->binary, '/');
    snprintf(base, sizeof(base), "%s", slash ? slash + 1 : game->binary);
    if (nesPad.custom && strstr(game->dir, "repos/nes/") && strstr(game->dir, "-recomp")) { mode = 1; name = "config.ini"; }
    else if (snesPad.custom && strstr(game->dir, "repos/snes/") && strstr(game->dir, "-recomp")) { mode = 2; name = "keybinds.ini"; }
    else if (snesPad.custom && strstr(game->dir, "repos/snes/") && (!strcmp(base, "zelda3") || !strcmp(base, "sm"))) {
        snprintf(iniName, sizeof(iniName), "%s.ini", base);
        mode = 3;
        name = iniName;
    }
    if (!mode) return;
    snprintf(binDir, sizeof(binDir), "%.*s", slash ? (int)(slash - game->binary) : 0, game->binary);
    snprintf(path, sizeof(path), "%s/%s%s%s", gameDir, binDir, binDir[0] ? "/" : "", name);
    {
        char dir[2400];
        snprintf(dir, sizeof(dir), "%s/%s", gameDir, binDir);
        if (!DirectoryExists(dir)) return;
    }
    FILE *f = fopen(path, "r");
    if (f) { n = fread(oldText, 1, sizeof(oldText) - 1, f); fclose(f); }
    oldText[n] = '\0';
    if (mode == 3 && !f) return;   /* the port's own ini ships with it: never make a bare one */
    if (!(mode == 1 ? PadMap_IniMerge(oldText, &nesPad, newText, sizeof(newText))
          : mode == 2 ? PadMap_SnesKeybinds(oldText, &snesPad, newText, sizeof(newText))
                      : PadMap_ZeldaMerge(oldText, &snesPad, newText, sizeof(newText)))) return;
    if (f && strcmp(oldText, newText) == 0) return;
    f = fopen(path, "w");
    if (!f) { fprintf(stderr, "NSO: cannot write %s\n", path); return; }
    if (fputs(newText, f) < 0 || fclose(f) != 0) fprintf(stderr, "NSO: cannot write %s\n", path);
}

/* Save-state and external-menu environment of the next spawn (NSO_STATE_*, NSO_MENU_PARENT_*);
 * the pending state load is consumed. */
static void LaunchEnv_Session(const GameEntry *game, bool withMenu, bool withStates)
{
    if (withStates) {
        char stateDir[1100];
        snprintf(stateDir, sizeof(stateDir), "%s", GetDataPath(game->stateDir));
        if (!DirectoryExists(stateDir) && MakeDirectory(stateDir) != 0) {
            fprintf(stderr, "LaunchGame: cannot create %s\n", stateDir);
        }
        NsoSetEnv("NSO_STATE_DIR", stateDir);
        NsoSetEnv("NSO_STATE_LOAD", stateLoadPath[0] ? stateLoadPath : NULL);
    }
#if !defined(_WIN32)
    if (withMenu) {
        char parentPid[32];
        snprintf(parentPid, sizeof(parentPid), "%ld", (long)getpid());
        NsoSetEnv("NSO_MENU_PARENT_PID", parentPid);
        void *nativeWindow = GetWindowHandle();
        if (nativeWindow) {
            char parentWindow[32];
            snprintf(parentWindow, sizeof(parentWindow), "%lu", *(unsigned long *)nativeWindow);
            NsoSetEnv("NSO_PARENT_WINDOW_ID", parentWindow);
        }
    }
#endif
    stateLoadPath[0] = '\0';
}

/* The pad map words of a Mednafen game (its launch and LivePad_Write): NES / SNES / Mega Drive, the controller
 * mapping of Settings > Controller (padmap.h), when the player made one (the NES: the game's own, Suspend Menu >
 * Controller). Bound to each player's pad connected now (ctl_ui.h). The saved joydev is only the layout
 * the map was recorded in: bus (USB vs Bluetooth) and axis count differ. 0 for the other systems. */
static int Launch_PadWords(const GameEntry *game, char *buf, size_t cap, char **words, int max)
{
    const PadSys *launchPad = !strcmp(game->mednafen, "nes") ? &PADSYS_NES : !strcmp(game->mednafen, "snes") ? &PADSYS_SNES
                          : !strcmp(game->mednafen, "md") ? &PADSYS_MD : NULL;
    if (!launchPad) return 0;
    const PadSysMap *padMap1 = launchPad == &PADSYS_NES ? Pad_GameMap() : launchPad == &PADSYS_SNES ? &snesPad : &mdPad;
    int n = Ctl_MednafenWords(launchPad, padMap1, buf, cap, words, max);
    /* without a map of its own the Mega Drive still plays with the six-button pad (X Y Z, Mode) */
    if (!n) n = PadMap_MednafenTypeWords(launchPad, 1, buf, cap, words, max);
    /* the NES's default map: its words too, or the turbo (empty a / b) of the game before would stay */
    if (!n && launchPad == &PADSYS_NES) n = PadMap_MednafenDefaultWords(buf, cap, words, max);
    return n;
}

/* Suspend Menu > Controller closed on a running Mednafen game: the map it has now (Launch_PadWords, as at launch)
 * goes to <its home>/nso-padmap.live, which the paused game applies as it resumes (the patched Mednafen's
 * input.cpp, NSO_PADMAP_LIVE): remaps and Turbo without a restart. */
static void LivePad_Write(const GameEntry *game)
{
    static char buf[12288], text[16384];
    char *words[8 * PAD_MAX_BTN + 16], path[1260], tmp[1270];
    if (!game || !game->mednafen || !game->mednafen[0]) return;
    int n = Launch_PadWords(game, buf, sizeof(buf), words, (int)(sizeof(words) / sizeof(words[0])));
    if (n <= 0 || PadMap_LiveText(words, n, text, sizeof(text)) <= 0) return;
    snprintf(path, sizeof(path), "%s/nso-padmap.live", GetDataPath(TextFormat("saves/%s/mednafen", game->mednafen)));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (!Cfg_WriteAll(tmp, text) || rename(tmp, path) != 0) {
        remove(tmp);
        fprintf(stderr, "NSO: cannot write %s\n", path);
    }
}

/* Mednafen: its home and states folder, the pad map words, CRT Effect, the rewind buffer and the
 * argument list (mednafenArgv points into a static buffer). False when the command line does not fit. */
static bool LaunchEnv_Mednafen(const GameEntry *game, const char *menuDir, const char *mednafenRom, char *mednafenHome,
                               size_t homeCap, char **mednafenArgv, int argvCap, int *mednafenArgc)
{
    char mednafenStates[1240];
    static char mednafenArgs[16384], padArgs[12288];   /* up to 4 players' maps */
    char *padWords[8 * PAD_MAX_BTN + 16], padLive[1260];
    int padCount;
    /* Mednafen keeps its config and saves under saves/<module>/mednafen. */
    snprintf(mednafenHome, homeCap, "%s", GetDataPath(TextFormat("saves/%s/mednafen", game->mednafen)));
    snprintf(mednafenStates, sizeof(mednafenStates), "%s/mcs", mednafenHome);
    EnsureDirectoryTree(mednafenStates);
    /* "Show controls in game": the caption bar is drawn over the game (rewind.h): at its start and
     * while rewinding. The window is always full size. */
    bool showBar = sysSettings[currentSystem].showControls;
    /* NES / SNES / Mega Drive: the controller mapping (Launch_PadWords); also handed over live (LivePad_Write). */
    padCount = Launch_PadWords(game, padArgs, sizeof(padArgs), padWords, (int)(sizeof(padWords) / sizeof(padWords[0])));
    snprintf(padLive, sizeof(padLive), "%s/nso-padmap.live", mednafenHome);
    remove(padLive);   /* never the last run's */
    NsoSetEnv("NSO_PADMAP_LIVE", padLive);
    /* CRT Effect: Mednafen's own OpenGL path runs shaders/crtgeom.glsl ("nsocrt" shader of the patched
     * Mednafen). Its beam scanlines follow the Scanlines toggle (NSO_CRTGEOM_SCAN). */
    char crtShader[1200];
    snprintf(crtShader, sizeof(crtShader), "%s", GetDataPath("shaders/crtgeom.glsl"));
    /* the fine settings: a file the patched Mednafen re-reads whenever it changes (the End menu's
     * CRT Effect screen rewrites it while the game is paused). Its shader is picked at launch: the End menu's
     * on / off switch is saved for the next one. */
    char crtRun[1260];
    snprintf(crtRun, sizeof(crtRun), "%s/nso-crtgeom.params", mednafenHome);
    bool crt = false;
    if (FileExists(crtShader)) crt = CrtSessionBegin(game, crtRun, false, false, true);
    else CrtSessionEnd();
    NsoSetEnv("NSO_CRTGEOM_SHADER", crt ? crtShader : NULL);
    NsoSetEnv("NSO_CRTGEOM_PARAMS", crt ? crtRun : NULL);
    NsoSetEnv("NSO_CRTGEOM_SCAN", sysSettings[currentSystem].scanlines ? "1" : "0");
    *mednafenArgc = NsoMednafenArgvEx(game->mednafen, sysSettings[currentSystem].pixel,
                                     sysSettings[currentSystem].scanlines, crt,
                                     strcmp(game->mednafen, "nes") == 0 ? sysSettings[currentSystem].scale : 0, mednafenRom,
                                     GetScreenWidth(), GetScreenHeight(), mednafenArgs, sizeof(mednafenArgs), mednafenArgv,
                                     argvCap, padWords, padCount);
    if (!*mednafenArgc) {
        fprintf(stderr, "LaunchGame: Mednafen command line too long\n");
        return false;
    }
    NsoSetEnv("MEDNAFEN_HOME", mednafenHome);
    NsoSetEnv("NSO_EMU_STATE_DIR", mednafenStates);
    char rewindShm[1260];
    snprintf(rewindShm, sizeof(rewindShm), "%s/nso-rewind.shm", mednafenHome);
#if !defined(_WIN32)
    remove(rewindShm);   /* a new file, so nothing maps the last run's */
    Rewind_Begin(rewindShm, menuDir, sysSettings[currentSystem].pixel || ActiveEmbedScreen().scale > 0,
                 sysSettings[currentSystem].scanlines, crt, showBar);
#endif
    NsoSetEnv("NSO_REWIND_SHM", rewindShm);
    return true;
}

/* CRT Effect inside a port built with tools/soh-nsocrt.patch (it runs the shader in its own renderer, chosen at
 * launch: the End menu's on / off switch is saved for the next one). */
static void LaunchEnv_CrtHook(const GameEntry *game, const char *gameDir, const char *menuDir)
{
    /* A port built with tools/soh-nsocrt.patch runs the shader in its own renderer; its frame for the
     * End menu is plain and NSO filters that one (CrtSession.rawFrames). */
    char hookShader[1200], hookBin[2400], hookRun[1260];
    snprintf(hookShader, sizeof(hookShader), "%s", GetDataPath("shaders/crtgeom.glsl"));
    snprintf(hookBin, sizeof(hookBin), "%s/%s", gameDir, game->binary);
    snprintf(hookRun, sizeof(hookRun), "%s/nso-crtgeom.params", menuDir);
    if (menuDir[0] && FileExists(hookShader) && CrtHookBuilt(hookBin)) {
        if (!CrtSessionBegin(game, hookRun, true, false, false)) return;
        if (GameUsesMenuLauncher(game)) {
            /* no bridge of its own: NSO's menu launcher asks the game for plain frames before stopping it */
            char plainFlag[1260], plainAck[1270];
            snprintf(plainFlag, sizeof(plainFlag), "%s/nso-crt-plain", menuDir);
            snprintf(plainAck, sizeof(plainAck), "%s.ack", plainFlag);
            remove(plainFlag);
            remove(plainAck);
            NsoSetEnv("NSO_CRTGEOM_PLAIN", plainFlag);
        }
        NsoSetEnv("NSO_CRTGEOM_SHADER", hookShader);
        NsoSetEnv("NSO_CRTGEOM_SCAN", "1");   /* N64: always with its beam lines (no Scanlines toggle) */
        NsoSetEnv("NSO_CRTGEOM_PARAMS", hookRun);
    }
}

/* Unset what LaunchGame set for the spawn. */
static void LaunchEnv_Clear(const GameEntry *game, bool mednafenSet, bool withStates, bool withMenu)
{
    if (game->appDir) NsoSetEnv("APP_FOLDER_PATH", NULL);
    if (mednafenSet) {
        NsoSetEnv("MEDNAFEN_HOME", NULL);
        NsoSetEnv("NSO_EMU_STATE_DIR", NULL);
        NsoSetEnv("NSO_REWIND_SHM", NULL);
        NsoSetEnv("NSO_PADMAP_LIVE", NULL);
    }
    if (withStates) {
        NsoSetEnv("NSO_STATE_DIR", NULL);
        NsoSetEnv("NSO_STATE_LOAD", NULL);
    }
#if !defined(_WIN32)
    if (withMenu) {
        NsoSetEnv("NSO_MENU_PARENT_PID", NULL);
        NsoSetEnv("NSO_PARENT_WINDOW_ID", NULL);
        NsoSetEnv("NSO_MENU_DIR", NULL);
    }
#endif
}

NsoProc LaunchGame(const GameEntry *game) {
    if (game && game->mednafen && game->mednafen[0])
        NsoMednafenRecheck();
    if (!GameIsLaunchable(game)) {
        fprintf(stderr, "LaunchGame: game is display-only or invalid\n");
        return NsoProcNone();
    }
    if (game->mednafen && game->mednafen[0] && !NsoBundledMednafen()) {
        fprintf(stderr, "LaunchGame: bundled Mednafen is missing\n");
        return NsoProcNone();
    }

    /* Games with save states get NSO_STATE_DIR (where to write states) and,
     * when resuming, NSO_STATE_LOAD (state to load at start). */
    bool withStates = game->stateDir && game->stateDir[0] != '\0';
    bool withMenu = GameHasExternalMenu(game);
    char menuDir[1200] = { 0 };
    if (withMenu && GameMenuDirectory(menuDir, sizeof(menuDir), game)) {
        EnsureDirectoryTree(menuDir);
#if !defined(_WIN32)
        char windowPath[1240], actionPath[1240];
        snprintf(windowPath, sizeof(windowPath), "%s/nso-menu-window", menuDir);
        snprintf(actionPath, sizeof(actionPath), "%s/nso-menu-action", menuDir);
        remove(windowPath);
        remove(actionPath);
#endif
        NsoSetEnv("NSO_MENU_DIR", menuDir);
    }
    LaunchEnv_Session(game, withMenu, withStates);

    /* Copy out of GetDataPath's static buffer before any further use. */
    char gameDir[2048];
    snprintf(gameDir, sizeof(gameDir), "%s", GetDataPath(game->dir));
    if (game->romImport) {
        NsoPrepareRomImport(gameDir, game->binary, game->romImport);
    }
    PadPort_Apply(game, gameDir);
    if (game->appDir) {
        char appDir[1200];
        snprintf(appDir, sizeof(appDir), "%s", GetDataPath(game->appDir));
        if (!DirectoryExists(appDir)) MakeDirectory(appDir);
        NsoSetEnv("APP_FOLDER_PATH", appDir);
    }
    CrtSessionEnd();   /* only a Mednafen game or a hooked port below can have one */
    NsoSetEnv("NSO_CRTGEOM_SHADER", NULL);
    NsoSetEnv("NSO_CRTGEOM_PARAMS", NULL);
    NsoSetEnv("NSO_CRTGEOM_SCAN", NULL);
    NsoSetEnv("NSO_CRTGEOM_PLAIN", NULL);
    char mednafenHome[1200] = { 0 };
    char mednafenRom[1200];
    char *mednafenArgv[256];
    int mednafenArgc = 0;
    if (game->mednafen && game->rom) {   /* the ROM (a patched copy for a patch version) */
        char romRel[1200];
        const char *use = game->rom;
        if (Rom_ResolveRel(game->rom, romRel, sizeof(romRel))) use = romRel;
        use = Version_LaunchRom(currentSystem, game, use, romRel, sizeof(romRel));
        snprintf(mednafenRom, sizeof(mednafenRom), "%s", GetDataPath(use));
    }
    Pad_GameBegin(game);
    if (game->mednafen && game->rom
        && !LaunchEnv_Mednafen(game, menuDir, mednafenRom, mednafenHome, sizeof(mednafenHome), mednafenArgv,
                               (int)(sizeof(mednafenArgv) / sizeof(mednafenArgv[0])), &mednafenArgc))
        return NsoProcNone();
    if (game->crtHook && !game->mednafen && sysSettings[currentSystem].crtgeom) LaunchEnv_CrtHook(game, gameDir, menuDir);
    GameEnvSet(game);
#if !defined(_WIN32)
    /* Rumble off: the game's SDL rumble calls do nothing (src/norumble.c). */
    char *preloadSaved = getenv("LD_PRELOAD") ? strdup(getenv("LD_PRELOAD")) : NULL;
    if (!sysSettings[currentSystem].rumble) {
        char shim[2400], preload[3800];
        snprintf(shim, sizeof(shim), "%s", GetDataPath("nso-norumble.so"));
        if (!FileExists(shim))
            snprintf(shim, sizeof(shim), "%s/nso-norumble.so", NsoExeDir());
        if (FileExists(shim)) {
            snprintf(preload, sizeof(preload), "%s%s%s", shim, preloadSaved ? ":" : "", preloadSaved ? preloadSaved : "");
            NsoSetEnv("LD_PRELOAD", preload);
        }
    }
#endif
    /* argv: [nso --menu-launcher] binary [GameEntry.args...] */
    char argsBuf[512];
    char *argv[320];
    int argc = 0;
    snprintf(argsBuf, sizeof(argsBuf), "%s", game->args ? game->args : "");
    NsoProc proc;
#if !defined(_WIN32)
    char self[4096];
    ssize_t selfLen = 0;
    if (GameUsesMenuLauncher(game)) {
        selfLen = readlink("/proc/self/exe", self, sizeof(self) - 1);
        if (selfLen > 0) {
            self[selfLen] = '\0';
            /* A rebuilt/updated nso replaces the file under a running one: the kernel then
             * reports "<path> (deleted)", which cannot be exec'd, so no external game
             * (every Mednafen NES/SNES game, every port) would open until a restart. The
             * path itself is the new binary. */
            static const char deleted[] = " (deleted)";
            if ((size_t)selfLen > sizeof(deleted) - 1
                && strcmp(self + selfLen - (sizeof(deleted) - 1), deleted) == 0)
                self[selfLen - (sizeof(deleted) - 1)] = '\0';
            argv[argc++] = self;
            argv[argc++] = (char *)"--menu-launcher";
            NsoSetEnv("NSO_START_KEYS", game->startKeys);
        } else {
            perror("readlink /proc/self/exe failed");
        }
    }
#endif
    if (game->mednafen && game->mednafen[0] && NsoBundledMednafen())
        argv[argc++] = (char *)NsoBundledMednafen();
    else
        argv[argc++] = (char *)game->binary;
    argc += NsoSplitWords(argsBuf, argv + argc, (int)(sizeof(argv) / sizeof(argv[0])) - argc - 1);
    for (int i = 0; i < mednafenArgc && argc < (int)(sizeof(argv) / sizeof(argv[0])) - 1; i++)
        argv[argc++] = mednafenArgv[i];
    argv[argc] = NULL;
    {
        char spawnDir[2400];
        snprintf(spawnDir, sizeof(spawnDir), "%s", gameDir);
        if (game->mednafen && game->mednafen[0])
            NsoMednafenDir(spawnDir, sizeof(spawnDir));
        proc = NsoSpawnArgv(spawnDir, argv);
    }
#if !defined(_WIN32)
    if (selfLen > 0) NsoSetEnv("NSO_START_KEYS", NULL);
#endif
    GameEnvRestore();
#if !defined(_WIN32)
    NsoSetEnv("LD_PRELOAD", preloadSaved);
    free(preloadSaved);
#endif

    LaunchEnv_Clear(game, mednafenHome[0] != 0, withStates, withMenu);
    return proc;
}

/* Embedded card: module = dir/binary. If embedRomKey is set, module data
 * comes from that config path, else from embedDataDefault (cards whose key names a folder).
 * Self-contained modules use stateDir as data_path. */
static bool StartEmbeddedGame(const GameEntry *game) {
    char module[2304], dataPath[2048];
    if (game->embedRomKey && game->embedRomKey[0]) {
        char cfg[2112], rom[1024];
        Lang_ConfigPath(cfg, sizeof(cfg));
        char *text = Cfg_ReadAll(cfg);
        const PortAsset *pa = PortGet_ForModule(game->dir, game->binary);
        if (!text || !Cfg_Get(text, game->embedRomKey, rom, sizeof(rom))) rom[0] = '\0';
        free(text);
        if (pa && pa->build) {   /* built here: the game (and its assets) is in the library; data = its save folder */
            if (rom[0]) snprintf(dataPath, sizeof(dataPath), "%s", rom[0] == '/' ? rom : GetDataPath(rom));
            else snprintf(dataPath, sizeof(dataPath), "%s", GetDataPath(pa->dataDir));
            EnsureDirectoryTree(dataPath);
        } else if (pa) {   /* found by its SHA-1, only read */
            if (!PortGet_Rom(pa, rom, dataPath, sizeof(dataPath))) { stateLoadPath[0] = '\0'; return false; }
        } else {
            const char *src = Embed_DataSource(rom, game->embedDataDefault);
            if (!src) { stateLoadPath[0] = '\0'; return false; }
            snprintf(dataPath, sizeof(dataPath), "%s", src[0] == '/' ? src : GetDataPath(src));
            if (!rom[0]) EnsureDirectoryTree(dataPath);   /* the default folder is NSO's own: made on first start */
        }
    } else {
        if (!game->embeddedModule) { stateLoadPath[0] = '\0'; return false; }
        snprintf(dataPath, sizeof(dataPath), "%s",
                 GetDataPath(game->stateDir ? game->stateDir : game->dir));
        EnsureDirectoryTree(dataPath);
    }
    snprintf(module, sizeof(module), "%s/%s", GetDataPath(game->dir), game->binary);
    Embed_Stop();   /* relaunched before the back transition ended */
    {   /* players 1-4 on the pads Change Grip/Order gave them (ctl_ui.h) */
        int pads[4];
        Ctl_EmbedPads(pads);
        Embed_SetPlayerPads(pads);
    }
    if (GameExitActive()) GameExit_Reset();
    bool crtSwitch = GameHasCrtSwitch(game);
    if (CrtGeom_Ready() && (crtSwitch || sysSettings[currentSystem].crtgeom)) CrtSessionBegin(game, NULL, false, true, crtSwitch);
    else CrtSessionEnd();
    Pad_GameBegin(game);
    Embed_UseMenuPadMap();
    /* Rumble: NSO plays the module's motor (n64pad.h); AeroGauge drives its own pad. */
    N64Pad_SetEnabled(sysSettings[currentSystem].rumble);
    NsoSetEnv("AERO_RUMBLE", sysSettings[currentSystem].rumble ? "1" : "0");
    Embed_SetRewindTap(true);   /* every in-process game: a snapshot a second, the rewind screen jumps to one */
    bool ok = Embed_Start(module, dataPath, game->stateDir ? GetDataPath(game->stateDir) : NULL, stateLoadPath);
    stateLoadPath[0] = '\0';
    Embed_SetPadItem(ok && gamePadPrefix[0]);
#ifndef _WIN32
    /* Rewind / fast forward (rewind.h local mode): the screen Mednafen games have */
    if (ok && Embed_CanRewind()) {
        float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
        int fw, fh;
        Embed_FrameSize(&fw, &fh);
        Rewind_BeginLocal(sysSettings[currentSystem].pixel || ActiveEmbedScreen().scale > 0, sysSettings[currentSystem].scanlines,
                          crtSession.shown && CrtGeom_Ready(), sysSettings[currentSystem].showControls,
                          Embed_Dest(ActiveEmbedScreen(), sw, sh, fw, fh), fw, fh);
        Rewind_SetLocalFps(Embed_Fps());   /* one thumbnail per second of the game (SM64: 30 frames) */
        rewindN64 = SysIsN64(currentSystem);
        Rewind_SetN64(rewindN64);
        Rewind_SetTap(true);   /* a snapshot a second (embed.h): the chosen thumbnail is one jump */
    }
#endif
    return ok;
}

#endif
