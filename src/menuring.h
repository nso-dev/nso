/* menuring.h - The Switch-home cursors: the dock icon disc with its pastel ring (DrawMenuBarCursor)
 * and the system-card selection ring (DrawMenuSelectRing), both baked into textures. Part of
 * main.c's single translation unit: main.c includes it at this point of the file, after everything
 * it uses. */
#ifndef NSO_MENURING_H
#define NSO_MENURING_H

/* Bar-icon cursor (Switch home): a filled disc slightly lighter than the
 * pill (#4a4a4a) and a thin ring with a soft pastel gradient around the
 * circumference. The gradient rotates at the same GetTime()*3 rate as
 * MenuGlow. Diameter is computed from the bar height so the circle sits
 * fully inside the pill with a small equal top/bottom margin. Ring width
 * is 2.5% of the diameter plus 3px inward (outer radius stays put; the
 * fill shrinks). */
static const float MENU_BAR_CURSOR_MARGIN = 4.5f;   /* px at 1920, times kHud */
static const float MENU_BAR_CURSOR_RING = 0.025f;   /* fraction of diameter */
static const float MENU_BAR_CURSOR_RING_ADD = 3.0f; /* extra thickness toward center, px at 1920 */
static const Color MENU_BAR_CURSOR_FILL = { 74, 74, 74, 255 };     /* #4a4a4a */
static const Color MENU_BAR_LABEL_COL = { 94, 200, 240, 255 };     /* #5ec8f0 */

/* Pastel stops (Y-down UVs): BR mint, BL violet, TL pink/lavender, TR periwinkle. */
static const Color MENU_BAR_RING_COL[4] = {
    { 184, 232, 224, 255 },
    { 204, 180, 228, 255 },
    { 236, 204, 224, 255 },
    { 184, 204, 242, 255 },
};

static Image menuBarCursorImg;
static Texture2D menuBarCursorTex;
static Color *menuBarCursorPix;
static int menuBarCursorSize;

static void MenuBarCursorTex_Unload(void)
{
    if (menuBarCursorTex.id) UnloadTexture(menuBarCursorTex);
    menuBarCursorTex = (Texture2D){ 0 };
    /* Image.data is the same buffer; UnloadImage would free it. */
    if (menuBarCursorPix) {
        RL_FREE(menuBarCursorPix);
        menuBarCursorPix = NULL;
    }
    menuBarCursorImg = (Image){ 0 };
    menuBarCursorSize = 0;
}

static bool MenuBarCursorTex_Ensure(int size)
{
    if (size < 2) size = 2;
    if (menuBarCursorTex.id && menuBarCursorSize == size && menuBarCursorPix) return true;
    MenuBarCursorTex_Unload();
    menuBarCursorPix = (Color *)RL_CALLOC((size_t)size * (size_t)size, sizeof(Color));
    if (!menuBarCursorPix) return false;
    menuBarCursorImg = (Image){
        .data = menuBarCursorPix,
        .width = size,
        .height = size,
        .mipmaps = 1,
        .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8
    };
    menuBarCursorTex = LoadTextureFromImage(menuBarCursorImg);
    if (!menuBarCursorTex.id) {
        MenuBarCursorTex_Unload();
        return false;
    }
    SetTextureFilter(menuBarCursorTex, TEXTURE_FILTER_BILINEAR);
    menuBarCursorSize = size;
    return true;
}

static float MenuBarSmoothstep(float e0, float e1, float x)
{
    float t;
    if (e1 <= e0) return (x >= e1) ? 1.0f : 0.0f;
    t = (x - e0) / (e1 - e0);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

/* Slight saturation bump for the shared main-menu cursor (system tiles and dock). */
static Color MenuBarRingSaturate(Color c, float k)
{
    float r = (float)c.r, g = (float)c.g, b = (float)c.b;
    float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b));
    float s;
    if (mx < 1.0f) return c;
    s = (mx - mn) / mx;
    if (s * k > 1.0f) k = 1.0f / s;
    r = mx - (mx - r) * k;
    g = mx - (mx - g) * k;
    b = mx - (mx - b) * k;
    if (r < 0.0f) r = 0.0f;
    if (r > 255.0f) r = 255.0f;
    if (g < 0.0f) g = 0.0f;
    if (g > 255.0f) g = 255.0f;
    if (b < 0.0f) b = 0.0f;
    if (b > 255.0f) b = 255.0f;
    return (Color){
        (unsigned char)(r + 0.5f),
        (unsigned char)(g + 0.5f),
        (unsigned char)(b + 0.5f),
        c.a
    };
}

