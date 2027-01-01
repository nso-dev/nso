/* transitions.h - Screen transitions: game enter / exit, entering a system (splash, enter
 * animation), the mosaic and its slide back to the systems menu. Part of main.c's single
 * translation unit: main.c includes it at this point of the file, after everything it uses. */
#ifndef NSO_TRANSITIONS_H
#define NSO_TRANSITIONS_H

static void GameExit_Reset(void)
{
    gameExitPhase = GAME_EXIT_NONE;
    gameExitT = 0.0f;
    gameExitCloseStarted = false;
    gameExitHandoff = false;
    Embed_ExitOverlayDestroy();
}

static void GameExit_Begin(void)
{
    gameExitPhase = GAME_EXIT_FADE;
    gameExitT = 0.0f;
    gameExitCloseStarted = false;
    gameExitHandoff = false;
    /* Start the visible-screen reload during the fade so the grid is ready
     * before the black rectangle shrinks away. */
    FrontendArts_Reload();
    Embed_ExitOverlaySet(0.0f);
}

static bool GameExit_GameGone(void)
{
    if (liveParking && !live.parked && !gameExitCloseStarted) return false;
    if (Embed_IsExternal()) return Embed_ExternalChildGone();
    if (Embed_IsActive()) return Embed_IsParked();
    return true;
}

static void GameExit_Step(float dt)
{
    if (gameExitPhase == GAME_EXIT_FADE) {
        gameExitT += dt / GAME_FADE_SEC;
        if (gameExitT >= 1.0f) {
            gameExitT = 1.0f;
            gameExitPhase = GAME_EXIT_CLOSE;
        }
        Embed_ExitOverlaySet(gameExitT);
    }
    if (gameExitPhase == GAME_EXIT_CLOSE) {
        Embed_ExitOverlaySet(1.0f);
        if (!gameExitCloseStarted) {
            gameExitCloseStarted = true;
            /* Only now, with the screen fully covered, hide the child and park. */
            if (Embed_IsExternal()) {
                Embed_ExternalSetChildVisible(false);
            } else if (live.external && NsoProcOk(live.pid)) {
#ifndef _WIN32
                /* Pause via the launcher (SIGUSR1). Skip if the End menu already did. */
                kill(live.pid, SIGUSR1);
#endif
            }
            if (live.window) Embed_UnmapWindow(live.window);
            if (liveParking) Live_FinishPark();
            else Embed_Stop();
            if (liveClosing) Live_Close();
            currentState = MOSAIC;
        }
        if (GameExit_GameGone() && CoverLoader_VisibleReady())
            gameExitHandoff = true;
    } else if (gameExitPhase == GAME_EXIT_REVEAL) {
        gameExitT += dt / GAME_COVER_SEC;
        if (gameExitT >= 1.0f) GameExit_Reset();
    }
}

static void GameEnter_Reset(void)
{
    gameEnterPhase = GAME_ENTER_NONE;
    gameEnterT = 0.0f;
    gameEnterStarted = false;
    gameEnterHadFrame = false;
    gameEnterHandoff = false;
    gameEnterFailed = false;
    Embed_ExitOverlayDestroy();
}

static void GameEnter_Begin(void)
{
    Sfx_Play(SFX_GAME_OPEN);
    gameEnterPhase = GAME_ENTER_GROW;
    gameEnterT = 0.0f;
    gameEnterStarted = false;
    gameEnterHadFrame = false;
    gameEnterHandoff = false;
    gameEnterFailed = false;
}

static unsigned long GameEnter_PollChildWindow(void)
{
    char menuDir[1200];
    const GameEntry *g;
    if (live.window) return live.window;
    if (launchingGameIdx < 0 || launchingGameIdx >= ActiveGameCount()) return 0;
    g = &ActiveGames()[launchingGameIdx];
    if (!GameMenuDirectory(menuDir, sizeof(menuDir), g)) return 0;
    return Embed_MenuWindowId(menuDir);
}

static bool GameEnter_FirstFrameReady(void)
{
    unsigned long w;
    if (currentState == EMBED && Embed_IsActive() && !Embed_IsParked())
        return gameEnterHadFrame;
    w = GameEnter_PollChildWindow();
    return w != 0 && Embed_WindowIsViewable(w);
}

static void GameEnter_StartGame(void)
{
    const GameEntry *launched;
    if (launchingGameIdx < 0 || launchingGameIdx >= ActiveGameCount()) {
        gameEnterFailed = true;
        currentState = MOSAIC;
        return;
    }
    launched = &ActiveGames()[launchingGameIdx];
    if (!Modes_Allows(currentSystem, launched)) {   /* Borrow / Completionist modes */
        gameEnterFailed = true;
        currentState = MOSAIC;
        return;
    }
    if (Live_IsSame(currentSystem, launchingGameIdx)) {
        Live_Resume();
        liveShowAfterFrame = false;
        FrontendArts_Unload(launchingGameIdx);
        if (live.window) {
            Embed_ExitOverlaySet(1.0f);
            Embed_MapExternalWindow(live.window);
            Embed_ExitOverlaySet(1.0f);
        }
        return;
    }
    /* Cover first, then kill the parked game while it stays unmapped/stopped. */
    Embed_ExitOverlaySet(1.0f);
    if (live.window) Embed_UnmapWindow(live.window);
    if (live.parked) Live_CloseHidden();
    if (launched->embeddedModule) {
        if (StartEmbeddedGame(launched)) {
            currentState = EMBED;
            FrontendArts_Unload(launchingGameIdx);
        } else {
            gameEnterFailed = true;
            currentState = MOSAIC;
        }
        return;
    }
    /* Child windows map on top of NSO: raise the overlay first. */
    Embed_ExitOverlaySet(1.0f);
    if (NsoProcOk(gamePid = LaunchGame(launched))) {
        waitingForGame = true;
        externalQuitting = false;
        FrontendArts_Unload(launchingGameIdx);
    } else {
        gameEnterFailed = true;
        currentState = MOSAIC;
        Embed_ExitOverlayDestroy();
    }
}

