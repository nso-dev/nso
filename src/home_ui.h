/* home_ui.h - The Home button: back to the main menu from a game or overlay, the grid return state
 * and the cross-fade. Part of main.c's single translation unit: main.c includes it at this point of
 * the file, after everything it uses. */
#ifndef NSO_HOME_UI_H
#define NSO_HOME_UI_H

static bool Home_InGame(void)
{
    if (live.parked) return false;
    if (currentState == EMBED && Embed_IsActive() && !Embed_IsParked()) return true;
    return Live_Busy();
}

static bool Home_KeyPressed(void)
{
    /* KEY_END is the pause/End menu only (pre-0f2efa5). Never treat it as Home,
     * even if this frame also reports KEY_HOME or a leftover USR2. */
    if (IsKeyPressed(KEY_END)) {
#ifndef _WIN32
        externalHomeSignal = 0;
#endif
        return false;
    }
#ifndef _WIN32
    if (externalMenuSignal)
        return false;
    if (externalHomeSignal) {
        externalHomeSignal = 0;
        return true;
    }
#endif
    return IsKeyPressed(KEY_HOME);
}

/* Top-level system select (NSO's main menu), not a system's game grid. */
static bool Home_AtMainMenu(void)
{
    if (currentState != SYSTEMS) return false;
    if (Home_InGame() || GameExitActive() || GameEnterActive() || isLaunching) return false;
    if (screenSliding || homeResumePending) return false;
    return true;
}

static void Home_DismissOverlays(void)
{
    if (liveConfirm) {
        liveConfirm = 0;
        liveConfirmT = 0.0f;
    }
    if (gridLifted) {
        if (gridLiftMoved && gridLiftFrom >= 0 && gridLiftFrom < ActiveGameCount())
            Grid_MoveLifted(gridLiftFrom);
        gridLifted = false;
        gridLiftMoved = false;
    }
    if (padOpen) PadUi_Close();
    if (GameSel_Busy()) GameSel_Cancel();
    gsOpen = false;
    if (scrapeBusy) ScrapeMenu_Cancel();
    if (detailsOpen) Details_Close();
    HideFlip_Finish();
    if (statusOpen) Status_Close();
    if (SortPanel_Active()) SortPanel_Close();
    sidebarExpandPending = false;
    sidebarClosing = false;
    sidebarOpen = false;
    sidebarPanelFocus = false;
    sbWidthPhase = SB_WIDTH_IDLE;
    {
        float rail = SidebarRailWidth();
        sidebarWidth = rail;
        targetSidebarWidth = rail;
    }
    mosaicExitPhase = MOSAIC_EXIT_NONE;
    powerDialogOpen = false;
    if (ctlOpen) Ctl_Close();
    if (updOpen) Upd_Close();
    if (currentState == MOSAIC) InfoBar_Request(INFO_BAR_MOSAIC);
}

static void Home_RememberGrid(void)
{
    if (currentState == MOSAIC || currentState == LAUNCHING || currentState == EMBED || Home_InGame()) {
        homeRetSys = currentSystem;
        homeRetGame = (Home_InGame() && launchingGameIdx >= 0) ? launchingGameIdx : GameIdx;
        homeRetViewY = viewportY;
    }
}

static void Home_SaveReturn(void)
{
    if (homeReturn != HOME_RET_NONE) return;
    Home_RememberGrid();
    if (Home_InGame()) {
        homeReturn = HOME_RET_GAME;
        return;
    }
    if (currentState == SYSTEMS) { homeReturn = HOME_RET_SYSTEMS; return; }
    if (detailsOpen) { homeReturn = HOME_RET_DETAILS; return; }
    if (statusOpen) { homeReturn = HOME_RET_STATUS; return; }
    if (SortPanel_Active()) { homeReturn = HOME_RET_SORT; return; }
    if (gridLifted) { homeReturn = HOME_RET_LIFT; return; }
    if (sidebarOpen || sidebarExpandPending || sidebarClosing || sidebarPanelFocus
        || padOpen || gsOpen || GameSel_Busy() || scrapeBusy) {
        homeReturn = HOME_RET_SIDEBAR;
        homeRetSidebarItem = sidebarItem;
        homeRetSetRow = sidebarSetRow;
        homeRetPanelFocus = sidebarPanelFocus;
        homeRetPad = padOpen;
        homeRetGameSel = gsOpen || GameSel_Busy();
        return;
    }
    if (currentState == MOSAIC)
        homeReturn = HOME_RET_MOSAIC;
}

