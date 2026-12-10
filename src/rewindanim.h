/* rewindanim.h - the game-rewind screen (Mednafen NES/SNES) against the reference capture
 * (59.7 fps, frames 84..111, 1280x720). Pure C, unit-tested in rewindanim_test.c.
 * Measured on the reference, per frame f:
 *   86-92   rewind pressed: the game shrinks (ease-out, 100% -> 74.9% of its width, top
 *           anchored), a gray panel (66,66,66) rises from the bottom to y=514 (71.4% of the
 *           height) while fading in, the selected thumbnail (160x124, white border, 22 px under
 *           the panel top) fades in with it.
 *   93-97   the first caption ("ZL + ZR  Suspend Menu (Press and hold to rewind)") and the black
 *           bar under the game (36 px = 5%) fade out
 *   97-102  second caption ("ZL + ZR Suspend Menu   B Back   A OK") and the bar fade in; hold
 *   103-111 rewind released: panel, thumbnail and second caption fade out, the game returns to
 *           100% (ease-in); the reference's bar stays gone.
 * NSO shows the caption bar (only with "Show controls in game") when a game starts (first caption,
 * fading in over 6 reference frames, fading out like frames 92-97) and then only while rewinding;
 * the game window is always full size, the bar is drawn over its bottom edge. */
#ifndef NSO_REWINDANIM_H
#define NSO_REWINDANIM_H
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#define REWIND_REF_FPS 59.7f
#define REWIND_F0 86          /* first table frame (idle look) */
#define REWIND_FHOLD 103      /* the hold ends here; released: play on to the end */
#define REWIND_FLAST 111      /* last table frame (idle look again) */
#define REWIND_FSPLIT 97      /* released before this: the enter plays backwards */
#define REWIND_FGAME_FULL 111 /* the game is back at 100%: the real window can show again */
#define REWIND_PANEL_Y 0.7139f   /* panel top / height once risen (514/720) */
#define REWIND_BAR_H 0.05f       /* black bar / height (36/720) */
#define REWIND_START_SEC 5.0f    /* the first caption stays this long after the game starts (not measured: the reference has no start) */
#define REWIND_START_FADE_IN 0.1f /* 6 reference frames (74-80) */
#define REWIND_THUMB_H 124.0f    /* selected thumbnail height at 720p */
#define REWIND_THUMB_DY 22.0f    /* thumbnail top under the panel top at 720p */
#define REWIND_GAP 16.0f         /* gap between thumbnails at 720p */
#define REWIND_PANEL_GRAY 66

typedef struct {
    float scale;        /* game width / its idle width */
    float panelTop;     /* panel top / screen height */
    float panelAlpha;
    float thumbAlpha;   /* selected thumbnail */
    float thumbScale;
    float bar;          /* black bar opacity */
    float cap1, cap2;   /* caption opacities */
} RewindLook;

enum { REWIND_N = REWIND_FLAST - REWIND_F0 + 1 };