static void GameEnter_Step(float dt)
{
    if (gameEnterPhase == GAME_ENTER_GROW) {
        gameEnterT += dt / GAME_COVER_SEC;
        if (gameEnterT >= 1.0f) {
            gameEnterT = 1.0f;
            gameEnterPhase = GAME_ENTER_START;
        }
    }
    if (gameEnterPhase == GAME_ENTER_START) {
        if (!gameEnterStarted) {
            gameEnterStarted = true;
            GameEnter_StartGame();
            if (gameEnterFailed) {
                gameEnterPhase = GAME_ENTER_FADE;
                gameEnterT = 0.0f;
            }
        }
        if (currentState == EMBED && Embed_IsActive()) {
            if (Embed_Update(dt)) gameEnterHadFrame = true;
        }
        if (!gameEnterFailed) {
            if (GameEnter_FirstFrameReady()) gameEnterHandoff = true;
            Embed_ExitOverlaySet(1.0f);
        }
    } else if (gameEnterPhase == GAME_ENTER_FADE) {
        gameEnterT += dt / GAME_FADE_SEC;
        if (gameEnterT > 1.0f) gameEnterT = 1.0f;
        Embed_ExitOverlaySet(1.0f - gameEnterT);
        if (gameEnterT >= 1.0f) {
            unsigned long w = gameEnterFailed ? 0 : GameEnter_PollChildWindow();
            bool failed = gameEnterFailed;
            GameEnter_Reset();
            isLaunching = false;
            if (failed) {
                currentState = MOSAIC;
                BeginMosaicEnterIntro();
            } else {
                if (currentState != EMBED) currentState = MOSAIC;
                if (w) Embed_FocusWindow(w);
            }
        }
    }
}

static void BeginMosaicEnterIntro(void) {
    /* Leave-game / process-exit / park all come through here: start the
     * visible-screen reload during the exit animation, so the menu is
     * usable at once. No-op if arts were never parked (splash path). */
    FrontendArts_Reload();
    MenuArts_Unload();
    for (int i = 0; i < MAX_GAMES; i++) {
        animScales[i] = 1.0f;
    }
    mosaicIntroPhase = MOSAIC_INTRO_DELAY;
    mosaicIntroTimer = MOSAIC_GROW_DELAY_SEC;
    InfoBar_Reset(); /* mosaic bar opens after grow */
}

/* Everything a system's grid needs, built once, the first time the system is opened (A on its tile, or a
 * return into its grid): wiki covers, ROM versions, custom order, cover sizes, sort and filters. A system
 * nobody opens costs nothing at boot. */
static bool sysPrepared[MAX_SYSTEMS];

static void System_Prepare(int s)
{
    if (s < 0 || s >= systemCount || sysPrepared[s]) return;
    sysPrepared[s] = true;
    Version_Install(s);
    Order_Load(s);
    CoverSize_Probe(s);
    SortPanel_Prepare(s);
}


static void StartEnterMosaic(void) {
    if (trans.sliding) { home.enterGame = -1; return; }

    System_Prepare(currentSystem);

    Hide_Resync(false);   /* games installed since the last visit */
    if (ActiveGameTotal() <= 0) { home.enterGame = -1; return; }   /* nothing playable still opens the (empty) grid */

    if (home.enterGame >= 0 && home.enterGame < ActiveGameCount()) {
        GameIdx = home.enterGame;
        GridLayout enterGrid = GetGridLayout();
        viewportY = GridClampViewportY(&enterGrid, home.enterViewY, ActiveGameCount());
        home.enterGame = -1;
    } else {
        GameIdx = 0;
        viewportY = 0.0f;
        home.enterGame = -1;
    }
    targetViewportY = viewportY;
    viewportSlideFromY = viewportY;
    viewportSlideT = 1.0f;

    /* Covers load during the splash (UpdateSplash); start from a clean set. */
    UnloadAllBoxarts();
    MosaicBlur_HoldEnd();
    mosaicRevealWait = true;
    CoverReload_Stamp("reveal-wait");
    CoverLoader_Start();

    /* Rail visible under system art as the mosaic is revealed. */
    sidebar.open = false;
    sidebar.width = SidebarRailWidth();
    sidebar.targetWidth = sidebar.width;

    /* Hide info bars under the slide; intro starts when slide completes. */
    InfoBar_Reset();
    for (int i = 0; i < MAX_GAMES; i++) {
        animScales[i] = 1.0f;
    }
    mosaicIntroPhase = MOSAIC_INTRO_NONE;

    menuBarFocus = -1;
    powerDialogOpen = false;
    if (ctlOpen) Ctl_Close();
    if (dlOpen) Downloads_Close();
    if (albumOpen) Album_Close();
    /* Splash first: the enter transition over the menu, then the system's own art. */
    EnterFonts_Load();
    currentState = SPLASH;
    splashTimer = 0.0f;
    enterT = 0.0f;   /* the A press: enteranim.h runs from here */
    enterJinglePending = true;
    splashJingle = -1;
}