static Color MenuBarRingGrad(float ang)
{
    /* Y-down: BR mint 0.125, BL violet 0.375, TL pink 0.625, TR periwinkle 0.875. */
    float t = ang * (0.5f / 3.14159265f);
    t -= floorf(t);
    const Color *c = MENU_BAR_RING_COL;
    int i0;
    float u;
    if (t >= 0.125f && t < 0.375f) { i0 = 0; u = (t - 0.125f) / 0.25f; }
    else if (t >= 0.375f && t < 0.625f) { i0 = 1; u = (t - 0.375f) / 0.25f; }
    else if (t >= 0.625f && t < 0.875f) { i0 = 2; u = (t - 0.625f) / 0.25f; }
    else {
        i0 = 3;
        u = ((t >= 0.875f) ? (t - 0.875f) : (t + 0.125f)) / 0.25f;
    }
    Color a = c[i0], b = c[(i0 + 1) & 3];
    Color col = {
        (unsigned char)(a.r + (int)((float)(b.r - a.r) * u + 0.5f)),
        (unsigned char)(a.g + (int)((float)(b.g - a.g) * u + 0.5f)),
        (unsigned char)(a.b + (int)((float)(b.b - a.b) * u + 0.5f)),
        255
    };
    return MenuBarRingSaturate(col, 1.15f);
}

static void DrawMenuBarCursor(Vector2 c, float diam, float ringW, float scale, float alpha)
{
    float pad = 2.0f;
    float side = diam + 2.0f * pad;
    int size = (int)ceilf(side);
    float cx, cy, outer, inner, angle, aa;
    if (!MenuBarCursorTex_Ensure(size)) return;
    cx = (float)size * 0.5f;
    cy = (float)size * 0.5f;
    outer = diam * 0.5f;
    inner = fmaxf(0.0f, outer - ringW);
    angle = (float)GetTime() * 3.0f;
    aa = 0.75f;   /* ~1px analytical AA */
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float px = (float)x + 0.5f - cx;
            float py = (float)y + 0.5f - cy;
            float d = sqrtf(px * px + py * py);
            float fillA = 1.0f - MenuBarSmoothstep(inner - aa, inner + aa, d);
            float ringA = MenuBarSmoothstep(inner - aa, inner + aa, d)
                        * (1.0f - MenuBarSmoothstep(outer - aa, outer + aa, d));
            float a = fillA + ringA;
            Color out = { 0, 0, 0, 0 };
            if (a > 0.001f) {
                Color fill = MENU_BAR_CURSOR_FILL;
                Color rg = MenuBarRingGrad(atan2f(py, px) + angle);
                float rf = (fill.r * fillA + rg.r * ringA) / a;
                float gf = (fill.g * fillA + rg.g * ringA) / a;
                float bf = (fill.b * fillA + rg.b * ringA) / a;
                if (a > 1.0f) a = 1.0f;
                out = (Color){
                    (unsigned char)(rf + 0.5f),
                    (unsigned char)(gf + 0.5f),
                    (unsigned char)(bf + 0.5f),
                    (unsigned char)(a * 255.0f + 0.5f)
                };
            }
            menuBarCursorPix[y * size + x] = out;
        }
    }
    UpdateTexture(menuBarCursorTex, menuBarCursorPix);
    /* Default shader only: a custom shader on the backbuffer left later
     * textured draws in the same frame (icons, label, HUD) invisible. */
    DrawTexturePro(menuBarCursorTex,
                   (Rectangle){ 0, 0, (float)size, (float)size },
                   (Rectangle){ c.x - (float)size * scale * 0.5f, c.y - (float)size * scale * 0.5f,
                                (float)size * scale, (float)size * scale },
                   (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, alpha));
}

/* Rounded-rect outline around the selected system tile. Same pastel
 * gradient (including the shared 1.15x saturation bump), GetTime()*3
 * spin, and 0.75px analytical AA as the dock cursor. The ring sits
 * just outside the tile with the same shortened gap as before. */
static void MenuSelectRingParams(float size, float *gapT, float *ringT)
{
    /* Old reach was gap 0.015 + ring 0.02 = 0.035 of the tile (13.51px at 386).
     * Shorten both by 27.5% so the outline sits closer to the tile. */
    *gapT = size * 0.015f * 0.725f;
    *ringT = size * 0.02f * 0.725f;
}

static float SdRoundBox(float px, float py, float hx, float hy, float rad)
{
    float qx = fabsf(px) - (hx - rad);
    float qy = fabsf(py) - (hy - rad);
    float mx = (qx > 0.0f) ? qx : 0.0f;
    float my = (qy > 0.0f) ? qy : 0.0f;
    float inside = (qx > qy) ? qx : qy;
    if (inside > 0.0f) inside = 0.0f;
    return sqrtf(mx * mx + my * my) + inside - rad;
}

static Texture2D sysCursorTex;
static Color *sysCursorPix;
static float *sysCursorAng;
static float *sysCursorA;
static int *sysCursorIdx;
static int sysCursorN, sysCursorSize;
static float sysCursorCard, sysCursorRad, sysCursorInner, sysCursorOuter;

