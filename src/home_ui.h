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
    if (trans.sliding || home.resumePending) return false;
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
    if (scrape.busy) ScrapeMenu_Cancel();
    if (detailsOpen) Details_Close();
    HideFlip_Finish();
    if (statusOpen) Status_Close();
    if (SortPanel_Active()) SortPanel_Close();
    sidebar.expandPending = false;
    sidebar.closing = false;
    sidebar.open = false;
    sidebar.panelFocus = false;
    sbWidthPhase = SB_WIDTH_IDLE;
    {
        float rail = SidebarRailWidth();
        sidebar.width = rail;
        sidebar.targetWidth = rail;
    }
    mosaicExitPhase = MOSAIC_EXIT_NONE;
    powerDialogOpen = false;
    if (ctlOpen) Ctl_Close();
    if (updOpen) Upd_Close();
    if (dlOpen) Downloads_Close();
    if (currentState == MOSAIC) InfoBar_Request(INFO_BAR_MOSAIC);
}

static void Home_RememberGrid(void)
{
    if (currentState == MOSAIC || currentState == LAUNCHING || currentState == EMBED || Home_InGame()) {
        home.retSys = currentSystem;
        home.retGame = (Home_InGame() && launchingGameIdx >= 0) ? launchingGameIdx : GameIdx;
        home.retViewY = viewportY;
    }
}

static void Home_SaveReturn(void)
{
    if (home.returnTo != HOME_RET_NONE) return;
    Home_RememberGrid();
    if (Home_InGame()) {
        home.returnTo = HOME_RET_GAME;
        return;
    }
    if (currentState == SYSTEMS) { home.returnTo = HOME_RET_SYSTEMS; return; }
    if (detailsOpen) { home.returnTo = HOME_RET_DETAILS; return; }
    if (statusOpen) { home.returnTo = HOME_RET_STATUS; return; }
    if (SortPanel_Active()) { home.returnTo = HOME_RET_SORT; return; }
    if (gridLifted) { home.returnTo = HOME_RET_LIFT; return; }
    if (sidebar.open || sidebar.expandPending || sidebar.closing || sidebar.panelFocus
        || padOpen || gsOpen || GameSel_Busy() || scrape.busy) {
        home.returnTo = HOME_RET_SIDEBAR;
        home.retSidebarItem = sidebar.item;
        home.retSetRow = sidebar.setRow;
        home.retPanelFocus = sidebar.panelFocus;
        home.retPad = padOpen;
        home.retGameSel = gsOpen || GameSel_Busy();
        return;
    }
    if (currentState == MOSAIC)
        home.returnTo = HOME_RET_MOSAIC;
}

static void Home_PrepareGrid(int sys, int game, float viewY)
{
    if (sys >= 0 && sys < systemCount) currentSystem = sys;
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
    if (home.underlay.id) { UnloadTexture(home.underlay); home.underlay = (Texture2D){ 0 }; }
    if (home.menuRt.id) { UnloadRenderTexture(home.menuRt); home.menuRt = (RenderTexture2D){ 0 }; }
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
        home.underlay = LoadTextureFromImage(img);
        if (home.underlay.id)
            SetTextureFilter(home.underlay, TEXTURE_FILTER_BILINEAR);
        UnloadImage(img);
    }
}

static void Home_EnsureMenuRt(void)
{
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    /* twice the screen (supersampled: MSAA does not reach a texture), or the screen size when that fails */
    if (home.menuRt.id && !(home.menuRt.texture.width == sw * 2 && home.menuRt.texture.height == sh * 2) &&
        !(home.menuRt.texture.width == sw && home.menuRt.texture.height == sh)) {
        UnloadRenderTexture(home.menuRt);
        home.menuRt = (RenderTexture2D){ 0 };
    }
    if (!home.menuRt.id) home.menuRt = LoadRenderTexture(sw * 2, sh * 2);
    if (!home.menuRt.id) home.menuRt = LoadRenderTexture(sw, sh);
    if (home.menuRt.id) SetTextureFilter(home.menuRt.texture, TEXTURE_FILTER_BILINEAR);
}

static void Home_DrawXFade(float menuAlpha)
{
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    if (home.underlay.id) {
        DrawTexturePro(home.underlay,
                       (Rectangle){ 0, 0, (float)home.underlay.width, (float)home.underlay.height },
                       (Rectangle){ 0, 0, (float)sw, (float)sh },
                       (Vector2){ 0, 0 }, 0.0f, WHITE);
    } else {
        ClearBackground(MENU_BG);
    }
    if (menuAlpha <= 0.0f) return;
    Home_EnsureMenuRt();
    if (!home.menuRt.id) {
        DrawSystemMenu(0.0f);
        return;
    }
    BeginTextureMode(home.menuRt);
    rlPushMatrix();
    rlScalef((float)home.menuRt.texture.width / (float)sw, (float)home.menuRt.texture.height / (float)sh, 1.0f);
    uiInRt = true;
    DrawSystemMenu(0.0f);
    uiInRt = false;
    rlPopMatrix();
    EndTextureMode();
    DrawTexturePro(home.menuRt.texture,
                   (Rectangle){ 0, 0, (float)home.menuRt.texture.width, -(float)home.menuRt.texture.height },
                   (Rectangle){ 0, 0, (float)sw, (float)sh },
                   (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, menuAlpha));
}