static void Home_PrepareGrid(int sys, int game, float viewY)
{
    if (sys >= 0 && sys < SYSTEM_COUNT) currentSystem = sys;
    System_Prepare(currentSystem);
    Hide_Resync(false);
    int n = ActiveGameCount();
    GameIdx = (game >= 0 && game < n) ? game : 0;
    launchingGameIdx = GameIdx;
    GridLayout g = GetGridLayout();
    viewportY = GridClampViewportY(&g, viewY, n);
    targetViewportY = viewportY;
    viewportSlideFromY = viewportY;
    viewportSlideT = 1.0f;
}

static void Home_UnloadGfx(void)
{
    if (homeUnderlay.id) { UnloadTexture(homeUnderlay); homeUnderlay = (Texture2D){ 0 }; }
    if (homeMenuRt.id) { UnloadRenderTexture(homeMenuRt); homeMenuRt = (RenderTexture2D){ 0 }; }
}

static void Home_CaptureUnderlay(void)
{
    Image img = { 0 };
#ifndef _WIN32
    unsigned long child = 0;
    if (Home_InGame()) {
        if (live.window) child = live.window;
        else if (Embed_IsExternal()) child = Embed_ExternalWindow();
    }
    if (child) {
        Display *dpy = XOpenDisplay(NULL);
        void *hostHandle = GetWindowHandle();
        Window host = hostHandle ? *(Window *)hostHandle : None;
        if (dpy && host != None) {
            XWindowAttributes ha;
            Window root = DefaultRootWindow(dpy), unused;
            int rx = 0, ry = 0;
            XErrorHandler prev = XSetErrorHandler(Embed_XErrorTrap);
            embedXErrorCode = 0;
            if (XGetWindowAttributes(dpy, host, &ha)
                && ha.width > 0 && ha.height > 0
                && XTranslateCoordinates(dpy, host, root, 0, 0, &rx, &ry, &unused)) {
                XImage *shot = XGetImage(dpy, root, rx, ry, (unsigned)ha.width, (unsigned)ha.height,
                                         AllPlanes, ZPixmap);
                XSync(dpy, False);
                if (shot && embedXErrorCode == 0) {
                    img = GenImageColor(ha.width, ha.height, BLACK);
                    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                    if (img.data) {
                        unsigned char *px = (unsigned char *)img.data;
                        for (int y = 0; y < ha.height; y++) {
                            for (int x = 0; x < ha.width; x++) {
                                unsigned long p = XGetPixel(shot, x, y);
                                size_t i = ((size_t)y * (size_t)ha.width + (size_t)x) * 4;
                                px[i + 0] = Embed_XChannel(p, shot->red_mask);
                                px[i + 1] = Embed_XChannel(p, shot->green_mask);
                                px[i + 2] = Embed_XChannel(p, shot->blue_mask);
                                px[i + 3] = 255;
                            }
                        }
                    }
                    XDestroyImage(shot);
                } else if (shot) {
                    XDestroyImage(shot);
                }
            }
            XSetErrorHandler(prev);
            XCloseDisplay(dpy);
        }
    }
#endif
    if (!img.data) img = LoadImageFromScreen();
    Home_UnloadGfx();
    if (img.data) {
        homeUnderlay = LoadTextureFromImage(img);
        if (homeUnderlay.id)
            SetTextureFilter(homeUnderlay, TEXTURE_FILTER_BILINEAR);
        UnloadImage(img);
    }
}

static void Home_EnsureMenuRt(void)
{
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    /* twice the screen (supersampled: MSAA does not reach a texture), or the screen size when that fails */
    if (homeMenuRt.id && !(homeMenuRt.texture.width == sw * 2 && homeMenuRt.texture.height == sh * 2) &&
        !(homeMenuRt.texture.width == sw && homeMenuRt.texture.height == sh)) {
        UnloadRenderTexture(homeMenuRt);
        homeMenuRt = (RenderTexture2D){ 0 };
    }
    if (!homeMenuRt.id) homeMenuRt = LoadRenderTexture(sw * 2, sh * 2);
    if (!homeMenuRt.id) homeMenuRt = LoadRenderTexture(sw, sh);
    if (homeMenuRt.id) SetTextureFilter(homeMenuRt.texture, TEXTURE_FILTER_BILINEAR);
}

