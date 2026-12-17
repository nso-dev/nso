/* sidebar_ui.h - In-system sidebar: per-system settings, rail icons, the B menu and the NES/SNES
 * Game Screen settings panel. Part of main.c's single translation unit: main.c includes it at this
 * point of the file, after everything it uses. */
#ifndef NSO_SIDEBAR_UI_H
#define NSO_SIDEBAR_UI_H

/* ---- In-system sidebar (grid rail + B menu), as in the reference video:
 * four line icons (Single player, Play together, Play online, Settings),
 * icon + label rows when open, and a Settings panel over the blurred grid.
 * Icons are raylib primitives (no art). The first three have no function;
 * Two Players and Play online show a short Coming soon notification (notify.h). ---- */
typedef enum { SB_ITEM_SINGLE = 0, SB_ITEM_TOGETHER, SB_ITEM_ONLINE, SB_ITEM_SETTINGS,
               SB_ITEM_COUNT } SidebarItem;
static_assert(SB_ITEM_SINGLE == 0, "sidebar.item starts zeroed");
enum { SB_SET_VER_NA = 0, SB_SET_VER_NA_EU, SB_SET_RUMBLE, SB_SET_CONTROLS, SB_SET_CRTGEOM,
       SB_SET_PAD,
       SB_SET_COUNT };   /* PAD: the controller screen (NES/SNES/N64/GameCube);
                          * CRTGEOM: N64/GameCube only (NES/SNES have it as SB_RETRO_CRTGEOM) */

/* Stored per system in systems/<id>/config/nso.cfg ("<id>.versions", "<id>.rumble",
 * "<id>.show_controls"; NES/SNES also independent "<id>.pixel" and
 * "<id>.scanlines", each "0" or "1", default both on). A one-time
 * "<id>.screen_ver" = "2" stamp forces both on and drops leftover
 * "<id>.screen"; after that, the user's choices are kept. N64/GameCube
 * embeds still use .screen as EMBED_SCREEN_* (default Pixel Perfect; not
 * shown in Settings). */
typedef struct {
    int versions;
    bool rumble;
    bool showControls;
    int screen;       /* N64/GC embeds: EMBED_SCREEN_*; unused for NES/SNES */
    bool pixel;       /* NES/SNES: largest integer scale, square pixels */
    bool scanlines;   /* NES/SNES: scanlines at 90% opacity */
    bool crtgeom;     /* "CRT Effect" (shaders/crtgeom.glsl), off by default */
    int scale;        /* NES: Integer Scaling ("nes.scale": 0 off, 1 Original, 2 2x, 4 4x; NsoScaleParse) */
    bool noLimits;    /* NES: "No Hardware Limits" ("nes.nolimits"), off by default; a game's own switch wins */
} SysSettings;
static const char *const SCREEN_MODE_KEYS[3] = { "4:3", "pixel", "crt" };
static SysSettings sysSettings[MAX_SYSTEMS];


static void SysSettings_LoadAll(void) {
    char cfg[2112], v[32];
    bool retroReset = false;
    Lang_ConfigPath(cfg, sizeof(cfg));
    char *text = Cfg_ReadAll(cfg);   /* the whole file: it outgrew 4 KB */
    if (!text) return;
    for (int i = 0; i < systemCount; i++) {
        const char *id = systems[i].platform->id;
        char key[64];
        /* defaults: NA, rumble on, controls shown, Pixel Perfect + Scanlines on */
        SysSettings s = { 0, true, true, 1, true, true, false, 0, false };
        snprintf(key, sizeof(key), "%s.versions", id);
        if (Cfg_Get(text, key, v, sizeof(v))) s.versions = strcmp(v, "na_eu") == 0 ? 1 : 0;
        snprintf(key, sizeof(key), "%s.rumble", id);
        if (Cfg_Get(text, key, v, sizeof(v))) s.rumble = strcmp(v, "0") != 0;
        snprintf(key, sizeof(key), "%s.show_controls", id);
        if (Cfg_Get(text, key, v, sizeof(v))) s.showControls = strcmp(v, "0") != 0;
        if (SysIdIsRetro(id)) {
            if (Cfg_RetroScreenLoad(text, id, &s.pixel, &s.scanlines))
                retroReset = true;
        } else {
            snprintf(key, sizeof(key), "%s.screen", id);
            if (Cfg_Get(text, key, v, sizeof(v)))
                for (int m = 0; m < 3; m++) if (strcmp(v, SCREEN_MODE_KEYS[m]) == 0) s.screen = m;
        }
        snprintf(key, sizeof(key), "%s.crtgeom", id);
        if (Cfg_Get(text, key, v, sizeof(v))) s.crtgeom = strcmp(v, "1") == 0;
        if (strcmp(id, "nes") == 0 && Cfg_Get(text, "nes.scale", v, sizeof(v))) s.scale = NsoScaleParse(v);
        if (strcmp(id, "nes") == 0 && Cfg_Get(text, "nes.nolimits", v, sizeof(v))) s.noLimits = Cfg_FlagParse(v);
        sysSettings[i] = s;
    }
    if (retroReset) {
        static char a[65536], b[65536];
        bool ok = Cfg_RetroScreenStamp(text, "nes", a, sizeof(a))
               && Cfg_RetroScreenStamp(a, "nes", b, sizeof(b));
        if (ok) ok = Cfg_WriteAll(cfg, b);   /* each line routes to its owner file */
        if (!ok) fprintf(stderr, "NSO: cannot reset NES/SNES Game Screen in %s\n", cfg);
    }
    free(text);
}