/* Full-screen system art (letterboxed to fit, like the original menu). */
static void DrawSystemArtTint(float offsetX, Color tint) {
    Texture2D tex = ActiveSystem()->platform->texture;
    float sw = (float)GetScreenWidth();
    float sh = (float)GetScreenHeight();
    if (tex.id == 0) {
        /* No system art (user-supplied, not in the repo): console name only. */
        const char *name = ActiveSystem()->platform->name;
        if (!name || slotFont.texture.id == 0) return;
        float fs = sh * 0.08f;
        Vector2 m = MeasureTextEx(slotFont, name, fs, 2.0f);
        DrawTextEx(slotFont, name, (Vector2){ offsetX + (sw - m.x) * 0.5f, (sh - m.y) * 0.5f },
                   fs, 2.0f, LIGHTGRAY);
        return;
    }
    float scale = fminf(sw / (float)tex.width, sh / (float)tex.height);
    float w = (float)tex.width * scale;
    float h = (float)tex.height * scale;
    DrawTexturePro(tex, (Rectangle){ 0, 0, (float)tex.width, (float)tex.height },
                   (Rectangle){ offsetX + (sw - w) * 0.5f, (sh - h) * 0.5f, w, h },
                   (Vector2){ 0 }, 0.0f, tint);
}

static void DrawSystemArt(float offsetX) { DrawSystemArtTint(offsetX, WHITE); }

/* White logo of the enter transition: a Nerd Font glyph's bitmap (the Nintendo wordmark) drawn
 * with its centre at (cx, cy), width w, rotated by deg. */
static void DrawEnterLogoGlyph(float cx, float cy, float w, float deg, float alpha) {
    if (!enterLogoOk) return;
    int gi = GetGlyphIndex(enterLogoFont, ENTER_LOGO_CP);
    Rectangle src = enterLogoFont.recs[gi];
    float h = w * src.height / src.width;
    DrawTexturePro(enterLogoFont.texture, src, (Rectangle){ cx, cy, w, h }, (Vector2){ w * 0.5f, h * 0.5f },
                   deg, Fade(WHITE, alpha));
}

/* System name, right-aligned (right edge x, vertical centre cy). Every letter flips like a card
 * about its own horizontal axis, each a little out of phase (EnterAnim_LetterAngle): height
 * scales by cos(angle), with a little perspective (the half turning towards the viewer grows
 * slightly wider). All letters are face-on while the word holds. */
static void DrawEnterPortsText(float x, float cy, float size, float t, float alpha) {
    if (!enterTextOk) return;
    const char *text = ActiveSystem()->platform && ActiveSystem()->platform->name
        ? ActiveSystem()->platform->name : "NSO";
    const int n = (int)strlen(text);
    const float spacing = size * 0.02f;
    Vector2 whole = MeasureTextEx(enterTextFont, text, size, spacing);
    Color c = Fade(WHITE, alpha);
    for (int i = 0; i < n; i++) {
        if (text[i] == ' ') continue;
        char prefix[48] = { 0 }, one[2] = { text[i], 0 };
        memcpy(prefix, text, (size_t)i);
        float ox = i ? MeasureTextEx(enterTextFont, prefix, size, spacing).x : 0.0f;
        float lw = MeasureTextEx(enterTextFont, one, size, 0.0f).x;
        float rad = EnterAnim_LetterAngle(t, i, n) * (float)PI / 180.0f;
        float sy = cosf(rad), sx = 1.0f + 0.10f * fabsf(sinf(rad));
        if (fabsf(sy) < 0.01f) continue;   /* edge-on */
        rlPushMatrix();
        rlTranslatef(x - whole.x + ox + lw * 0.5f, cy, 0.0f);
        rlScalef(sx, sy, 1.0f);
        for (int pass = 0; pass < 2; pass++)   /* a second pass a hair to the right: bolder strokes */
            DrawTextEx(enterTextFont, one, (Vector2){ -lw * 0.5f + (float)pass * size * 0.02f, -whole.y * 0.5f },
                       size, 0.0f, c);
        rlPopMatrix();
    }
}

/* Enter-a-system glow and ghost. The bloom and the ghost feather are
 * evaluated per fragment in float (SDF gaussian / smoothstep) with a
 * 1/255 dither so the 8-bit back buffer does not show banding; nothing
 * is stacked as discrete rectangles. */
static const float ENTER_GLOW_RADIUS = 40.0f;   /* visibly farther than the 25px of ec8160c */
static const float ENTER_GLOW_PEAK   = 0.75f;
static const float ENTER_GHOST_FEATHER_IN  = 12.0f;
static const float ENTER_GHOST_FEATHER_OUT =  8.0f;
static const float ENTER_GHOST_BAKE        =  1.25f;

static Shader enterFalloffSh;
static int enterFoModeLoc = -1;
static int enterFoDestLoc = -1;
static int enterFoHalfLoc = -1;
static int enterFoRadLoc  = -1;
static int enterFoGlowRLoc = -1;
static int enterFoPeakLoc = -1;
static int enterFoColLoc  = -1;
static int enterFoFinLoc  = -1;
static int enterFoFoutLoc = -1;
static bool enterFalloffOk = false;
static bool enterFalloffTried = false;
static Texture2D enterWhiteTex;