static void Home_DrawXFade(float menuAlpha)
{
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    if (homeUnderlay.id) {
        DrawTexturePro(homeUnderlay,
                       (Rectangle){ 0, 0, (float)homeUnderlay.width, (float)homeUnderlay.height },
                       (Rectangle){ 0, 0, (float)sw, (float)sh },
                       (Vector2){ 0, 0 }, 0.0f, WHITE);
    } else {
        ClearBackground(MENU_BG);
    }
    if (menuAlpha <= 0.0f) return;
    Home_EnsureMenuRt();
    if (!homeMenuRt.id) {
        DrawSystemMenu(0.0f);
        return;
    }
    BeginTextureMode(homeMenuRt);
    rlPushMatrix();
    rlScalef((float)homeMenuRt.texture.width / (float)sw, (float)homeMenuRt.texture.height / (float)sh, 1.0f);
    uiInRt = true;
    DrawSystemMenu(0.0f);
    uiInRt = false;
    rlPopMatrix();
    EndTextureMode();
    DrawTexturePro(homeMenuRt.texture,
                   (Rectangle){ 0, 0, (float)homeMenuRt.texture.width, -(float)homeMenuRt.texture.height },
                   (Rectangle){ 0, 0, (float)sw, (float)sh },
                   (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, menuAlpha));
}

static bool Home_XFadeActive(void) { return homeXFade != HOME_XFADE_NONE; }

static float Home_MenuAlpha(void)
{
    if (homeXFade == HOME_XFADE_IN) return homeXFadeT;
    if (homeXFade == HOME_XFADE_OUT) return 1.0f - homeXFadeT;
    return 1.0f;
}

static void Home_ParkAfterFrame(void)
{
    if (!homeUnmapAfterFrame) return;
    homeUnmapAfterFrame = false;
#ifndef _WIN32
    /* SIGUSR2 tells the launcher to stop the game only. SIGUSR1 is the
     * End key: pause and signal NSO to open the End menu. */
    if (live.external && NsoProcOk(live.pid)) kill(live.pid, SIGUSR2);
#endif
    if (live.window) Embed_UnmapWindow(live.window);
    if (Embed_IsExternal()) Embed_ExternalSetChildVisible(false);
    if (liveParking) Live_FinishPark();
}

static void Home_GoToMainMenu(void)
{
    Home_SaveReturn();
    if (currentState == SYSTEMS && !Home_InGame() && !Home_XFadeActive())
        return;
    Home_DismissOverlays();
    /* Snapshot the current screen (the live game, or mosaic/manage/End)
     * before anything is unmapped or redrawn. */
    Home_CaptureUnderlay();
    /* System tiles need their art; the games-grid covers do not — they are
     * loaded again when a system is entered (StartEnterMosaic). */
    MenuArts_Reload();
    if (frontendArtsParked) {
        frontendArtsParked = false;
        frontendKeepCover = -1;
    }
    CoverLoader_Stop();
    UnloadAllBoxarts();
    mosaicRevealWait = false;
    MosaicBlur_HoldEnd();
    if (Home_InGame()) {
        Live_BeginPark();
        homeUnmapAfterFrame = true; /* unmap only after the snapshot is on screen */
    }
    currentState = SYSTEMS;
    menuBarFocus = -1;
    powerDialogOpen = false;
    if (ctlOpen) Ctl_Close();
    if (updOpen) Upd_Close();
    introOpacity = 0.0f;
    introFrames = INTRO_FRAMES;
    mosaicIntroPhase = MOSAIC_INTRO_NONE;
    mosaicExitPhase = MOSAIC_EXIT_NONE;
    homeXFade = HOME_XFADE_IN;
    homeXFadeT = 0.0f;
}