static void SysSettings_Save(int sys) {
    char cfg[2112], key[64];
    const char *id = systems[sys].platform->id;
    const SysSettings *s = &sysSettings[sys];
    bool ok = true;
    Lang_ConfigPath(cfg, sizeof(cfg));
    snprintf(key, sizeof(key), "%s.versions", id);
    ok &= Cfg_SaveKey(cfg, key, s->versions ? "na_eu" : "na");
    snprintf(key, sizeof(key), "%s.rumble", id);
    ok &= Cfg_SaveKey(cfg, key, s->rumble ? "1" : "0");
    snprintf(key, sizeof(key), "%s.show_controls", id);
    ok &= Cfg_SaveKey(cfg, key, s->showControls ? "1" : "0");
    if (SysIdIsRetro(id)) {
        snprintf(key, sizeof(key), "%s.pixel", id);
        ok &= Cfg_SaveKey(cfg, key, s->pixel ? "1" : "0");
        snprintf(key, sizeof(key), "%s.scanlines", id);
        ok &= Cfg_SaveKey(cfg, key, s->scanlines ? "1" : "0");
        snprintf(key, sizeof(key), "%s.screen_ver", id);
        ok &= Cfg_SaveKey(cfg, key, NSO_RETRO_SCREEN_VER);
    }
    snprintf(key, sizeof(key), "%s.crtgeom", id);
    ok &= Cfg_SaveKey(cfg, key, s->crtgeom ? "1" : "0");
    if (strcmp(id, "nes") == 0) ok &= Cfg_SaveKey(cfg, "nes.scale", TextFormat("%d", s->scale));
    if (strcmp(id, "nes") == 0) ok &= Cfg_SaveKey(cfg, "nes.nolimits", s->noLimits ? "1" : "0");
    if (!ok) fprintf(stderr, "NSO: cannot save %s\n", cfg);
}

static bool SysIsNes(int sys) {
    return strcmp(systems[sys].platform->id, "nes") == 0;
}
static bool SysIsSnes(int sys) {
    return strcmp(systems[sys].platform->id, "snes") == 0;
}
static bool SysIsN64(int sys) {
    return strcmp(systems[sys].platform->id, "n64") == 0;
}
static bool SysIsGamecube(int sys) {
    return strcmp(systems[sys].platform->id, "gamecube") == 0;
}
static bool SysIdIsRetro(const char *id) {
    return id && (strcmp(id, "nes") == 0 || false);
}
/* The systems with a controller screen (padui.h): NES, SNES, N64 and GameCube. */
static bool SysHasPad(int sys) {
    return SysIsNes(sys) || SysIsN64(sys) || SysIsGamecube(sys);
}
static StrId PadEntryLabel(int sys) {
    (void)sys;
    return S_PC_ENTRY;
}
/* 0 NES, 1 SNES, 2 N64, 3 GameCube — the PadUi_Open / PadUi_Select kind. */
static int PadUi_KindOf(int sys) {
    if (SysIsGamecube(sys)) return 3;
    if (SysIsN64(sys)) return 2;
    return 0;
    return 0;
}


/* One-shot icon animation per item; selection changes animate only the new
 * item, while opening or confirming can replay the current item. */
static double sbAnimStart[SB_ITEM_COUNT] = { -100.0, -100.0, -100.0, -100.0 };
static int sbAnimDir[SB_ITEM_COUNT];
static const float SB_ANIM_ENTER_SEC = 0.55f;
static float sbGearRestAngle = 0.0f;
static float sbGearFromAngle = 0.0f;

static void SidebarAnim_Play(int item, int dir) {
    sbAnimStart[item] = GetTime();
    sbAnimDir[item] = dir;
    if (item == SB_ITEM_SETTINGS) {
        sbGearFromAngle = sbGearRestAngle;
        sbGearRestAngle += (float)dir * 80.0f;
    }
}

/* Side menu sounds sliced from the Switch Online side-menu reference clip (SFX_SIDE_*). Moving the focus and
 * opening the Settings panel still play NSO's earlier navigate / click; the clip's own sounds are SFX_SIDE_MOVE
 * and SFX_SIDE_ACCEPT: point these two at them to switch. */
#define SB_SFX_MOVE   SFX_NAVIGATE
#define SB_SFX_ACCEPT SFX_CLICK

static void Sidebar_Select(int item) {
    if (item == sidebar.item) return;
    sidebar.item = item;
    SidebarAnim_Play(item, +1);
    Sfx_Play(SB_SFX_MOVE);
}

/* Progress 0..1 of the item's one-shot, or -1 when it is at rest. */
static float SidebarAnim_Progress(int item) {
    float p = (float)(GetTime() - sbAnimStart[item]) / SB_ANIM_ENTER_SEC;
    return (p >= 0.0f && p < 1.0f) ? p : -1.0f;
}