static RenderTexture2D enterGhostRT;
static float enterGhostCard, enterGhostRad;
static int enterGhostTexId = -1;
static Color enterGhostBg;

static void EnterFalloff_Unload(void)
{
    if (enterFalloffSh.id) UnloadShader(enterFalloffSh);
    enterFalloffSh = (Shader){ 0 };
    enterFalloffOk = false;
    enterFalloffTried = false;
    if (enterWhiteTex.id) UnloadTexture(enterWhiteTex);
    enterWhiteTex = (Texture2D){ 0 };
}

static void EnterGhost_Unload(void)
{
    if (enterGhostRT.id) UnloadRenderTexture(enterGhostRT);
    enterGhostRT = (RenderTexture2D){ 0 };
    enterGhostTexId = -1;
}

static bool EnterFalloff_Ensure(void)
{
    if (enterFalloffTried) return enterFalloffOk;
    enterFalloffTried = true;
    const char *fs =
        "#version 330\n"
        "in vec2 fragTexCoord;\n"
        "in vec4 fragColor;\n"
        "out vec4 finalColor;\n"
        "uniform sampler2D texture0;\n"
        "uniform int mode;\n"
        "uniform vec2 destSize;\n"
        "uniform vec2 halfExt;\n"
        "uniform float cornerRad;\n"
        "uniform float glowR;\n"
        "uniform float peak;\n"
        "uniform vec4 glowCol;\n"
        "uniform float featherIn;\n"
        "uniform float featherOut;\n"
        "float sdRoundBox(vec2 p, vec2 b, float r) {\n"
        "    vec2 q = abs(p) - (b - vec2(r));\n"
        "    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;\n"
        "}\n"
        "float ign(vec2 p) {\n"
        "    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));\n"
        "}\n"
        "void main() {\n"
        "    vec2 p = (fragTexCoord - 0.5) * destSize;\n"
        "    float r = cornerRad;\n"
        "    float hm = min(halfExt.x, halfExt.y);\n"
        "    if (r > hm) r = hm;\n"
        "    if (r < 0.5) r = 0.5;\n"
        "    float d = sdRoundBox(p, halfExt, r);\n"
        "    if (mode == 0) {\n"
        "        float sigma = glowR / 2.2;\n"
        "        float aEdge = exp(-(glowR / sigma) * (glowR / sigma));\n"
        "        float a = 0.0;\n"
        "        if (d <= 0.0) a = peak;\n"
        "        else if (d < glowR) {\n"
        "            float fall = exp(-(d / sigma) * (d / sigma));\n"
        "            a = peak * (fall - aEdge) / (1.0 - aEdge);\n"
        "        }\n"
        "        a *= fragColor.a;\n"
        "        a = clamp(a + (ign(gl_FragCoord.xy) - 0.5) / 255.0, 0.0, 1.0);\n"
        "        finalColor = vec4(glowCol.rgb, a);\n"
        "    } else {\n"
        "        vec4 tex = texture(texture0, fragTexCoord) * fragColor;\n"
        "        float span = featherIn + featherOut;\n"
        "        if (span < 0.5) span = 0.5;\n"
        "        float t = (featherOut - d) / span;\n"
        "        t = clamp(t, 0.0, 1.0);\n"
        "        t = t * t * (3.0 - 2.0 * t);\n"
        "        t = clamp(t + (ign(gl_FragCoord.xy) - 0.5) / 255.0, 0.0, 1.0);\n"
        "        finalColor = tex * t;\n"
        "    }\n"
        "}\n";
    enterFalloffSh = LoadShaderFromMemory(NULL, fs);
    enterFalloffOk = (enterFalloffSh.id > 0);
    if (enterFalloffOk) {
        enterFoModeLoc  = GetShaderLocation(enterFalloffSh, "mode");
        enterFoDestLoc  = GetShaderLocation(enterFalloffSh, "destSize");
        enterFoHalfLoc  = GetShaderLocation(enterFalloffSh, "halfExt");
        enterFoRadLoc   = GetShaderLocation(enterFalloffSh, "cornerRad");
        enterFoGlowRLoc = GetShaderLocation(enterFalloffSh, "glowR");
        enterFoPeakLoc  = GetShaderLocation(enterFalloffSh, "peak");
        enterFoColLoc   = GetShaderLocation(enterFalloffSh, "glowCol");
        enterFoFinLoc   = GetShaderLocation(enterFalloffSh, "featherIn");
        enterFoFoutLoc  = GetShaderLocation(enterFalloffSh, "featherOut");
    }
    if (!enterWhiteTex.id) {
        Image img = GenImageColor(1, 1, WHITE);
        enterWhiteTex = LoadTextureFromImage(img);
        UnloadImage(img);
    }
    return enterFalloffOk && enterWhiteTex.id != 0;
}

static void DrawSystemTileBody(const PlatformEntry *p, Rectangle dst, float r)
{
    Color bg = (p && p->texture.id != 0) ? p->bg : GetColor(0x3A3A3AFF);
    DrawRectangleRounded(dst, MENU_CARD_ROUNDNESS, 16, bg);
    if (p && p->texture.id == 0 && slotFont.texture.id != 0 && p->name) {
        float fs = dst.width * 0.16f;
        Vector2 m = MeasureTextEx(slotFont, p->name, fs, 1.0f);
        if (m.x > dst.width * 0.9f) {
            fs *= dst.width * 0.9f / m.x;
            m = MeasureTextEx(slotFont, p->name, fs, 1.0f);
        }
        DrawTextEx(slotFont, p->name,
                   (Vector2){ dst.x + (dst.width - m.x) * 0.5f,
                              dst.y + (dst.height - m.y) * 0.5f },
                   fs, 1.0f, LIGHTGRAY);
    }
    if (p && p->texture.id != 0)
        DrawSystemCardArt(p, dst, r, WHITE);
}

