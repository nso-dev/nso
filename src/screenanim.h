/* screenanim.h - the open / close motion of the full-screen menus (Controllers, Updates) and the quick
 * fade of their content when it changes: short cubic ease-out, so they feel smooth but never slow, and
 * never hold input (the screen takes or gives back input at once; only the drawing moves). No raylib:
 * unit-tested in update_test.c. */
#ifndef NSO_SCREENANIM_H
#define NSO_SCREENANIM_H

#include <stdbool.h>

#define SCREEN_ANIM_OPEN_SEC  0.14f   /* open / close */
#define SCREEN_ANIM_SWAP_SEC  0.13f   /* a view or a state inside the screen changes */
#define SCREEN_ANIM_SCALE     0.03f   /* grows from 97 % */
#define SCREEN_ANIM_RISE      14.0f   /* rises this many px (at 1080p) */

typedef struct { float t; bool open; } ScreenAnim;   /* t: 0 closed .. 1 open */

static inline float Anim_Clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

static inline float Anim_EaseOutCubic(float x)
{
    float u = 1.0f - Anim_Clamp01(x);
    return 1.0f - u * u * u;
}

/* One frame towards open / closed. */
static inline void ScreenAnim_Step(ScreenAnim *a, float dt, float dur)
{
    if (dur <= 0.0f) { a->t = a->open ? 1.0f : 0.0f; return; }
    a->t = Anim_Clamp01(a->t + (a->open ? dt : -dt) / dur);
}

/* How much of the screen shows (0..1): eased out both ways, so a close starts at once too. */
static inline float ScreenAnim_Visible(const ScreenAnim *a)
{
    return a->open ? Anim_EaseOutCubic(a->t) : 1.0f - Anim_EaseOutCubic(1.0f - a->t);
}

static inline bool ScreenAnim_Drawn(const ScreenAnim *a) { return a->open || a->t > 0.0f; }

#endif /* NSO_SCREENANIM_H */