/* Icon fills erase (alpha 0) inside the icon texture so overlapping people
 * hide what is behind them without knowing the background colour. */
static void IconErase(bool on) {
    if (on) {
        rlSetBlendFactors(RL_ONE, RL_ZERO, RL_FUNC_ADD);
        BeginBlendMode(BLEND_CUSTOM);
    } else {
        EndBlendMode();
    }
}

/* Polyline arc / ellipse of thickness th; angles in degrees (0 = right, 90 = down). */
static void IconArc(Vector2 c, float rx, float ry, float a0, float a1, float th, Color col) {
    int seg = 48;
    Vector2 prev = { c.x + rx * cosf(a0 * DEG2RAD), c.y + ry * sinf(a0 * DEG2RAD) };
    DrawCircleV(prev, th * 0.5f, col);
    for (int k = 1; k <= seg; k++) {
        float a = (a0 + (a1 - a0) * (float)k / (float)seg) * DEG2RAD;
        Vector2 p = { c.x + rx * cosf(a), c.y + ry * sinf(a) };
        DrawLineEx(prev, p, th, col);
        DrawCircleV(p, th * 0.5f, col);
        prev = p;
    }
}

/* Head + shoulders outline in a box of height s centred at c; fill hides
 * what is behind (used where people overlap). */
static void IconPerson(Vector2 c, float s, float th, Color col, Color fill, bool solidFill) {
    Vector2 head = { c.x, c.y - s * 0.22f };
    float hr = s * 0.2f;
    Rectangle body = { c.x - s * 0.34f, c.y + s * 0.06f, s * 0.68f, s * 0.42f };
    if (solidFill) {
        IconErase(true);
        DrawRectangleRounded(body, 0.9f, 24, fill);
        DrawCircleV(head, hr + th * 0.5f, fill);
        IconErase(false);
    }
    DrawRectangleRoundedLinesEx(body, 0.9f, 24, th, col);
    IconArc(head, hr, hr, 0.0f, 360.0f, th, col);
}

static float IconBump(float x) {   /* 0..1..0 over x in [0,1], 0 elsewhere */
    return (x <= 0.0f || x >= 1.0f) ? 0.0f : sinf(x * PI);
}

/* Video's settings gear as line art: six flat-topped teeth (one pointing
 * up) with rounded corners, traced as one closed outline, plus a round hole. */
static void IconGear(Vector2 c, float s, float th, float rotDeg, Color col) {
    const int n = 240;
    const float R = s * 0.40f, root = s * 0.315f;     /* tooth tip / valley radius */
    const float aTop = 14.0f, aBase = 26.5f;          /* half-angles: tooth top / flank foot */
    Vector2 prev = { 0 }, first = { 0 };
    for (int k = 0; k <= n; k++) {
        float a = 360.0f * (float)k / (float)n;
        float d = fmodf(a, 60.0f);                    /* angle from the nearest tooth centre */
        if (d > 30.0f) d = 60.0f - d;
        float u = (d <= aTop) ? 1.0f : (d >= aBase) ? 0.0f : 1.0f - (d - aTop) / (aBase - aTop);
        u = u * u * (3.0f - 2.0f * u);                /* smoothstep rounds tip and valley */
        float r = root + (R - root) * u;
        float ang = (a - 90.0f + rotDeg) * DEG2RAD;
        Vector2 pt = { c.x + r * cosf(ang), c.y + r * sinf(ang) };
        if (k == 0) first = pt;
        else DrawLineEx(prev, k == n ? first : pt, th, col);
        DrawCircleV(pt, th * 0.5f, col);
        prev = pt;
    }
    IconArc(c, s * 0.135f, s * 0.135f, 0.0f, 360.0f, th, col);
}