static void SysCursorTex_Unload(void)
{
    if (sysCursorTex.id) UnloadTexture(sysCursorTex);
    sysCursorTex = (Texture2D){ 0 };
    if (sysCursorPix) { RL_FREE(sysCursorPix); sysCursorPix = NULL; }
    if (sysCursorAng) { RL_FREE(sysCursorAng); sysCursorAng = NULL; }
    if (sysCursorA) { RL_FREE(sysCursorA); sysCursorA = NULL; }
    if (sysCursorIdx) { RL_FREE(sysCursorIdx); sysCursorIdx = NULL; }
    sysCursorN = sysCursorSize = 0;
}

static bool SysCursorTex_Ensure(float card, float radius, float inner, float outer)
{
    const float aa = 0.75f;
    float reach = fmaxf(outer, 0.0f) + aa + 2.0f;
    int size = (int)ceilf(card + 2.0f * reach);
    int n, x, y;
    float cx, cy, hx, hy;
    Image img;

    if (size < 2) size = 2;
    if (sysCursorTex.id && sysCursorPix && sysCursorSize == size
        && fabsf(sysCursorCard - card) < 0.01f && fabsf(sysCursorRad - radius) < 0.01f
        && fabsf(sysCursorInner - inner) < 0.01f && fabsf(sysCursorOuter - outer) < 0.01f)
        return true;

    SysCursorTex_Unload();
    n = size * size;
    sysCursorPix = (Color *)RL_CALLOC((size_t)n, sizeof(Color));
    sysCursorAng = (float *)RL_CALLOC((size_t)n, sizeof(float));
    sysCursorA = (float *)RL_CALLOC((size_t)n, sizeof(float));
    sysCursorIdx = (int *)RL_CALLOC((size_t)n, sizeof(int));
    if (!sysCursorPix || !sysCursorAng || !sysCursorA || !sysCursorIdx) {
        SysCursorTex_Unload();
        return false;
    }
    cx = (float)size * 0.5f;
    cy = (float)size * 0.5f;
    hx = card * 0.5f;
    hy = card * 0.5f;
    if (radius > hx) radius = hx;
    if (radius < 0.5f) radius = 0.5f;
    sysCursorN = 0;
    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++) {
            int i = y * size + x;
            float px = (float)x + 0.5f - cx;
            float py = (float)y + 0.5f - cy;
            float d = SdRoundBox(px, py, hx, hy, radius);
            float ringA = MenuBarSmoothstep(inner - aa, inner + aa, d)
                        * (1.0f - MenuBarSmoothstep(outer - aa, outer + aa, d));
            if (ringA < 0.001f) continue;
            sysCursorAng[i] = atan2f(py, px);
            sysCursorA[i] = ringA;
            sysCursorIdx[sysCursorN++] = i;
        }
    }
    img = (Image){
        .data = sysCursorPix,
        .width = size,
        .height = size,
        .mipmaps = 1,
        .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8
    };
    sysCursorTex = LoadTextureFromImage(img);
    if (!sysCursorTex.id) {
        SysCursorTex_Unload();
        return false;
    }
    SetTextureFilter(sysCursorTex, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(sysCursorTex, TEXTURE_WRAP_CLAMP);
    sysCursorSize = size;
    sysCursorCard = card;
    sysCursorRad = radius;
    sysCursorInner = inner;
    sysCursorOuter = outer;
    return true;
}

static void DrawMenuSelectRing(Rectangle tile, float radius, float gapT, float ringT, float scale, float alpha)
{
    float inner, outer, ang0, sz, dz;
    int i;

    if (radius <= 0.0f || gapT <= 0.0f || ringT <= 0.0f) return;
    inner = gapT;
    outer = gapT + ringT;
    if (!SysCursorTex_Ensure(tile.width, radius, inner, outer)) return;

    ang0 = (float)GetTime() * 3.0f;
    for (i = 0; i < sysCursorN; i++) {
        int p = sysCursorIdx[i];
        float a = sysCursorA[p];
        Color rg = MenuBarRingGrad(sysCursorAng[p] + ang0);
        if (a > 1.0f) a = 1.0f;
        sysCursorPix[p] = (Color){
            rg.r, rg.g, rg.b,
            (unsigned char)(a * 255.0f + 0.5f)
        };
    }
    UpdateTexture(sysCursorTex, sysCursorPix);
    sz = (float)sysCursorSize;
    dz = sz * scale;   /* the lift / dip scales the baked ring, no re-bake per frame */
    DrawTexturePro(sysCursorTex,
                   (Rectangle){ 0, 0, sz, sz },
                   (Rectangle){ tile.x + (tile.width - dz) * 0.5f,
                                tile.y + (tile.height - dz) * 0.5f, dz, dz },
                   (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, alpha));
}

#endif