static bool EnterGhost_Ensure(const PlatformEntry *p, float card, float rad)
{
    Color bg = (p && p->texture.id != 0) ? p->bg : GetColor(0x3A3A3AFF);
    int texId = (p && p->texture.id) ? p->texture.id : 0;
    float pad = ENTER_GHOST_FEATHER_OUT + 2.0f;
    float rec = card * ENTER_GHOST_BAKE;
    float recRad = rad * ENTER_GHOST_BAKE;
    int size = (int)ceilf(rec + 2.0f * pad);
    Rectangle dst;
    if (size < 2) size = 2;
    if (enterGhostRT.id && fabsf(enterGhostCard - card) < 0.01f
        && fabsf(enterGhostRad - rad) < 0.01f
        && enterGhostTexId == texId
        && enterGhostBg.r == bg.r && enterGhostBg.g == bg.g && enterGhostBg.b == bg.b)
        return true;

    EnterGhost_Unload();
    enterGhostRT = LoadRenderTexture(size, size);
    if (!enterGhostRT.id) return false;
    SetTextureFilter(enterGhostRT.texture, TEXTURE_FILTER_BILINEAR);
    dst = (Rectangle){ ((float)size - rec) * 0.5f, ((float)size - rec) * 0.5f, rec, rec };
    BeginTextureMode(enterGhostRT);
    ClearBackground((Color){ 0, 0, 0, 0 });
    DrawSystemTileBody(p, dst, recRad);
    EndTextureMode();
    enterGhostCard = card;
    enterGhostRad = rad;
    enterGhostTexId = texId;
    enterGhostBg = bg;
    return true;
}

static void DrawEnterGlow(Rectangle tile, float rad, Color col, float alpha)
{
    float pad, dw, dh, glowR, peak;
    int mode = 0;
    float dest[2], half[2], gcol[4];
    if (alpha <= 0.0f) return;
    if (!EnterFalloff_Ensure()) return;
    pad = ENTER_GLOW_RADIUS + 2.0f;
    dw = tile.width + 2.0f * pad;
    dh = tile.height + 2.0f * pad;
    dest[0] = dw; dest[1] = dh;
    half[0] = tile.width * 0.5f; half[1] = tile.height * 0.5f;
    gcol[0] = (float)col.r / 255.0f;
    gcol[1] = (float)col.g / 255.0f;
    gcol[2] = (float)col.b / 255.0f;
    gcol[3] = 1.0f;
    BeginShaderMode(enterFalloffSh);
    SetShaderValue(enterFalloffSh, enterFoModeLoc, &mode, SHADER_UNIFORM_INT);
    SetShaderValue(enterFalloffSh, enterFoDestLoc, dest, SHADER_UNIFORM_VEC2);
    SetShaderValue(enterFalloffSh, enterFoHalfLoc, half, SHADER_UNIFORM_VEC2);
    SetShaderValue(enterFalloffSh, enterFoRadLoc, &rad, SHADER_UNIFORM_FLOAT);
    glowR = ENTER_GLOW_RADIUS;
    peak = ENTER_GLOW_PEAK;
    SetShaderValue(enterFalloffSh, enterFoGlowRLoc, &glowR, SHADER_UNIFORM_FLOAT);
    SetShaderValue(enterFalloffSh, enterFoPeakLoc, &peak, SHADER_UNIFORM_FLOAT);
    SetShaderValue(enterFalloffSh, enterFoColLoc, gcol, SHADER_UNIFORM_VEC4);
    DrawTexturePro(enterWhiteTex,
                   (Rectangle){ 0, 0, 1, 1 },
                   (Rectangle){ tile.x - pad, tile.y - pad, dw, dh },
                   (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, alpha));
    EndShaderMode();
}