/* p: one-shot progress 0..1 (or < 0 at rest); dir: +1 enter, -1 leave (softer). */
static void DrawSidebarIcon(int item, Vector2 c, float s, Color col, Color fill, float p, int dir) {
    float th = fmaxf(2.0f, s * 0.065f);
    float amp = dir < 0 ? 0.5f : 1.0f;
    bool on = p >= 0.0f;
    switch (item) {
        case SB_ITEM_SINGLE: {   /* one small hop */
            float hop = on ? IconBump(p) * s * 0.10f * amp : 0.0f;
            IconPerson((Vector2){ c.x, c.y - hop }, s * 0.95f, th, col, fill, false);
        } break;
        case SB_ITEM_TOGETHER: {   /* members pop once in turn: left, right, front */
            Vector2 pos[3] = { { c.x - s * 0.2f, c.y - s * 0.12f }, { c.x + s * 0.2f, c.y - s * 0.12f },
                               { c.x, c.y + s * 0.16f } };
            for (int k = 0; k < 3; k++) {
                float sc = on ? 1.0f + 0.2f * amp * IconBump(p * 2.0f - (float)k * 0.5f) : 1.0f;
                IconPerson(pos[k], s * (k == 2 ? 0.62f : 0.55f) * sc, th * 0.85f, col, fill, true);
            }
        } break;
        case SB_ITEM_ONLINE: {   /* globe stays still; person hops like Single */
            Vector2 g = { c.x + s * 0.12f, c.y - s * 0.1f };
            float r = s * 0.36f;
            float ith = th * 0.8f;
            float hop = on ? IconBump(p) * s * 0.10f * amp : 0.0f;
            IconArc(g, r, r, 0.0f, 360.0f, th, col);
            /* 3 latitudes (north, equator, south) as chords */
            DrawLineEx((Vector2){ g.x - r, g.y }, (Vector2){ g.x + r, g.y }, ith, col);
            float lat = 0.38f * r;
            float hx = sqrtf(r * r - lat * lat);
            DrawLineEx((Vector2){ g.x - hx, g.y - lat }, (Vector2){ g.x + hx, g.y - lat }, ith, col);
            DrawLineEx((Vector2){ g.x - hx, g.y + lat }, (Vector2){ g.x + hx, g.y + lat }, ith, col);
            /* 3 meridians, 30° apart; one is the vertical diameter */
            for (int i = -1; i <= 1; i++) {
                float lon = (float)i * (PI / 6.0f);
                float sl = sinf(lon);
                float rx = r * fabsf(sl);
                if (rx < 0.5f)
                    DrawLineEx((Vector2){ g.x, g.y - r }, (Vector2){ g.x, g.y + r }, ith, col);
                else if (rx < r * 0.97f) {
                    if (sl >= 0.0f) IconArc(g, rx, r, -90.0f,  90.0f, ith, col);
                    else            IconArc(g, rx, r,  90.0f, 270.0f, ith, col);
                }
            }
            IconPerson((Vector2){ c.x - s * 0.22f, c.y + s * 0.22f - hop }, s * 0.55f, th * 0.85f, col, fill, true);
        } break;
        default: {   /* gear turns 80 degrees and holds its new position */
            float e = on ? 1.0f - (1.0f - p) * (1.0f - p) : 0.0f;  /* ease out */
            float angle = on ? sbGearFromAngle + (sbGearRestAngle - sbGearFromAngle) * e
                             : sbGearRestAngle;
            if (sbGearNerdLoaded) {
                /* nf-cod-gear spun around its ink centre, so it turns like the drawn gear */
                int gi = GetGlyphIndex(sbGearNerdFont, SB_NERD_GEAR);
                float scale = s / (float)sbGearNerdFont.baseSize;
                Vector2 org = { (sbGearNerdFont.glyphs[gi].offsetX + sbGearNerdFont.recs[gi].width * 0.5f) * scale,
                                (sbGearNerdFont.glyphs[gi].offsetY + sbGearNerdFont.recs[gi].height * 0.5f) * scale };
                DrawTextPro(sbGearNerdFont, sbGearUtf8, c, org, angle, s, 1.0f, col);
            } else {
                IconGear(c, s, th, angle, col);
            }
        } break;
    }
}

/* Icons are drawn SB_ICON_SS x larger into a transparent texture, mipmapped,
 * then drawn down with trilinear filtering: smooth edges on any background
 * without touching the rest of the UI (no global MSAA). */
#define SB_ICON_SS 4
static RenderTexture2D sbIconRT[SB_ITEM_COUNT];
static int sbIconRTSize = 0;
static bool sbIconAtRest[SB_ITEM_COUNT];   /* texture holds the resting icon in sbIconCol */
static Color sbIconCol[SB_ITEM_COUNT];

/* Settings panel pass: the panel is drawn here while it fades / slides, then composited with its alpha. */
static RenderTexture2D sbPanelRT = {0};
static float sbPanelA = 0.0f;   /* 0 = hidden, 1 = shown; follows the panel focus */

static void SidebarIcons_Unload(void) {
    if (sbPanelRT.id) UnloadRenderTexture(sbPanelRT);
    sbPanelRT = (RenderTexture2D){ 0 };
    for (int i = 0; i < SB_ITEM_COUNT; i++) {
        if (sbIconRT[i].id) UnloadRenderTexture(sbIconRT[i]);
        sbIconRT[i] = (RenderTexture2D){ 0 };
        sbIconAtRest[i] = false;
    }
    sbIconRTSize = 0;
}

/* Renders item's icon (box = logical size in px) and returns its texture. */
static Texture2D SidebarIcon_Render(int item, float box, float iconS, Color col, float p, int dir) {
    int size = (int)ceilf(box) * SB_ICON_SS;
    if (size != sbIconRTSize) {
        SidebarIcons_Unload();
        for (int i = 0; i < SB_ITEM_COUNT; i++) sbIconRT[i] = LoadRenderTexture(size, size);
        sbIconRTSize = size;
    }
    RenderTexture2D *rt = &sbIconRT[item];
    bool rest = p < 0.0f;
    if (rest && sbIconAtRest[item] && ColorIsEqual(sbIconCol[item], col)) return rt->texture;
    sbIconAtRest[item] = rest;   /* re-render only while animating or on a colour change */
    sbIconCol[item] = col;
    Color clear = { col.r, col.g, col.b, 0 };   /* same RGB: no dark fringe when filtered */
    BeginTextureMode(*rt);
    ClearBackground(clear);
    DrawSidebarIcon(item, (Vector2){ size * 0.5f, size * 0.5f }, iconS * SB_ICON_SS, col, clear, p, dir);
    EndTextureMode();
    GenTextureMipmaps(&rt->texture);
    SetTextureFilter(rt->texture, TEXTURE_FILTER_TRILINEAR);
    return rt->texture;
}