static const RewindLook rewind_table[REWIND_N] = {
    /*      scale   top    pA    tA   tS    bar   cap1  cap2 */
    /* 86 */ {1.0000f, 0.889f, 0.00f, 0.00f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 87 */ {0.9817f, 0.850f, 0.32f, 0.00f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 88 */ {0.9360f, 0.797f, 0.41f, 0.25f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 89 */ {0.8766f, 0.769f, 0.51f, 0.45f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 90 */ {0.8126f, 0.742f, 0.65f, 0.75f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 91 */ {0.7669f, 0.721f, 0.85f, 1.00f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 92 */ {0.7486f, 0.7139f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 0.00f},
    /* 93 */ {0.7486f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.90f, 0.98f, 0.00f},
    /* 94 */ {0.7486f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.50f, 0.78f, 0.00f},
    /* 95 */ {0.7486f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.20f, 0.52f, 0.00f},
    /* 96 */ {0.7486f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.05f, 0.30f, 0.00f},
    /* 97 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.00f, 0.00f, 0.46f},
    /* 98 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.00f, 0.00f, 0.51f},
    /* 99 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.15f, 0.00f, 0.66f},
    /*100 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.55f, 0.00f, 0.82f},
    /*101 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 0.88f, 0.00f, 0.95f},
    /*102 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 1.00f, 0.00f, 1.00f},
    /*103 */ {0.7509f, 0.7139f, 1.00f, 1.00f, 1.00f, 1.00f, 0.00f, 1.00f},
    /*104 */ {0.7623f, 0.722f, 0.85f, 1.00f, 1.00f, 1.00f, 0.00f, 1.00f},
    /*105 */ {0.7920f, 0.746f, 0.74f, 0.90f, 0.97f, 0.75f, 0.00f, 0.97f},
    /*106 */ {0.8377f, 0.778f, 0.51f, 0.60f, 0.93f, 0.50f, 0.00f, 0.73f},
    /*107 */ {0.8903f, 0.820f, 0.18f, 0.25f, 0.90f, 0.30f, 0.00f, 0.59f},
    /*108 */ {0.9383f, 0.860f, 0.00f, 0.00f, 0.90f, 0.05f, 0.00f, 0.28f},
    /*109 */ {0.9771f, 0.889f, 0.00f, 0.00f, 0.90f, 0.00f, 0.00f, 0.00f},
    /*110 */ {0.9977f, 0.889f, 0.00f, 0.00f, 0.90f, 0.00f, 0.00f, 0.00f},
    /*111 */ {1.0000f, 0.889f, 0.00f, 0.00f, 0.90f, 0.00f, 0.00f, 0.00f},
};

typedef struct {
    float f;      /* position on the reference timeline */
    int phase;    /* 0 idle, 1 rewinding (enter/hold), 2 released (exit) */
} RewindAnim;

/* Opacity of the start-of-game bar and first caption, t seconds after the game appeared:
 * fades in, holds until REWIND_START_SEC, then fades out like reference frames 92-97. */
static inline float RewindAnim_StartAlpha(float t)
{
    if (t < 0.0f) return 0.0f;
    if (t < REWIND_START_FADE_IN) return t / REWIND_START_FADE_IN;
    if (t < REWIND_START_SEC) return 1.0f;
    float f = 92.0f + (t - REWIND_START_SEC) * REWIND_REF_FPS;
    if (f >= 97.0f) return 0.0f;
    int i = (int)f;
    static const float a[6] = { 1.0f, 0.98f, 0.78f, 0.52f, 0.30f, 0.0f };   /* cap1 at 92..97 */
    float u = f - (float)i;
    return a[i - 92] + (a[i - 91] - a[i - 92]) * u;
}

static inline float rewind_lerp(float a, float b, float t) { return a + (b - a) * t; }

/* The look at timeline position f (linear between the reference's frames). */
static inline RewindLook RewindAnim_LookAt(float f)
{
    if (f <= (float)REWIND_F0) return rewind_table[0];
    if (f >= (float)REWIND_FLAST) return rewind_table[REWIND_N - 1];
    int i = (int)f;
    float t = f - (float)i;
    const RewindLook *a = &rewind_table[i - REWIND_F0], *b = &rewind_table[i + 1 - REWIND_F0];
    RewindLook r = {
        rewind_lerp(a->scale, b->scale, t), rewind_lerp(a->panelTop, b->panelTop, t),
        rewind_lerp(a->panelAlpha, b->panelAlpha, t), rewind_lerp(a->thumbAlpha, b->thumbAlpha, t),
        rewind_lerp(a->thumbScale, b->thumbScale, t), rewind_lerp(a->bar, b->bar, t),
        rewind_lerp(a->cap1, b->cap1, t), rewind_lerp(a->cap2, b->cap2, t),
    };
    return r;
}

static inline RewindLook RewindAnim_Look(const RewindAnim *a) { return RewindAnim_LookAt(a->f); }
static inline bool RewindAnim_Active(const RewindAnim *a) { return a->phase != 0; }
/* The real emulator window is hidden while this is false. */
static inline bool RewindAnim_RealWindowShows(const RewindAnim *a)
{
    return a->phase == 0 || a->f >= (float)REWIND_FGAME_FULL;
}

static inline void RewindAnim_Init(RewindAnim *a) { a->f = (float)REWIND_F0; a->phase = 0; }

/* Advance by dt seconds; rewinding = the rewind key/chord is held. */
static inline void RewindAnim_Step(RewindAnim *a, bool rewinding, float dt)
{
    float adv = dt * REWIND_REF_FPS;
    if (rewinding) {
        if (a->phase == 2) {   /* pressed again while leaving: resume from the matching enter frame */
            RewindLook now = RewindAnim_LookAt(a->f);
            float best = (float)REWIND_F0, bestd = 1e9f;
            for (int k = REWIND_F0 * 10; k <= 920; k++) {
                float d = fabsf(RewindAnim_LookAt((float)k / 10.0f).scale - now.scale);
                if (d < bestd) { bestd = d; best = (float)k / 10.0f; }
            }
            a->f = best;
        }
        a->phase = 1;
        a->f += adv;
        if (a->f > (float)REWIND_FHOLD) a->f = (float)REWIND_FHOLD;
        return;
    }
    if (a->phase == 1) {
        if (a->f >= (float)REWIND_FSPLIT) { a->phase = 2; if (a->f < (float)REWIND_FHOLD) a->f = (float)REWIND_FHOLD; }
        else a->phase = 3;   /* before the second caption: play the enter backwards */
    }
    if (a->phase == 3) {
        a->f -= adv;
        if (a->f <= (float)REWIND_F0) { a->f = (float)REWIND_F0; a->phase = 0; }
    } else if (a->phase == 2) {
        a->f += adv;
        if (a->f >= (float)REWIND_FLAST) { a->f = (float)REWIND_F0; a->phase = 0; }
    }
}

/* Thumbnail strip: the selected (live) frame sits at cx. The thumbnails Mednafen took before it lie to its
 * left in order, one step (width + gap) apart; the ones after it (kept while the game is rewound, until
 * play resumes) lie to its right the same way. RewindStrip_Rank is the signed position: +n = the n-th
 * thumbnail before the frame, -n = the n-th after it, 0 = a slot at the frame itself. `p` is that position
 * as drawn: at rest (frac 1) the n-th past thumbnail is at p = n and the n-th later one at p = -n; `frac`
 * (RewindStrip_Frac, 0..1 over the `stride` frames since the newest thumbnail) moves every thumbnail by
 * frac - 1 towards the past side. RewindStrip_X puts +p to the left of cx, -p to the right. */
#define REWIND_STRIP_SIDE 3      /* thumbnails on each side of the centre: 3 + centre + 3 = 7; they fade out over one more step */
static inline int RewindStrip_Rank(const volatile uint32_t *slots, int n, uint32_t slotFrame, float frame)
{
    int r = 0;
    if (!slotFrame) return 0;
    if ((float)slotFrame < frame) {   /* thumbnails from slotFrame up to (not including) the frame */
        for (int i = 0; i < n; i++)
            if (slots[i] && slots[i] >= slotFrame && (float)slots[i] < frame) r++;
        return r;
    }
    for (int i = 0; i < n; i++)       /* thumbnails after the frame, up to slotFrame */
        if (slots[i] && (float)slots[i] > frame && slots[i] <= slotFrame) r++;
    return -r;
}
/* The drawn position p of a thumbnail whose signed rank is `rank`. */
static inline float RewindStrip_Pos(int rank, float frac)
{
    if (rank > 0) return (float)rank - 1.0f + frac;
    if (rank < 0) return (float)rank + 1.0f - frac;
    return 0.0f;
}
static inline float RewindStrip_Frac(const volatile uint32_t *slots, int n, float frame, int stride)
{
    uint32_t newest = 0;
    for (int i = 0; i < n; i++)
        if (slots[i] && (float)slots[i] < frame && slots[i] > newest) newest = slots[i];
    if (!newest || stride <= 0) return 1.0f;
    float f = (frame - (float)newest) / (float)stride;
    return f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
}
static inline float RewindStrip_X(float cx, float step, float p) { return cx - step * p; }
/* The frames the strip can choose: the thumbnails (slot frames, 0 = empty) before the game's current frame `f` and
 * not older than its history, oldest first (idx: the slot of each), then `f` itself (idx -1). Returns the count;
 * out / idx hold n + 1 entries. */
static inline int RewindStrip_Entries(const volatile uint32_t *slots, int n, uint32_t f, uint32_t history,
                                      uint32_t *out, int *idx)
{
    uint32_t oldest = f > history ? f - history : 0;
    int m = 0;
    for (int i = 0; i < n; i++) {
        uint32_t sf = slots[i];
        if (!sf || sf >= f || sf < oldest) continue;
        int j = m++;
        while (j > 0 && out[j - 1] > sf) { out[j] = out[j - 1]; idx[j] = idx[j - 1]; j--; }
        out[j] = sf;
        idx[j] = i;
    }
    out[m] = f;
    idx[m] = -1;
    return m + 1;
}
/* A tap: the entry one thumbnail back (dir 1) or forward (2) of `sel`; `sel` itself at either end. */
static inline uint32_t RewindStrip_Neighbour(const uint32_t *ent, int n, uint32_t sel, int dir)
{
    int at = n - 1;
    for (int i = 0; i < n; i++) if (ent[i] == sel) at = i;
    int to = at + (dir == 1 ? -1 : dir == 2 ? 1 : 0);
    return to < 0 || to >= n ? ent[at] : ent[to];
}

/* Opacity of a thumbnail |p| steps from the centre, either side: 0 at the centre (the selected frame is
 * there), opaque up to one step, half at the outermost slot (REWIND_STRIP_SIDE) so all of them can be seen,
 * then gone one step further out (where a thumbnail slides in or out). */
static inline float RewindStrip_Alpha(float p)
{
    float d = fabsf(p);
    if (d <= 0.0f || d >= REWIND_STRIP_SIDE + 1.0f) return 0.0f;
    if (d < 1.0f) return 1.0f;
    if (d <= REWIND_STRIP_SIDE) return 1.0f - 0.5f * (d - 1.0f) / (REWIND_STRIP_SIDE - 1.0f);
    return 0.5f * (REWIND_STRIP_SIDE + 1.0f - d);
}

/* A tap's one-thumbnail step: the strip moves one slot like the system row's slot change
 * (SYS_ROW_SCROLL_SEC = 15 frames at 60 fps, cubic ease-in-out), about as long as Mednafen takes to
 * run the 60 frames at fast-forward speed. */
#define REWIND_SNAP_SEC (15.0f / 60.0f)
static inline float RewindStrip_Ease(float u)
{
    if (u <= 0.0f) return 0.0f;
    if (u >= 1.0f) return 1.0f;
    if (u < 0.5f) return 4.0f * u * u * u;
    float t = -2.0f * u + 2.0f;
    return 1.0f - t * t * t * 0.5f;
}
/* The frame the strip is drawn at during a step from `from` to `to`, `t` seconds in. */
static inline float RewindStrip_SnapFrame(int from, int to, float t)
{
    return (float)from + (float)(to - from) * RewindStrip_Ease(t / REWIND_SNAP_SEC);
}

#endif