static void DrawEnterGhost(const PlatformEntry *p, Rectangle tile, float rad,
                           float k, float alpha)
{
    float s, dw, dh, cx, cy, fin, fout, crad;
    int mode = 1;
    float dest[2], half[2];
    if (alpha <= 0.0f) return;
    if (!EnterGhost_Ensure(p, tile.width, rad)) return;
    if (!EnterFalloff_Ensure()) {
        /* Shader unavailable: blit the hard-edged bake rather than skip the ghost. */
        s = k / ENTER_GHOST_BAKE;
        dw = (float)enterGhostRT.texture.width * s;
        dh = (float)enterGhostRT.texture.height * s;
        cx = tile.x + tile.width * 0.5f;
        cy = tile.y + tile.height * 0.5f;
        DrawRT(enterGhostRT.texture,
               (Rectangle){ cx - dw * 0.5f, cy - dh * 0.5f, dw, dh },
               Fade(WHITE, alpha));
        return;
    }
    s = k / ENTER_GHOST_BAKE;
    dw = (float)enterGhostRT.texture.width * s;
    dh = (float)enterGhostRT.texture.height * s;
    cx = tile.x + tile.width * 0.5f;
    cy = tile.y + tile.height * 0.5f;
    dest[0] = dw; dest[1] = dh;
    half[0] = tile.width * k * 0.5f;
    half[1] = tile.height * k * 0.5f;
    crad = rad * k;
    fin = ENTER_GHOST_FEATHER_IN * s;
    fout = ENTER_GHOST_FEATHER_OUT * s;
    BeginShaderMode(enterFalloffSh);
    SetShaderValue(enterFalloffSh, enterFoModeLoc, &mode, SHADER_UNIFORM_INT);
    SetShaderValue(enterFalloffSh, enterFoDestLoc, dest, SHADER_UNIFORM_VEC2);
    SetShaderValue(enterFalloffSh, enterFoHalfLoc, half, SHADER_UNIFORM_VEC2);
    SetShaderValue(enterFalloffSh, enterFoRadLoc, &crad, SHADER_UNIFORM_FLOAT);
    SetShaderValue(enterFalloffSh, enterFoFinLoc, &fin, SHADER_UNIFORM_FLOAT);
    SetShaderValue(enterFalloffSh, enterFoFoutLoc, &fout, SHADER_UNIFORM_FLOAT);
    DrawRT(enterGhostRT.texture,
           (Rectangle){ cx - dw * 0.5f, cy - dh * 0.5f, dw, dh },
           Fade(WHITE, alpha));
    EndShaderMode();
}

/* Pressing A on a system tile (enteranim.h): the tile's art lifts off as a fading ghost while a
 * (17,17,17) layer rises over the menu; the layer holds with the white logos (Nintendo wordmark
 * top-left, the system name bottom-right, flipping in); then the system's own screen crossfades in. */
static void DrawEnterTransition(void) {
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    float cover = EnterAnim_Cover(enterT), cross = EnterAnim_Cross(enterT);
    Color layer = { ENTER_COVER_R, ENTER_COVER_G, ENTER_COVER_B, 255 };
    if (cover < 1.0f) {
        DrawSystemMenu(0.0f);
        float r = 0.0f;
        Rectangle tile = SystemTileRect(currentSystem, &r);
        const PlatformEntry *p = ActiveSystem()->platform;
        float gp = EnterAnim_GhostProgress(enterT);
        float ga = EnterAnim_GhostAlpha(enterT), k = 1.0f + 0.25f * gp;
        if (ga > 0.0f) {
            Color bg = p->texture.id != 0 ? p->bg : GetColor(0x3A3A3AFF);
            /* Soft colour bloom around the still tile, then a fading 1.0-1.25x
             * copy of the art; both use a smooth SDF falloff, no hard edges. */
            DrawEnterGlow(tile, r, bg, ga);
            DrawSystemTileBody(p, tile, r);
            DrawEnterGhost(p, tile, r, k, ga);
        }
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(layer, cover));
    } else {
        ClearBackground(BLACK);
        DrawSystemArt(0.0f);                                   /* the destination, as it always is */
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(layer, 1.0f - cross));
    }
    float la = EnterAnim_LogoAlpha(enterT);
    if (la > 0.0f) {   /* positions and sizes as in the reference, relative to the screen */
        float lw = sw * 0.120f;
        DrawEnterLogoGlyph(sw * 0.0229f + lw * 0.5f, sh * 0.0495f + lw * 0.25f * 0.5f, lw, 0.0f, la);   /* never rotates */
        DrawEnterPortsText(sw * 0.967f, sh * 0.920f, sh * 0.072f, enterT, la);
    }
}

/* After the fade + hold, slide the art away to reveal the game grid. */
static void UpdateSplash(float dt) {
    if (currentState != SPLASH) return;

    CoverLoader_Poll();
    bool loaded = CoverLoader_VisibleReady();

    float step = dt > 0.1f ? 0.1f : dt;   /* a hitch must not skip the sequence */
    const char *fixed = getenv("NSO_ENTER_STEP");   /* debug: fixed step in seconds per frame (frame capture) */
    if (fixed && atof(fixed) > 0.0) step = (float)atof(fixed);
    /* Hold the gray logo layer (the loading screen) until visible covers are
     * ready; do not sit on the full-screen system art waiting for artboxes. */
    {
        float crossAt = EnterAnim_TimeOfFrame(176.0f);
        if (!loaded && enterT < crossAt && enterT + step >= crossAt)
            step = crossAt - enterT;
        if (!loaded && enterT >= crossAt - 0.0001f && enterT < EnterAnim_Total())
            return;
    }
    if (enterT < EnterAnim_Total()) {   /* transition still running */
        enterT += step;
        if (enterT >= EnterAnim_Total() && enterJinglePending) {   /* destination at 100%, no overlay */
            enterJinglePending = false;
            int jingle = SystemSelectJingle(ActiveSystem()->platform);
            if (jingle >= 0 && Sfx_Has((SfxId)jingle)) { Sfx_Play((SfxId)jingle); splashJingle = jingle; }
            /* systems/<id>/assets/<id>_open.ogg when the system ships one (SNES); else its declared sound (NES) */
            if (!Sfx_PlayOpen(ActiveSystem()->platform->id) && ActiveSystem()->platform->openSoundPath) { Sfx_Play((SfxId)SFX_NES); }
        }
        return;
    }
    splashTimer += dt;
    if (EnterAnim_SlideReady(loaded, splashTimer, splashJingle >= 0,
                             splashJingle >= 0 && Sfx_Playing((SfxId)splashJingle))) {
        trans.sliding = true;
        trans.direction = -1;
        trans.offset = 0.0f;
    }
}