static void Home_ApplyReturn(void)
{
    HomeReturn dest = homeReturn;
    homeReturn = HOME_RET_NONE;
    switch (dest) {
    case HOME_RET_SYSTEMS:
        break;
    case HOME_RET_MOSAIC:
    case HOME_RET_DETAILS:
    case HOME_RET_STATUS:
    case HOME_RET_SORT:
    case HOME_RET_LIFT:
    case HOME_RET_SIDEBAR:
        Home_PrepareGrid(homeRetSys, homeRetGame, homeRetViewY);
        if (frontendArtsParked) FrontendArts_Reload();
        MenuArts_Unload();
        mosaicIntroPhase = MOSAIC_INTRO_NONE;
        mosaicRevealWait = false;
        MosaicBlur_HoldEnd();
        currentState = MOSAIC;
        if (dest != HOME_RET_MOSAIC) homeReturn = dest;
        break;
    case HOME_RET_GAME:
        if (!live.parked) break;
        Home_PrepareGrid(live.sys, live.game, homeRetViewY);
        /* Resume behind the still-visible snapshot; no enter veil. */
        Live_Resume();
        homeResumeAfterFrame = true;
        break;
    default:
        break;
    }
}

static void Home_XFadeBeginOut(void)
{
    homeXFade = HOME_XFADE_OUT;
    homeXFadeT = 0.0f;
}

static void Home_XFadeStep(float dt)
{
    if (homeXFade == HOME_XFADE_IN) {
        homeXFadeT += dt / HOME_XFADE_SEC;
        if (homeXFadeT >= 1.0f) {
            homeXFadeT = 1.0f;
            homeXFade = HOME_XFADE_NONE;
            /* Keep the underlay: a later Home fades back to it. */
            if (homeMenuRt.id) {
                UnloadRenderTexture(homeMenuRt);
                homeMenuRt = (RenderTexture2D){ 0 };
            }
        }
    } else if (homeXFade == HOME_XFADE_OUT) {
        homeXFadeT += dt / HOME_XFADE_SEC;
        if (homeXFadeT >= 1.0f) {
            homeXFadeT = 1.0f;
            homeXFade = HOME_XFADE_NONE;
            /* Apply after this frame's snapshot has been swapped, so the
             * grid or the enter veil cannot flash over it. */
            homeApplyAfterFrame = true;
        }
    }
}

static void Home_ApplyDeferredOverlay(void)
{
    HomeReturn dest = homeReturn;
    if (dest != HOME_RET_DETAILS && dest != HOME_RET_STATUS && dest != HOME_RET_SORT
        && dest != HOME_RET_LIFT && dest != HOME_RET_SIDEBAR) return;
    if (currentState != MOSAIC || screenSliding || mosaicRevealWait) return;
    if (mosaicIntroPhase != MOSAIC_INTRO_NONE) return;
    if (Home_XFadeActive()) return;
    homeReturn = HOME_RET_NONE;
    switch (dest) {
    case HOME_RET_DETAILS: Details_Open(); break;
    case HOME_RET_STATUS: Status_Open(); break;
    case HOME_RET_SORT: SortPanel_Open(); break;
    case HOME_RET_LIFT:
        gridLifted = true;
        gridLiftFrom = GameIdx;
        gridLiftMoved = false;
        break;
    case HOME_RET_SIDEBAR:
        ExpandSidebarMenu();
        sidebarItem = homeRetSidebarItem;
        sidebarSetRow = homeRetSetRow;
        sidebarPanelFocus = homeRetPanelFocus;
        if (homeRetPad)
            PadUi_Open(PadUi_KindOf(currentSystem));
        if (homeRetGameSel) GameSel_Open();
        break;
    default: break;
    }
}

static void Home_Poll(void)
{
    if (Home_XFadeActive() || homeUnmapAfterFrame || homeResumeAfterFrame
        || homeApplyAfterFrame) return;
    if (!Home_KeyPressed()) return;
    if (GameExitActive() || GameEnterActive() || isLaunching || screenSliding) return;
    if (currentState == SPLASH) return;
    if (currentState != SYSTEMS && mosaicExitPhase != MOSAIC_EXIT_NONE) return;
    /* Home only with a game: in-game → systems menu; on the systems menu
     * with a game parked by Home → toggle back. Otherwise do nothing. */
    if (homeReturn == HOME_RET_GAME && Home_AtMainMenu() && live.parked) {
        Sfx_Play(SFX_CLICK);
        Home_XFadeBeginOut();
    } else if (Home_InGame()) {
        Sfx_Play(SFX_CLICK);
        Home_GoToMainMenu();
    }
}

#endif
