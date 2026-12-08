/* gridlayout.h - per-system games-grid slots, 10% size limit, and row packing.
 * Pure C, no raylib: unit-tested in gridlayout_test.c. */
#ifndef NSO_GRIDLAYOUT_H
#define NSO_GRIDLAYOUT_H

#include <math.h>
#include <string.h>

#ifndef GRID_PACK_MAX
#ifdef MAX_GAMES
#define GRID_PACK_MAX MAX_GAMES
#else
#define GRID_PACK_MAX 4096
#endif
#endif

#define GRID_FLEX 0.10f
#define GRID_GAP 1.0f
#define GRID_VISIBLE_ROWS 3.1f

typedef struct {
    const char *id;
    float baseW;
    float baseH;
    int mix; /* 1: SNES — wide base, tall is the same slot flipped */
} GridSysBase;

typedef struct {
    float x, y, w, h;   /* exact-aspect slot, screen pixels */
    float fullW, fullH; /* same as w/h: the image fills the slot */
    float fullScale;    /* always 1: slot shape matches the cover */
    int row;
} GridLaidItem;

/* Typical US cover size for this system. mix is only set for SNES. */
static const GridSysBase kGridSysBase[] = {
    { "nes",       512.0f, 731.0f, 0 }, /* tall only */
    { "snes",      512.0f, 364.0f, 1 }, /* wide / flipped tall */
    { "n64",       512.0f, 374.0f, 0 }, /* wide only */
    { "gamecube",  466.0f, 672.0f, 0 }, /* tall only */
    { "megadrive", 479.0f, 680.0f, 0 }, /* tall only */
};

static const GridSysBase kGridSysBaseFallback = { "", 512.0f, 364.0f, 0 };

static const GridSysBase *Grid_Lookup(const char *id)
{
    if (id) {
        for (int i = 0; i < (int)(sizeof(kGridSysBase) / sizeof(kGridSysBase[0])); i++) {
            if (strcmp(kGridSysBase[i].id, id) == 0) return &kGridSysBase[i];
        }
    }
    return &kGridSysBaseFallback;
}

/* Base slot in the system's typical orientation. SNES (mix) uses the flipped
 * slot when the cover is tall; NES / GameCube / Mega Drive stay tall, N64 stays
 * wide, even if a particular cover's aspect is the other way. */
static void __attribute__((unused)) Grid_SlotBase(const GridSysBase *b, float aspect, float *bw, float *bh)
{
    if (!b) b = &kGridSysBaseFallback;
    if (b->mix) {
        if (aspect >= 1.0f) {
            *bw = b->baseW;
            *bh = b->baseH;
        } else {
            *bw = b->baseH;
            *bh = b->baseW;
        }
    } else {
        *bw = b->baseW;
        *bh = b->baseH;
    }
}

/* Fit (w/h) = aspect inside a cell, no crop or stretch. */
static void __attribute__((unused)) Grid_FitAspect(float cellW, float cellH, float aspect,
                           float *outW, float *outH)
{
    if (aspect <= 0.0f) aspect = 4.0f / 3.0f;
    if (cellW <= 0.0f) cellW = 1.0f;
    if (cellH <= 0.0f) cellH = 1.0f;
    if (cellW / cellH > aspect) {
        *outH = cellH;
        *outW = cellH * aspect;
    } else {
        *outW = cellW;
        *outH = cellW / aspect;
    }
}

/* Slot is always the cover's aspect (the image fills it). Size, not shape,
 * is limited to the base ± GRID_FLEX: lock height to the base, then scale
 * uniformly so no side exceeds +10% and the slot is not under -10% on both
 * sides when that would still fit. Returns 1 (always exact aspect). */