/* Selected cover at scale, as DrawSlotImages places it. */
static Rectangle SelectedCardRect(float scale) {
    GridLayout g = GetGridLayout();
    if (g.rowCount < 1 || GameIdx < 0 || GameIdx >= ActiveGameCount()) return (Rectangle){ 0 };
    Rectangle item = g.items[GameIdx];
    Texture2D tex = (GameIdx < MAX_GAMES) ? gameBoxarts[GameIdx] : (Texture2D){ 0 };
    float x, y, w, h;
    CoverDestInSlot(item, tex, scale, viewportY, &x, &y, &w, &h);
    ClampTileToContent(&x, &y, w, h, g.originX, g.contentW, g.screenH, MOSAIC_CURSOR_PAD);
    return (Rectangle){ x, y, w, h };
}

static void DrawMosaicSlots(Color background, Font font) {
    ClearBackground(background);

    int count = ActiveGameCount();
    if (count > 0) {
        GridLayout drawGrid = GetGridLayout();
        Texture2D boxarts[MAX_GAMES];

        for (int i = 0; i < count; i++) {
            boxarts[i] = gameBoxarts[i];
        }
        if (hideFlipPhase == HIDEFLIP_CLOSE) {
            float u = HideAnim_CloseEase(hideFlipT);
            int n = hideCloseN < count ? hideCloseN : count;
            for (int i = 0; i < n; i++) {
                Rectangle r = {
                    HideAnim_Lerp(hideFrom[i].x, hideTo[i].x, u),
                    HideAnim_Lerp(hideFrom[i].y, hideTo[i].y, u),
                    HideAnim_Lerp(hideFrom[i].width, hideTo[i].width, u),
                    HideAnim_Lerp(hideFrom[i].height, hideTo[i].height, u)
                };
                drawGrid.items[i] = r;
                drawGrid.slots[i] = r;
            }
        }

        DrawSlotImages(&drawGrid, boxarts, count);
    } else if (ActiveGameTotal() > 0) {   /* a filter is on and nothing is visible */
        const char *msg = T(showHidden[currentSystem] ? S_NO_HIDDEN
                            : favOn[currentSystem] ? S_NO_FAVORITES : S_NO_PLAYABLE);
        float x0 = SidebarRailWidth(), w = (float)GetScreenWidth() - x0, size = (float)font.baseSize * 1.2f;
        float tw = fminf(MeasureTextEx(font, msg, size, 1.0f).x, w * 0.8f);
        DrawFitText(font, msg, (Vector2){ x0 + (w - tw) * 0.5f, (float)GetScreenHeight() * 0.5f }, size, w * 0.8f,
                    Theme_Text());
    }
}

/* Snapshot the current (still-old) grid and hold a blur of it until the
 * rebuilt list's visible covers are ready. A second toggle keeps this frame
 * rather than recapturing a half-built list. */
static void MosaicBlur_HoldBegin(void)
{
    int sw, sh;
    if (mosaicBlurHeld && mosaicRT.id) return;
    sw = GetScreenWidth();
    sh = GetScreenHeight();
    if (sw < 1 || sh < 1) { mosaicBlurHeld = true; return; }
    EnsureBlurResources(sw, sh);
    if (mosaicRT.id) {
        BeginTextureMode(mosaicRT);
        /* Same grey as the mosaic (Mosaicbg in main). Font is only used when
         * a filter has emptied the grid; the pre-toggle list usually has tiles. */
        DrawMosaicSlots(Theme_Background(GetColor(0x303030FF)), slotFont);
        EndTextureMode();
    }
    mosaicBlurHeld = true;
}

static void DrawMosaic(Color background, Font font) {
    Color SystemBG = Theme_Sidebar(GetColor(0xEE0010FF));
    background = Theme_Background(background);

    Live_ConfirmStep();
    float overlayT = fmaxf(fmaxf(detailsT, statusT), liveConfirmT);
    if (SidebarWantsBlur() || overlayT > 0.0f || mosaicBlurHeld) {
        int sw = GetScreenWidth();
        int sh = GetScreenHeight();
        EnsureBlurResources(sw, sh);

        if (mosaicRT.id) {
            if (!mosaicBlurHeld) {
                BeginTextureMode(mosaicRT);
                DrawMosaicSlots(background, font);
                EndTextureMode();
            }
            /* Side menu (every item): twice the blur radius, same passes and taps.
             * Details / status keep the standard blur. A hide/filter re-list
             * keeps that same heavy blur on the frozen pre-toggle snapshot. */
            DrawBlurredMosaicBackdrop(background, (SidebarWantsBlur() || mosaicBlurHeld) ? 2.0f : 1.0f);
            /* Details: the sharp grid dissolves into the blur in step with the card. */
            if (!SidebarWantsBlur() && !mosaicBlurHeld && overlayT < 1.0f)
                DrawRT(mosaicRT.texture, (Rectangle){ 0, 0, (float)sw, (float)sh },
                       Fade(WHITE, 1.0f - overlayT));
        } else {
            DrawMosaicSlots(background, font);
        }
        DrawSidebar(SystemBG, font);
    } else {
        DrawMosaicSlots(background, font);
        DrawSidebar(SystemBG, font);
    }

    SortPanel_Draw(font);

    if (liveConfirmT > 0.0f) {
        /* Close-the-running-game question: over the blur, with its own A / B hint. */
        Live_ConfirmDraw(font);
        DrawInfoBarEx(font, T(S_SIDEBAR_INFO), liveConfirmT, (1.0f - liveConfirmT) * INFO_BAR_SLIDE_PX);
        return;
    }
    /* Above blur / panel so accept/back help stays readable.
     * While the status card is up, Status_Draw draws the bars after its dim. */
    if (statusT <= 0.0f) InfoBar_Draw(font);
}