static bool Home_XFadeActive(void) { return home.xFade != HOME_XFADE_NONE; }

static float Home_MenuAlpha(void)
{
    if (home.xFade == HOME_XFADE_IN) return home.xFadeT;
    if (home.xFade == HOME_XFADE_OUT) return 1.0f - home.xFadeT;
    return 1.0f;
}

static void Home_ParkAfterFrame(void)
{
    if (!home.unmapAfterFrame) return;
    home.unmapAfterFrame = false;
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
        home.unmapAfterFrame = true; /* unmap only after the snapshot is on screen */
    }
    currentState = SYSTEMS;
    menuBarFocus = -1;
    powerDialogOpen = false;
    if (ctlOpen) Ctl_Close();
    if (updOpen) Upd_Close();
    if (dlOpen) Downloads_Close();
    introOpacity = 0.0f;
    introFrames = INTRO_FRAMES;
    mosaicIntroPhase = MOSAIC_INTRO_NONE;
    mosaicExitPhase = MOSAIC_EXIT_NONE;
    home.xFade = HOME_XFADE_IN;
    home.xFadeT = 0.0f;
}

static void Home_ApplyReturn(void)
{
    HomeReturn dest = home.returnTo;
    home.returnTo = HOME_RET_NONE;
    switch (dest) {
    case HOME_RET_SYSTEMS:
        break;
    case HOME_RET_MOSAIC:
    case HOME_RET_DETAILS:
    case HOME_RET_STATUS:
    case HOME_RET_SORT:
    case HOME_RET_LIFT:
    case HOME_RET_SIDEBAR:
        Home_PrepareGrid(home.retSys, home.retGame, home.retViewY);
        if (frontendArtsParked) FrontendArts_Reload();
        MenuArts_Unload();
        mosaicIntroPhase = MOSAIC_INTRO_NONE;
        mosaicRevealWait = false;
        MosaicBlur_HoldEnd();
        currentState = MOSAIC;
        if (dest != HOME_RET_MOSAIC) home.returnTo = dest;
        break;
    case HOME_RET_GAME:
        if (!live.parked) break;
        Home_PrepareGrid(live.sys, live.game, home.retViewY);
        /* Resume behind the still-visible snapshot; no enter veil. */
        Live_Resume();
        home.resumeAfterFrame = true;
        break;
    default:
        break;
    }
}

static void Home_XFadeBeginOut(void)
{
    home.xFade = HOME_XFADE_OUT;
    home.xFadeT = 0.0f;
}

static void Home_XFadeStep(float dt)
{
    if (home.xFade == HOME_XFADE_IN) {
        home.xFadeT += dt / HOME_XFADE_SEC;
        if (home.xFadeT >= 1.0f) {
            home.xFadeT = 1.0f;
            home.xFade = HOME_XFADE_NONE;
            /* Keep the underlay: a later Home fades back to it. */
            if (home.menuRt.id) {
                UnloadRenderTexture(home.menuRt);
                home.menuRt = (RenderTexture2D){ 0 };
            }
        }
    } else if (home.xFade == HOME_XFADE_OUT) {
        home.xFadeT += dt / HOME_XFADE_SEC;
        if (home.xFadeT >= 1.0f) {
            home.xFadeT = 1.0f;
            home.xFade = HOME_XFADE_NONE;
            /* Apply after this frame's snapshot has been swapped, so the
             * grid or the enter veil cannot flash over it. */
            home.applyAfterFrame = true;
        }
    }
}

static void Home_ApplyDeferredOverlay(void)
{
    HomeReturn dest = home.returnTo;
    if (dest != HOME_RET_DETAILS && dest != HOME_RET_STATUS && dest != HOME_RET_SORT
        && dest != HOME_RET_LIFT && dest != HOME_RET_SIDEBAR) return;
    if (currentState != MOSAIC || trans.sliding || mosaicRevealWait) return;
    if (mosaicIntroPhase != MOSAIC_INTRO_NONE) return;
    if (Home_XFadeActive()) return;
    home.returnTo = HOME_RET_NONE;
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
        sidebar.item = home.retSidebarItem;
        sidebar.setRow = home.retSetRow;
        sidebar.panelFocus = home.retPanelFocus;
        if (home.retPad)
            PadUi_Open(PadUi_KindOf(currentSystem));
        if (home.retGameSel) GameSel_Open();
        break;
    default: break;
    }
}

static void Home_Poll(void)
{
    if (Home_XFadeActive() || home.unmapAfterFrame || home.resumeAfterFrame
        || home.applyAfterFrame) return;
    if (!Home_KeyPressed()) return;
    if (GameExitActive() || GameEnterActive() || isLaunching || trans.sliding) return;
    if (currentState == SPLASH) return;
    if (currentState != SYSTEMS && mosaicExitPhase != MOSAIC_EXIT_NONE) return;
    /* Home only with a game: in-game → systems menu; on the systems menu
     * with a game parked by Home → toggle back. Otherwise do nothing. */
    if (home.returnTo == HOME_RET_GAME && Home_AtMainMenu() && live.parked) {
        Sfx_Play(SFX_CLICK);
        Home_XFadeBeginOut();
    } else if (Home_InGame()) {
        Sfx_Play(SFX_CLICK);
        Home_GoToMainMenu();
    }
}

#endif