static int __attribute__((unused)) Grid_FlexSlot(float bw, float bh, float aspect, float *sw, float *sh)
{
    if (bw < 1.0f) bw = 1.0f;
    if (bh < 1.0f) bh = 1.0f;
    if (aspect <= 0.0f) aspect = bw / bh;
    float w = aspect * bh, h = bh;
    float maxRel = fmaxf(w / bw, h / bh);
    float minRel = fminf(w / bw, h / bh);
    float s = 1.0f;
    if (maxRel > 1.0f + GRID_FLEX) {
        s = (1.0f + GRID_FLEX) / maxRel;
    } else if (minRel < 1.0f - GRID_FLEX) {
        s = (1.0f - GRID_FLEX) / minRel;
        if (s * maxRel > 1.0f + GRID_FLEX) {
            s = (1.0f + GRID_FLEX) / maxRel;
        }
    }
    *sw = w * s;
    *sh = h * s;
    return 1;
}

/* Pack covers into rows of a common height so every slot is cover-shaped
 * (the image fills it) and full rows fill contentW exactly (1px gaps between
 * covers and on both sides). S0 / H0 is chosen so ~visibleRows standard-height
 * slots fill the screen. A short last row stays at H0 so leftover games are
 * not stretched huge. */
static void Grid_Pack(const char *sysId,
                      int screenW, int screenH,
                      int originX, int contentW,
                      const float *aspects, int count,
                      float gap, float visibleRows,
                      GridLaidItem *out, int cap,
                      float *totalH, int *rowCount)
{
    (void)screenW;
    if (count > cap) count = cap;
    if (count > GRID_PACK_MAX) count = GRID_PACK_MAX;
    if (totalH) *totalH = 0.0f;
    if (rowCount) *rowCount = 0;
    if (!out || !aspects || count <= 0) return;
    if (contentW < 1) contentW = 1;
    if (screenH < 1) screenH = 1;
    if (gap < 0.0f) gap = 0.0f;
    if (visibleRows < 1.0f) visibleRows = 1.0f;

    const GridSysBase *sys = Grid_Lookup(sysId);
    float a[GRID_PACK_MAX];
    float fallbackA = sys->baseW / sys->baseH;
    if (fallbackA <= 0.0f) fallbackA = 4.0f / 3.0f;
    for (int i = 0; i < count; i++) {
        a[i] = aspects[i] > 0.0f ? aspects[i] : fallbackA;
    }

    float innerH = (float)screenH - (visibleRows - 1.0f) * gap;
    if (innerH < 1.0f) innerH = 1.0f;
    float H0 = innerH / visibleRows;
    if (H0 <= 0.0f) H0 = 1.0f;

    /* Narrowest slot we still count as "room for one more" when deciding
     * whether a last row is short or already full. */
    float minAspect = (sys->baseW / sys->baseH) * (1.0f - GRID_FLEX);
    if (sys->mix) {
        float tallA = (sys->baseH / sys->baseW) * (1.0f - GRID_FLEX);
        if (tallA < minAspect) minAspect = tallA;
    }
    if (minAspect < 0.05f) minAspect = 0.05f;

    float y = 0.0f;
    int i = 0;
    int row = 0;
    while (i < count) {
        int k = 1;
        float sumA = a[i];
        while (i + k < count) {
            float next = sumA + a[i + k];
            if (next * H0 + (float)(k + 2) * gap > (float)contentW + 0.01f) break;
            sumA = next;
            k++;
        }
        int moreRemain = (i + k < count);
        float canMore = (sumA + minAspect) * H0 + (float)(k + 2) * gap;
        int fillWidth = moreRemain || (canMore > (float)contentW + 0.01f);
        float inner = (float)contentW - gap * (float)(k + 1);
        if (inner < 1.0f) inner = 1.0f;
        float H = H0;
        if (fillWidth || sumA * H0 + (float)(k + 1) * gap > (float)contentW) {
            H = inner / sumA;
        }
        if (H <= 0.0f) H = H0;

        float x = (float)originX + gap;
        for (int j = 0; j < k; j++) {
            int n = i + j;
            float w = a[n] * H, h = H;
            out[n].x = x;
            out[n].y = y;
            out[n].w = w;
            out[n].h = h;
            out[n].fullW = w;
            out[n].fullH = h;
            out[n].fullScale = 1.0f;
            out[n].row = row;
            x += w + gap;
        }
        i += k;
        y += H;
        row++;
        if (i < count) y += gap;
    }
    if (totalH) *totalH = y;
    if (rowCount) *rowCount = row;
}

#endif /* NSO_GRIDLAYOUT_H */
