/* notify.h - NSO's floating notification (the Switch 2's): a dark rounded box with a thin light
 * border, a small square image on the left and up to two lines of white text. It slides in at the
 * top left while it fades in, stays NOTIFY_HOLD_SEC, then slides and fades out. Notifications queue
 * and show one at a time. Drawn over everything (main loop, after the screen). Part of main.c's
 * single translation unit: main.c includes it at this point of the file, after everything it uses. */
#ifndef NSO_NOTIFY_H
#define NSO_NOTIFY_H

#define NOTIFY_MAX 4
#define NOTIFY_IN_SEC 0.30f
#define NOTIFY_HOLD_SEC 3.0f
#define NOTIFY_OUT_SEC 0.25f

typedef struct {
    char text[192];
    Texture2D img;   /* id 0: no image */
    bool own;        /* the notification unloads img when it is gone */
} NotifyItem;

static struct {
    NotifyItem q[NOTIFY_MAX];
    int n;
    float t;         /* seconds the first one has been shown */
} notify;

static const Color NOTIFY_FILL = { 22, 22, 22, 255 };
static const Color NOTIFY_EDGE = { 120, 120, 120, 255 };

/* Queues text with img (own: unloaded once shown); with a full queue the new one is dropped. */
static void Notify_Show(const char *text, Texture2D img, bool own)
{
    if (!text || !text[0] || notify.n == NOTIFY_MAX) {
        if (own && img.id) UnloadTexture(img);
        return;
    }
    NotifyItem *it = &notify.q[notify.n++];
    snprintf(it->text, sizeof(it->text), "%s", text);
    it->img = img;
    it->own = own;
    if (notify.n == 1) notify.t = 0.0f;
}

static void Notify_Pop(void)
{
    if (notify.n == 0) return;
    if (notify.q[0].own && notify.q[0].img.id) UnloadTexture(notify.q[0].img);
    memmove(&notify.q[0], &notify.q[1], sizeof(notify.q[0]) * (size_t)(notify.n - 1));
    notify.n--;
    notify.t = 0.0f;
}

/* text in at most two lines of maxW: whole words, the second line cut with "..." if it runs over. */
static int Notify_Wrap(Font f, const char *text, float fs, float maxW, char lines[2][192])
{
    int n = 0;
    const char *p = text;
    while (*p && n < 2) {
        size_t best = 0, len = strlen(p);
        for (size_t i = 1; i <= len; i++) {
            if (i < len && p[i] != ' ') continue;
            char probe[192];
            snprintf(probe, sizeof(probe), "%.*s", (int)i, p);
            if (best && MeasureTextEx(f, probe, fs, 0.0f).x > maxW) break;
            best = i;
        }
        if (n == 1 && best < len) {   /* the last line: cut and end with "..." */
            size_t cut = len;
            char probe[192];
            do snprintf(probe, sizeof(probe), "%.*s...", (int)cut, p);
            while (cut > 0 && MeasureTextEx(f, probe, fs, 0.0f).x > maxW && cut--);
            snprintf(lines[n++], 192, "%s", probe);
            break;
        }
        snprintf(lines[n++], 192, "%.*s", (int)best, p);
        p += best;
        while (*p == ' ') p++;
    }
    return n;
}

static void Notify_Draw(void)
{
    if (notify.n == 0) return;
    notify.t += GetFrameTime();
    if (notify.t >= NOTIFY_IN_SEC + NOTIFY_HOLD_SEC + NOTIFY_OUT_SEC) { Notify_Pop(); return; }
    const NotifyItem *it = &notify.q[0];
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight(), k = StatusHudK(sw, sh);
    float a = notify.t < NOTIFY_IN_SEC ? Anim_EaseOutCubic(notify.t / NOTIFY_IN_SEC)
            : notify.t > NOTIFY_IN_SEC + NOTIFY_HOLD_SEC
            ? 1.0f - Anim_EaseOutCubic((notify.t - NOTIFY_IN_SEC - NOTIFY_HOLD_SEC) / NOTIFY_OUT_SEC) : 1.0f;
    Font f = slotFont.texture.id ? slotFont : GetFontDefault();
    float fs = 38.0f * k, lh = fs * 1.22f, pad = 22.0f * k, img = it->img.id ? 84.0f * k : 0.0f;
    float gap = it->img.id ? 22.0f * k : 0.0f;
    char lines[2][192];
    int n = Notify_Wrap(f, it->text, fs, 620.0f * k, lines);
    float tw = 0.0f;
    for (int i = 0; i < n; i++) tw = fmaxf(tw, MeasureTextEx(f, lines[i], fs, 0.0f).x);
    float h = pad * 2.0f + fmaxf(img, lh * (float)n), w = pad * 2.0f + img + gap + tw;
    Rectangle box = { 40.0f * k - (1.0f - a) * 48.0f * k, 36.0f * k, w, h };
    float round = fminf(1.0f, 28.0f * k / (h * 0.5f));

    DrawRectangleRounded(box, round, 16, Fade(NOTIFY_FILL, a));
    DrawRectangleRoundedLinesEx(box, round, 16, fmaxf(1.0f, 2.0f * k), Fade(NOTIFY_EDGE, a));
    if (it->img.id) {   /* the image, cropped to a square */
        float iw = (float)it->img.width, ih = (float)it->img.height, side = fminf(iw, ih);
        Rectangle src = { (iw - side) * 0.5f, (ih - side) * 0.5f, side, side };
        Rectangle dst = { box.x + pad, box.y + (h - img) * 0.5f, img, img };
        DrawTexturePro(it->img, src, dst, (Vector2){ 0 }, 0.0f, Fade(WHITE, a));
    }
    float ty = box.y + (h - lh * (float)n) * 0.5f;
    for (int i = 0; i < n; i++)
        DrawTextEx(f, lines[i], (Vector2){ box.x + pad + img + gap, ty + lh * (float)i + (lh - fs) * 0.5f },
                   fs, 0.0f, Fade(WHITE, a));
}

#endif