static void SlideEffect(Color mosaicBg, Font font)
{
    if (trans.direction > 0) {
        /* Leaving: a (17,17,17) layer fades over the games grid (faster than
         * the enter dim), holds fully opaque until every main-menu system card
         * is loaded, then fades out over ENTER_FADE_SEC along the same curve. */
        float step = GetFrameTime() > 0.1f ? 0.1f : GetFrameTime();
        const char *fixed = getenv("NSO_ENTER_STEP");   /* debug: fixed step per frame (frame capture) */
        if (fixed && atof(fixed) > 0.0) step = (float)atof(fixed);
        Color layer = { ENTER_COVER_R, ENTER_COVER_G, ENTER_COVER_B, 255 };
        float cover;
        trans.leaveT += step;
        if (trans.leaveFadeInT < 0.0f) {
            float u = trans.leaveT / LEAVE_FADE_OUT_SEC;
            if (u < 1.0f) {
                if (u < 0.0f) u = 0.0f;
                /* Same dim curve as the original exit, compressed into the shorter fade-out. */
                cover = EnterAnim_ExitCover(u * ENTER_FADE_SEC);
            } else {
                cover = 1.0f;
                if (!trans.leaveSwitched) {
                    trans.leaveSwitched = true;
                    currentState = SYSTEMS;
                    menuBarFocus = -1;
                    powerDialogOpen = false;
                    if (ctlOpen) Ctl_Close();
                    if (dlOpen) Downloads_Close();
                    if (albumOpen) Album_Close();
                    sidebar.expandPending = false;
                    sidebar.open = false;
                    sidebar.closing = false;
                    sbWidthPhase = SB_WIDTH_IDLE;
                    sidebar.width = 0.0f;
                    sidebar.targetWidth = 0.0f;
                    mosaicIntroPhase = MOSAIC_INTRO_NONE;
                    mosaicExitPhase = MOSAIC_EXIT_NONE;
                    InfoBar_Reset();
                    UnloadAllBoxarts();
                } else {
                    /* One full-black frame first, then load so a hitch stays hidden. */
                    MenuArts_Reload();
                    if (MenuArts_Ready()) trans.leaveFadeInT = 0.0f;
                }
            }
        }
        if (trans.leaveFadeInT >= 0.0f) {
            cover = EnterAnim_ExitCover(ENTER_FADE_SEC + trans.leaveFadeInT);
            trans.leaveFadeInT += step;
        }
        if (trans.leaveSwitched && MenuArts_Ready()) DrawSystemMenu(0.0f);
        else if (!trans.leaveSwitched) DrawMosaic(mosaicBg, font);
        else ClearBackground(layer);
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Fade(layer, cover));
        if (trans.leaveFadeInT >= ENTER_FADE_SEC) {
            trans.sliding = false;
            trans.offset = 0.0f;
        }
        return;
    }

    /* Mosaic underneath: entering slides the splash art away. */
    DrawMosaic(mosaicBg, font);
    DrawSystemArt(trans.offset);

    trans.offset += SLIDE_SPEED * (float)trans.direction;

    if (trans.offset <= -(float)GetScreenWidth()) {
        trans.offset = -(float)GetScreenWidth();
        trans.sliding = false;
        currentState = MOSAIC;
        BeginMosaicEnterIntro();
    }
}

/* Start the leave fade-through only (after info out + shrink). */
static void BeginLeaveMosaicSlide(void) {
    sidebar.expandPending = false;
    sidebar.open = false;
    sidebar.closing = false;
    sbWidthPhase = SB_WIDTH_IDLE;
    sbWidthRest = 0.0f;
    sidebar.targetWidth = 0.0f;
    mosaicIntroPhase = MOSAIC_INTRO_NONE;
    mosaicExitPhase = MOSAIC_EXIT_NONE;

    for (int i = 0; i < MAX_GAMES; i++) {
        animScales[i] = 1.0f;
    }

    trans.sliding = true;
    trans.direction = 1;
    trans.offset = -(float)GetScreenWidth();
    trans.leaveT = 0.0f;
    trans.leaveSwitched = false;
    trans.leaveFadeInT = -1.0f;
}

/* Reverse of enter post-slide: info fade out → shrink → slide (no delay). */
static void RequestLeaveMosaic(void) {
    HideFlip_Finish();
    if (trans.sliding || mosaicExitPhase != MOSAIC_EXIT_NONE) {
        return;
    }
    if (sidebar.open || sidebar.expandPending || sidebar.closing
        || sbWidthPhase != SB_WIDTH_IDLE) {
        return;
    }

    if (!Theme_Play(THEME_BACK)) { /* default: leaving the grid is silent */ }
    mosaicIntroPhase = MOSAIC_INTRO_NONE;
    mosaicExitPhase = MOSAIC_EXIT_INFO;
    InfoBar_Request(INFO_BAR_NONE);
}

#endif