static float SidebarRowY(int item) {
    return (float)GetScreenHeight() * (0.590f + 0.085f * (float)item);
}

static void DrawFitText(Font font, const char *text, Vector2 at, float size, float maxW, Color col) {
    Vector2 m = MeasureTextEx(font, text, size, 1.0f);
    if (m.x > maxW && m.x > 0.0f) { size *= maxW / m.x; m = MeasureTextEx(font, text, size, 1.0f); }
    DrawTextEx(font, text, (Vector2){ at.x, at.y - m.y * 0.5f }, size, 1.0f, col);
}

/* ---- NES / SNES Settings panel: "Game Screen" with two independent toggles
 * (Pixel Perfect and Scanlines), a preview of the current combination, then
 * "Control Display". N64 keeps SidebarPanel_Draw as is. ---- */
enum { SB_RETRO_PIXEL = 0, SB_RETRO_SCANLINES = 1, SB_RETRO_CRTGEOM = 2, SB_RETRO_SCALE = SB_SET_COUNT,
       SB_RETRO_LIMITS };
static bool SysIsRetro(int sys) {
    return SysIdIsRetro(systems[sys].platform->id);
}

/* The Settings rows of the current system, top to bottom (sidebar.setRow is one of them): NES / SNES /
 * Mega Drive have the Game Screen toggles (NES adds Integer Scaling under Scanlines) and Control Display;
 * the others Versions, Rumble, Control Display and CRT Effect. Then the controller entry. */
static int SetRows(int out[8]) {
    int n = 0;
    if (SysIsRetro(currentSystem)) {
        out[n++] = SB_RETRO_PIXEL;
        out[n++] = SB_RETRO_SCANLINES;
        if (SysIsNes(currentSystem)) out[n++] = SB_RETRO_SCALE;
        out[n++] = SB_RETRO_CRTGEOM;
        if (SysIsNes(currentSystem)) out[n++] = SB_RETRO_LIMITS;
        out[n++] = SB_SET_CONTROLS;
    } else {
        for (int r = SB_SET_VER_NA; r <= SB_SET_CRTGEOM; r++) out[n++] = r;
    }
    if (SysHasPad(currentSystem)) out[n++] = SB_SET_PAD;
    return n;
}

static EmbedScreen ActiveEmbedScreen(void) {
    const SysSettings *s = &sysSettings[currentSystem];
    bool crt = crtSession.active ? crtSession.shown : s->crtgeom;   /* the running game's own CRT Effect switch */
    if (SysIsRetro(currentSystem))
        return (EmbedScreen){ s->pixel, s->scanlines, false, crt, SysIsNes(currentSystem) ? s->scale : 0 };
    return (EmbedScreen){
        s->screen == EMBED_SCREEN_PIXEL,
        s->screen == EMBED_SCREEN_CRT || crt,   /* no Scanlines toggle: the CRT look has its beam lines */
        s->screen != EMBED_SCREEN_PIXEL,
        crt,
        0
    };
}

/* Optional local screenshot (never shipped; assets/images/ is gitignored):
 * assets/images/settings_<id>.png. Loaded once; code-drawn scene otherwise. */
static Texture2D retroShot[2];
static bool retroShotTried[2];

static Texture2D RetroShot(bool snes) {
    int k = snes ? 1 : 0;
    if (!retroShotTried[k]) {
        retroShotTried[k] = true;
        const char *p = GetDataPath(snes ? "assets/images/settings_snes.png" : "assets/images/settings_nes.png");
        if (FileExists(p)) {
            retroShot[k] = LoadTexture(p);
            if (retroShot[k].id) SetTextureFilter(retroShot[k], TEXTURE_FILTER_BILINEAR);
        }
    }
    return retroShot[k];
}

static void RetroShots_Unload(void) {
    for (int k = 0; k < 2; k++) {
        if (retroShot[k].id) UnloadTexture(retroShot[k]);
        retroShot[k] = (Texture2D){ 0 };
        retroShotTried[k] = false;
    }
}

/* Generic platformer scene on a 64 x 48 cell canvas: sky, clouds, blocks,
 * a pipe, bushes, ground and a status bar. NES palette or a richer SNES one. */
static void DrawRetroScene(Rectangle r, bool snes) {
    float u = r.width / 64.0f, v = r.height / 48.0f;
#define RS_CELL(cx, cy, cw, chh, col) DrawRectangleRec((Rectangle){ r.x + (cx) * u, r.y + (cy) * v, (cw) * u, (chh) * v }, col)
    if (snes) {
        DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)(r.height * 0.8f),
                               (Color){ 96, 160, 248, 255 }, (Color){ 200, 232, 255, 255 });
        DrawCircleV((Vector2){ r.x + 14 * u, r.y + 37 * v }, 11 * u, (Color){ 72, 176, 96, 255 });
        DrawCircleV((Vector2){ r.x + 44 * u, r.y + 38 * v }, 14 * u, (Color){ 48, 152, 80, 255 });
        DrawCircleV((Vector2){ r.x + 12 * u, r.y + 34 * v }, 3 * u, (Color){ 120, 208, 128, 255 });
    } else {
        RS_CELL(0, 0, 64, 39, ((Color){ 164, 228, 252, 255 }));
    }
    Color cloud = WHITE;
    RS_CELL(6, 5, 7, 3, cloud); RS_CELL(8, 4, 3, 1, cloud);
    RS_CELL(44, 3, 8, 3, cloud); RS_CELL(46, 2, 4, 1, cloud);
    Color blk = snes ? (Color){ 248, 200, 40, 255 } : (Color){ 228, 160, 72, 255 };
    Color blkD = snes ? (Color){ 176, 112, 16, 255 } : (Color){ 136, 80, 24, 255 };
    RS_CELL(18, 12, 8, 4, blkD); RS_CELL(18.5f, 12.5f, 7, 3, blk);
    RS_CELL(7, 22, 8, 4, blkD); RS_CELL(7.5f, 22.5f, 7, 3, blk);
    /* hero */
    Color hat = snes ? (Color){ 232, 40, 40, 255 } : (Color){ 200, 56, 32, 255 };
    RS_CELL(28, 9, 4, 2, hat); RS_CELL(28, 11, 4, 2, ((Color){ 252, 188, 148, 255 }));
    RS_CELL(28, 13, 4, 3, (snes ? (Color){ 40, 72, 216, 255 } : hat));
    /* big blocks */
    RS_CELL(30, 18, 10, 20, ((Color){ 152, 184, 248, 255 }));
    RS_CELL(22, 25, 10, 13, ((Color){ 248, 200, 192, 255 }));
    RS_CELL(40, 19, 1.5f, 19, ((Color){ 24, 24, 24, 255 }));
    /* pipe */
    Color pipe = snes ? (Color){ 24, 200, 72, 255 } : (Color){ 56, 168, 40, 255 };
    Color pipeD = snes ? (Color){ 8, 120, 40, 255 } : (Color){ 24, 104, 16, 255 };
    RS_CELL(48, 24, 10, 3, pipeD); RS_CELL(49, 27, 8, 11, pipe); RS_CELL(50, 27, 1.5f, 11, ((Color){ 160, 240, 160, 255 }));
    /* bushes */
    for (int k = 0; k < 3; k++) {
        DrawCircleV((Vector2){ r.x + (4.5f + k * 4.0f) * u, r.y + 36.5f * v }, 2.0f * u, pipe);
    }
    /* ground + status bar */
    RS_CELL(0, 38, 64, 3, (snes ? (Color){ 216, 160, 88, 255 } : (Color){ 228, 200, 120, 255 }));
    for (int k = 0; k < 16; k++) RS_CELL(k * 4.0f, 38.5f, 2, 1, ((Color){ 96, 64, 24, 255 }));
    RS_CELL(0, 41, 64, 7, ((Color){ 16, 16, 16, 255 }));
    RS_CELL(2, 42, 36, 5, ((Color){ 232, 232, 232, 255 })); RS_CELL(3, 43, 34, 3, ((Color){ 24, 24, 24, 255 }));
    for (int k = 0; k < 3; k++) { RS_CELL(42 + k * 7.0f, 42, 6, 5, ((Color){ 232, 232, 232, 255 }));
                                  RS_CELL(43 + k * 7.0f, 43, 4, 3, ((Color){ 176, 216, 216, 255 })); }
#undef RS_CELL
}

/* Preview of the current Pixel Perfect + Scanlines combination. The picture
 * keeps the game's aspect (dark side bars in a 4:3 frame); scanlines are
 * overlaid when that toggle is on. */
static void DrawRetroThumb(Rectangle r, bool snes, bool scanlines, bool allowShot) {
    float w = r.width * 0.82f;
    DrawRectangleRec(r, (Color){ 66, 68, 68, 255 });
    Rectangle img = { r.x + (r.width - w) * 0.5f, r.y, w, r.height };
    Texture2D shot = allowShot ? RetroShot(snes) : (Texture2D){ 0 };
    if (shot.id) {
        DrawTexturePro(shot, (Rectangle){ 0, 0, (float)shot.width, (float)shot.height }, img,
                       (Vector2){ 0 }, 0.0f, WHITE);
    } else {
        BeginScissorMode((int)img.x, (int)img.y, (int)ceilf(img.width), (int)ceilf(img.height));
        DrawRetroScene(img, snes);
        EndScissorMode();
    }
    if (scanlines) {
        float step = fmaxf(2.0f, img.height / 48.0f);
        for (float y = img.y; y < img.y + img.height; y += step)
            DrawRectangleRec((Rectangle){ img.x, y, img.width, step * 0.45f }, Fade((Color){ 40, 60, 70, 255 }, 0.28f));
    }
}

/* Settings panel vertical rhythm, in fractions of the screen height: rows are ~5.8% tall, stacked
 * with a small gap inside a section; each later section is a heading followed by its rows. */
#define SB_ROW_H     0.058f
#define SB_ROW_STEP  0.076f   /* row top to next row top inside a section */
#define SB_HEAD_GAP  0.042f   /* heading centre to the top of its first row */

/* Retro rows: a checkbox row, or the Integer Scaling value row. y is the row centre. */
static void SidebarRetroRow_Draw(Font font, Color red, float y, int id, StrId label, bool on) {
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    float cx = sw * 0.455f, bx = sw * 0.481f, bw = sw * 0.390f, bh = sh * SB_ROW_H;
    float th = fmaxf(2.0f, sh * 0.0028f), r = sh * 0.016f;
    float osize = (float)font.baseSize * 1.2f;
    Color pink = { 238, 139, 144, 255 };
    bool cur = (id == sidebar.setRow);
    Rectangle box = { bx, y - bh * 0.5f, bw * 0.99f, bh };
    if (cur) DrawRectangleRec(box, (Color){ 223, 233, 231, 255 });
    else DrawRectangleLinesEx(box, th * 0.6f, WHITE);
    DrawFitText(font, T(label), (Vector2){ sw * 0.504f, y }, osize, bw - sw * 0.03f, cur ? pink : WHITE);
    if (id == SB_SET_PAD) return;   /* the controller entry has no checkbox */
    if (id == SB_RETRO_SCALE) {
        int scale = sysSettings[currentSystem].scale;
        const char *val = scale == 0 ? T(S_SET_SCALE_OFF) : scale == 1 ? T(S_SET_SCALE_ORIG)
                        : TextFormat("%dx", scale);
        Vector2 m = MeasureTextEx(font, val, osize, 1.0f);
        DrawFitText(font, val, (Vector2){ box.x + box.width - m.x - sw * 0.015f, y }, osize, m.x + 1.0f, cur ? pink : WHITE);
        return;
    }
    Rectangle cb = { cx - r, y - r, r * 2.0f, r * 2.0f };
    if (on) {
        DrawRectangleRec(cb, red);
        DrawLineEx((Vector2){ cb.x + r * 0.45f, y + r * 0.05f }, (Vector2){ cx - r * 0.15f, y + r * 0.5f }, th * 1.3f, WHITE);
        DrawLineEx((Vector2){ cx - r * 0.15f, y + r * 0.5f }, (Vector2){ cb.x + r * 1.6f, y - r * 0.5f }, th * 1.3f, WHITE);
    } else {
        DrawRectangleLinesEx(cb, th * 0.7f, WHITE);
    }
}

static void SidebarPanelRetro_Draw(Font font, Color red) {
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    const SysSettings *st = &sysSettings[currentSystem];
    bool snes = SysIsSnes(currentSystem);
    bool nes = SysIsNes(currentSystem);
    float hx = sw * 0.446f, bx = sw * 0.481f;
    float th = fmaxf(2.0f, sh * 0.0028f);
    float hsize = (float)font.baseSize * 0.85f;
    /* NES (7 rows) is the tallest: tighter gaps. SNES / Mega Drive spread the same rhythm a little. */
    const float secGap = nes ? 0.042f : 0.076f;    /* previous row bottom -> next heading centre */
    const float headGap = nes ? 0.034f : 0.062f;   /* heading centre -> next row top */

    DrawFitText(font, T(S_SET_SCREEN), (Vector2){ hx, sh * 0.084f }, hsize, sw - hx, WHITE);

    /* Compact thumbnail (0.125 sh tall, same proportions as the old 0.155 one). */
    const float thumbScale = 0.125f / 0.155f;
    float ch = sh * 0.125f;
    float fw = (sw * 0.112f + 2.0f * th) * thumbScale;
    Rectangle frame = { bx, sh * 0.114f, fw, ch };
    DrawRectangleLinesEx(frame, th * 0.6f, WHITE);
    Rectangle thumb = { frame.x + th, frame.y + th, fw - 2.0f * th, ch - 2.0f * th };
    DrawRetroThumb(thumb, snes, st->scanlines, SysIsNes(currentSystem) || snes);

    /* Game Screen rows: NES adds Integer Scaling under Scanlines (a value instead of a checkbox) and No Hardware
     * Limits last */
    const int nRows = nes ? 5 : 3;
    const int ids[5] = { SB_RETRO_PIXEL, SB_RETRO_SCANLINES, nes ? SB_RETRO_SCALE : SB_RETRO_CRTGEOM, SB_RETRO_CRTGEOM,
                         SB_RETRO_LIMITS };
    const StrId labels[5] = { S_SET_PIXEL, S_SET_SCANLINES, nes ? S_SET_SCALE : S_SET_CRTGEOM, S_SET_CRTGEOM,
                              S_SET_NOLIMITS };
    const bool on[5] = { st->pixel, st->scanlines, nes ? false : st->crtgeom, st->crtgeom, st->noLimits };
    float top = 0.265f;   /* top of the first row */
    for (int k = 0; k < nRows; k++, top += SB_ROW_STEP)
        SidebarRetroRow_Draw(font, red, sh * (top + SB_ROW_H * 0.5f), ids[k], labels[k], on[k]);
    top += SB_ROW_H - SB_ROW_STEP;   /* bottom of the last Game Screen row */

    /* Control Display, then the controller entry (NES / SNES). */
    float hy = top + secGap;
    DrawFitText(font, T(S_SET_CTRL_DISPLAY), (Vector2){ hx, sh * hy }, hsize, sw - hx, WHITE);
    top = hy + headGap;
    SidebarRetroRow_Draw(font, red, sh * (top + SB_ROW_H * 0.5f), SB_SET_CONTROLS, S_SET_CONTROLS, st->showControls);
    top += SB_ROW_H;

    if (SysHasPad(currentSystem)) {
        hy = top + secGap;
        DrawFitText(font, T(S_PC_HEAD), (Vector2){ hx, sh * hy }, hsize, sw - hx, WHITE);
        top = hy + headGap;
        SidebarRetroRow_Draw(font, red, sh * (top + SB_ROW_H * 0.5f), SB_SET_PAD, PadEntryLabel(currentSystem), false);
    }
}

/* N64 / GameCube rows: radio (versions) or checkbox, or the controller entry (mark < 0). y is the centre. */
static void SidebarPanelRow_Draw(Font font, Color red, float y, int id, StrId label, int mark, bool on) {
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    float cx = sw * 0.46f, bx = sw * 0.485f, bw = sw * 0.387f, bh = sh * SB_ROW_H;
    float th = fmaxf(2.0f, sh * 0.0028f), r = sh * 0.016f;
    float osize = (float)font.baseSize * 1.2f;
    bool cur = (id == sidebar.setRow);
    Rectangle box = { bx, y - bh * 0.5f, bw, bh };
    if (cur) DrawRectangleRec(box, WHITE);
    else DrawRectangleLinesEx(box, th, WHITE);
    DrawFitText(font, T(label), (Vector2){ bx + sw * 0.0225f, y }, osize, bw - sw * 0.03f, cur ? red : WHITE);
    if (mark < 0) return;
    if (mark > 0) {
        if (on) {
            DrawCircleV((Vector2){ cx, y }, r, WHITE);
            DrawCircleV((Vector2){ cx, y }, r * 0.62f, red);
        } else {
            IconArc((Vector2){ cx, y }, r, r, 0.0f, 360.0f, th, WHITE);
        }
        return;
    }
    Rectangle cb = { cx - r, y - r, r * 2.0f, r * 2.0f };
    if (on) {
        DrawRectangleRec(cb, red);
        DrawLineEx((Vector2){ cb.x + r * 0.45f, y + r * 0.05f }, (Vector2){ cx - r * 0.15f, y + r * 0.5f }, th * 1.3f, WHITE);
        DrawLineEx((Vector2){ cx - r * 0.15f, y + r * 0.5f }, (Vector2){ cb.x + r * 1.6f, y - r * 0.5f }, th * 1.3f, WHITE);
    } else {
        DrawRectangleLinesEx(cb, th, WHITE);
    }
}

/* Settings panel (right of the open menu, over the blurred grid). */
static void SidebarPanel_Draw(Font font, Color red) {
    if (SysIsRetro(currentSystem)) { SidebarPanelRetro_Draw(font, red); return; }
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    const SysSettings *st = &sysSettings[currentSystem];
    float hx = sw * 0.449f;
    float hsize = (float)font.baseSize * 0.85f;
    const float secGap = 0.050f;   /* previous row bottom -> next heading centre */
    struct { StrId head; int id; StrId label; int mark; bool on; } secs[] = {
        { S_SET_VERSIONS, SB_SET_VER_NA,    S_SET_VER_NA,  1, st->versions == 0 },
        { 0,              SB_SET_VER_NA_EU, S_SET_VER_NA_EU, 1, st->versions == 1 },
        { S_SET_RUMBLE,   SB_SET_RUMBLE,   S_SET_ENABLED, 0, st->rumble },
        { S_SET_CONTROLS, SB_SET_CONTROLS, S_SET_SHOW,    0, st->showControls },
        { S_SET_SCREEN,   SB_SET_CRTGEOM,  S_SET_CRTGEOM, 0, st->crtgeom },
        { S_PC_HEAD,      SB_SET_PAD,      PadEntryLabel(currentSystem), -1, false } };
    float hy = 0.098f, top = 0.0f;   /* heading centre, then top of the next row */
    for (int k = 0; k < 6; k++) {
        if (secs[k].id == SB_SET_PAD && !SysHasPad(currentSystem)) break;
        if (k == 1) top += SB_ROW_STEP;   /* second version row, same section */
        else {
            if (k > 0) hy = top + SB_ROW_H + secGap;
            DrawFitText(font, T(secs[k].head), (Vector2){ hx, sh * hy }, hsize, sw - hx, WHITE);
            top = hy + SB_HEAD_GAP;
        }
        SidebarPanelRow_Draw(font, red, sh * (top + SB_ROW_H * 0.5f), secs[k].id, secs[k].label, secs[k].mark, secs[k].on);
    }
}

/* Settings panel vertical shift: the controller mapping page (padui). */
static float sbPanelShift = 0.0f;

#endif
