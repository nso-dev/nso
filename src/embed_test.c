/* embed_test.c - embed.h's pure helpers: picture placement, frame pacing, menu easing. */
#include "embed.h"

#define NES_FPS (1789773.0 / 29780.5)
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const uint8_t fakePixels[4] = { 1, 2, 3, 4 };
static NsomodFrameV2 FakeFrameV2(const NsomodInput *p) { (void)p; return (NsomodFrameV2){ fakePixels, 640, 480 }; }
static NsomodFrame FakeFrameV3(const NsomodInput *p) { (void)p; return (NsomodFrame){ fakePixels, 1920, 1080, 16, 9 }; }
static float FakeGameFps(void) { return 59.6f; }

/* API v3 fake module exports: the raylib it was built against, and a frame-time recorder. */
static const char *FakeRaylibSame(void) { return RAYLIB_VERSION; }
static const char *FakeRaylibOther(void) { return "0.0-other"; }
static const char *FakeRaylibNull(void) { return NULL; }
static double fakeDtSum, fakeDtLast;
static int fakeDtCalls;
static void FakeLusSize(unsigned int *w, unsigned int *h) { *w = 1440; *h = 1080; }
static void FakeLusZero(unsigned int *w, unsigned int *h) { *w = *h = 0; }
static void FakeFrameDt(double s) { fakeDtSum += s; fakeDtLast = s; fakeDtCalls++; }

/* NSO's run loop as embed.h runs it, without the GL parts: one tick of `loopDt` seconds at game rate
 * `fps` and loop rate `loopFps`; nsomod_frame_dt before every frame(). Returns frames run. */
static int FakeTick(double *acc, double *pend, double loopDt, double fps, int loopFps, int ffMul, nsomod_frame_dt_fn dtFn)
{
    int n = Embed_PaceFramesMax(acc, loopDt, fps, Embed_PaceMax(fps, loopFps));
    double step = Embed_FrameDt(pend, loopDt, n);
    n *= ffMul;
    for (int i = 0; i < n; i++) dtFn(step);
    return n;
}

static bool RectIs(Rectangle r, float x, float y, float w, float h)
{
    return r.x == x && r.y == y && r.width == w && r.height == h;
}

int main(void)
{
    /* 1920x1080: Pixel Perfect = 4x (1024x960), 4:3 and CRT = 1440x1080. */
    CHECK(RectIs(Embed_DestRect(EMBED_SCREEN_PIXEL, 1920, 1080, 256, 240), 448, 60, 1024, 960));
    CHECK(RectIs(Embed_DestRect(EMBED_SCREEN_43, 1920, 1080, 256, 240), 240, 0, 1440, 1080));
    CHECK(RectIs(Embed_DestRect(EMBED_SCREEN_CRT, 1920, 1080, 256, 240), 240, 0, 1440, 1080));
    /* Narrow / tiny windows still fit and never scale below 1x. */
    CHECK(RectIs(Embed_DestRect(EMBED_SCREEN_43, 800, 1080, 256, 240), 0, 240, 800, 600));
    CHECK(RectIs(Embed_DestRect(EMBED_SCREEN_PIXEL, 100, 100, 256, 240), -78, -70, 256, 240));
    /* SNES 256x224: 4x in Pixel Perfect, same 4:3 frame otherwise */
    CHECK(RectIs(Embed_DestRect(EMBED_SCREEN_PIXEL, 1920, 1080, 256, 224), 448, 92, 1024, 896));
    CHECK(RectIs(Embed_DestRect(EMBED_SCREEN_43, 1920, 1080, 256, 224), 240, 0, 1440, 1080));

    /* NES/SNES Fit: Pixel Perfect matches the integer path; off keeps aspect at a non-integer scale. */
    CHECK(RectIs(Embed_DestRectFit(true, 1920, 1080, 256, 240), 448, 60, 1024, 960));
    CHECK(RectIs(Embed_DestRectFit(false, 1920, 1080, 256, 240), 384, 0, 1152, 1080));
    CHECK(RectIs(Embed_DestRectFit(false, 800, 1080, 256, 240), 0, 165, 800, 750));
    CHECK(RectIs(Embed_DestRectFit(false, 100, 100, 256, 240), -78, -70, 256, 240));
    CHECK(RectIs(Embed_DestRectFit(true, 1920, 1080, 256, 224), 448, 92, 1024, 896));
    CHECK(RectIs(Embed_DestRectFit(false, 1920, 1080, 256, 224), 343, 0, 1234, 1080));
    CHECK(RectIs(Embed_DestForScreen((EmbedScreen){ false, true, true, false, 0 }, 1920, 1080, 256, 240), 240, 0, 1440, 1080));
    CHECK(RectIs(Embed_DestForScreen((EmbedScreen){ true, true, false, false, 0 }, 1920, 1080, 256, 240), 448, 60, 1024, 960));
    /* NES Integer Scaling: Original / 2x / 4x centred; 4x clamps to the largest whole scale that fits. */
    CHECK(RectIs(Embed_DestRectScale(1, 1920, 1080, 256, 240), 832, 420, 256, 240));
    CHECK(RectIs(Embed_DestRectScale(2, 1920, 1080, 256, 240), 704, 300, 512, 480));
    CHECK(RectIs(Embed_DestRectScale(4, 1920, 1080, 256, 240), 448, 60, 1024, 960));
    CHECK(RectIs(Embed_DestRectScale(4, 1366, 768, 256, 240), 299, 24, 768, 720));
    CHECK(RectIs(Embed_DestRectScale(2, 200, 200, 256, 240), -28, -20, 256, 240));   /* never below 1x */
    CHECK(RectIs(Embed_DestForScreen((EmbedScreen){ false, true, false, false, 2 }, 1920, 1080, 256, 240), 704, 300, 512, 480));
    CHECK(RectIs(Embed_DestForScreen((EmbedScreen){ false, true, true, false, 1 }, 1920, 1080, 256, 240), 832, 420, 256, 240));

    /* PC ports (docs/PORT_CONTRACT.md). Args: window, frame, native frame, reported aspect.
     * Native 4:3 N64 320x240: the largest whole-number scale, 4x = 1280x960 centred in 1080p. */
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 320, 240, 320, 240, 0, 0), 320, 60, 1280, 960));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 320, 240, 320, 240, 4, 3), 320, 60, 1280, 960));
    /* internal resolution (bigger frame, same aspect) never changes the displayed size */
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 640, 480, 320, 240, 0, 0), 320, 60, 1280, 960));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 1280, 960, 320, 240, 4, 3), 320, 60, 1280, 960));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 2560, 1920, 320, 240, 0, 0), 320, 60, 1280, 960));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 3840, 2880, 320, 240, 4, 3), 320, 60, 1280, 960));
    /* a module that still declares 640x480 as its native frame (2x): same picture in 1080p */
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 640, 480, 640, 480, 0, 0), 320, 60, 1280, 960));
    /* other windows: whole-number steps follow the window, not a fixed size */
    CHECK(RectIs(Embed_DestRectWindow(2560, 1440, 320, 240, 320, 240, 0, 0), 320, 0, 1920, 1440));
    CHECK(RectIs(Embed_DestRectWindow(1366, 768, 320, 240, 320, 240, 0, 0), 203, 24, 960, 720));
    CHECK(RectIs(Embed_DestRectWindow(3840, 2160, 320, 240, 320, 240, 0, 0), 480, 0, 2880, 2160));
    /* below 1x it scales down to fit instead of overflowing */
    CHECK(RectIs(Embed_DestRectWindow(300, 200, 320, 240, 320, 240, 0, 0), 17, 0, 266, 200));
    /* widescreen: a frame at the window's aspect fills it edge to edge, whatever its size */
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 1920, 1080, 320, 240, 0, 0), 0, 0, 1920, 1080));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 1920, 1080, 320, 240, 16, 9), 0, 0, 1920, 1080));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 1280, 720, 320, 240, 0, 0), 0, 0, 1920, 1080));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 960, 540, 320, 240, 16, 9), 0, 0, 1920, 1080));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 3840, 2160, 320, 240, 0, 0), 0, 0, 1920, 1080));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 640, 480, 320, 240, 16, 9), 0, 0, 1920, 1080));   /* reported aspect wins */
    CHECK(RectIs(Embed_DestRectWindow(1366, 768, 1366, 768, 320, 240, 0, 0), 0, 0, 1366, 768));
    CHECK(RectIs(Embed_DestRectWindow(2560, 1080, 2560, 1080, 320, 240, 0, 0), 0, 0, 2560, 1080));   /* a 21:9-ish window */
    /* between 4:3 and the window (16:10): full height, bars at the sides; wider than the window: full width */
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 1728, 1080, 320, 240, 16, 10), 96, 0, 1728, 1080));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 2520, 1080, 320, 240, 0, 0), 0, 129, 1920, 822));
    CHECK(RectIs(Embed_DestRectWindow(2560, 1080, 1920, 1080, 320, 240, 16, 9), 320, 0, 1920, 1080));
    CHECK(RectIs(Embed_DestRectWindow(1920, 1080, 0, 0, 320, 240, 0, 0), 0, 0, 0, 0));
    {   /* a version 2 module (frame without aspect) and a version 3 one are both called right */
        NsomodApi v2 = { .version = 2, .fb_w = 640, .fb_h = 480,
                         .frame = (NsomodFrame (*)(const NsomodInput *))(void (*)(void))FakeFrameV2 };
        NsomodApi v3 = { .version = 3, .fb_w = 320, .fb_h = 240, .frame = FakeFrameV3 };
        NsomodInput none = { 0 };
        NsomodFrame a = Embed_CallFrameApi(&v2, &none), b = Embed_CallFrameApi(&v3, &none);
        CHECK(a.rgb24 == fakePixels && a.width == 640 && a.height == 480 && a.aspect_x == 0 && a.aspect_y == 0);
        CHECK(b.rgb24 == fakePixels && b.width == 1920 && b.height == 1080 && b.aspect_x == 16 && b.aspect_y == 9);
    }

    /* 60 FPS ticks give ~60.0988 game frames per second, never more than 2
     * per tick, and a stall is dropped instead of fast-forwarded. */
    double acc = 0.0;
    int frames = 0;
    for (int i = 0; i < 600; i++) {
        int n = Embed_PaceFrames(&acc, 1.0 / 60.0, NES_FPS);
        CHECK(n >= 0 && n <= 2);
        frames += n;
    }
    CHECK(frames >= 600 && frames <= 602);
    acc = 0.0;
    CHECK(Embed_PaceFrames(&acc, 5.0, NES_FPS) == 2);
    CHECK(acc < 1.0 / NES_FPS);
    acc = 0.0;
    CHECK(Embed_PaceFrames(&acc, 0.001, NES_FPS) == 0);

    /* flip_y: true = bottom-up GL rows (a RenderTexture) -> negative source height on a top-left
     * canvas; false = top-down (a regular Texture2D) -> positive. The GPU copy uses this; the
     * host RenderTexture is then presented with flip_y true. */
    CHECK(RectIs(Embed_TextureSrc(320, 240, false), 0, 0, 320, 240));
    CHECK(RectIs(Embed_TextureSrc(320, 240, true), 0, 0, 320, -240));
    CHECK(RectIs(Embed_TextureSrc(1920, 1080, false), 0, 0, 1920, 1080));
    CHECK(RectIs(Embed_TextureSrc(1920, 1080, true), 0, 0, 1920, -1080));
    CHECK(Embed_TextureSrc(64, 32, true).height == -Embed_TextureSrc(64, 32, false).height);

    /* nsomod_game_fps: a fake module that exports it, and one that does not. */
    CHECK(Embed_GameFpsOn(FakeGameFps, 1) && !Embed_GameFpsOn(FakeGameFps, 0));
    CHECK(!Embed_GameFpsOn(NULL, 1) && !Embed_GameFpsOn(NULL, 0));   /* missing export: nothing is drawn */
    CHECK(Embed_GameFpsCount(59.4f) == 59 && Embed_GameFpsCount(59.5f) == 60);
    CHECK(Embed_GameFpsCount(0.0f) == 0 && Embed_GameFpsCount(-3.0f) == 0);
    CHECK(Embed_GameFpsCount(FakeGameFps()) == 60);
    {
        Rectangle d = { 320, 60, 1280, 960 }, b = Embed_GameFpsBox(d, 80, 40);
        CHECK(RectIs(b, 320 + 1280 - 80 - 14, 60 + 14, 80, 40));   /* top-right of the picture, pad = 0.35*h */
        Rectangle d2 = { 0, 0, 640, 480 }, b2 = Embed_GameFpsBox(d2, 40, 20);
        CHECK(RectIs(b2, 640 - 40 - 7, 7, 40, 20));   /* scales with the dest, not a 1080p pixel */
    }

    /* API v3 frames per tick: 2 while the game is no faster than the loop; above it, every frame */
    CHECK(Embed_PaceMax(60.0, 60) == 2 && Embed_PaceMax(NES_FPS, 60) == 2 && Embed_PaceMax(30.0, 60) == 2);
    CHECK(Embed_PaceMax(120.0, 60) == 3 && Embed_PaceMax(240.0, 60) == 5 && Embed_PaceMax(360.0, 144) == 4);
    CHECK(Embed_PaceMax(120.0, 0) == 2 && Embed_PaceMax(1e6, 60) == 16);
    acc = 0.0;
    CHECK(Embed_PaceFramesMax(&acc, 1.0 / 60.0, 240.0, 5) == 4);
    acc = 0.0;
    CHECK(Embed_PaceFramesMax(&acc, 5.0, 240.0, 5) == 5 && acc == 0.0);   /* a stall is dropped */

    /* nsomod_raylib_version: missing = not checked; same string = ok; another or NULL = refused */
    CHECK(Embed_RaylibVersionOk(NULL));
    CHECK(Embed_RaylibVersionOk(FakeRaylibSame));
    CHECK(!Embed_RaylibVersionOk(FakeRaylibOther));
    CHECK(!Embed_RaylibVersionOk(FakeRaylibNull));

    /* nsomod_frame_dt with a fake module: the game's logic gets the real time, at any rate */
    {
        double pend = 0.0;
        acc = 0.0; fakeDtSum = 0.0; fakeDtCalls = 0;   /* 60 fps game, 60 Hz loop: 1/60 per frame */
        for (int t = 0; t < 600; t++) FakeTick(&acc, &pend, 1.0 / 60.0, 60.0, 60, 1, FakeFrameDt);
        CHECK(fakeDtCalls >= 599 && fakeDtCalls <= 601 && fabs(fakeDtSum - 10.0) < 1e-6);
        CHECK(fabs(fakeDtLast - 1.0 / 60.0) < 1e-9);
        acc = pend = 0.0; fakeDtSum = 0.0; fakeDtCalls = 0;   /* 30 fps game: a frame every other tick, 1/30 */
        for (int t = 0; t < 600; t++) FakeTick(&acc, &pend, 1.0 / 60.0, 30.0, 60, 1, FakeFrameDt);
        CHECK(fakeDtCalls >= 299 && fakeDtCalls <= 301 && fabs(fakeDtSum - 10.0) < 1.0 / 30.0 + 1e-6);
        CHECK(fabs(fakeDtLast - 1.0 / 30.0) < 1e-9);
        acc = pend = 0.0; fakeDtSum = 0.0; fakeDtCalls = 0;   /* 240 fps game on a 60 Hz display: 4 per tick */
        for (int t = 0; t < 600; t++) CHECK(FakeTick(&acc, &pend, 1.0 / 60.0, 240.0, 60, 1, FakeFrameDt) >= 3);
        CHECK(fakeDtCalls >= 2399 && fakeDtCalls <= 2401 && fabs(fakeDtSum - 10.0) < 1e-6);
        CHECK(fabs(fakeDtLast - 1.0 / 240.0) < 1e-9);
        acc = pend = 0.0; fakeDtSum = 0.0; fakeDtCalls = 0;   /* 120 fps game, 120 Hz loop: 1 per tick */
        for (int t = 0; t < 1200; t++) FakeTick(&acc, &pend, 1.0 / 120.0, 120.0, 120, 1, FakeFrameDt);
        CHECK(fakeDtCalls >= 1199 && fakeDtCalls <= 1201 && fabs(fakeDtSum - 10.0) < 1e-6);
        acc = pend = 0.0; fakeDtSum = 0.0; fakeDtCalls = 0;   /* fast forward: more frames, the same step */
        for (int t = 0; t < 60; t++) FakeTick(&acc, &pend, 1.0 / 60.0, 60.0, 60, 4, FakeFrameDt);
        CHECK(fakeDtCalls >= 59 * 4 && fabs(fakeDtLast - 1.0 / 60.0) < 1e-9);
        acc = pend = 0.0;   /* a long stall gives at most 0.1 s */
        CHECK(Embed_FrameDt(&pend, 5.0, 2) == 0.05 && pend == 0.0);
        CHECK(Embed_FrameDt(&pend, 0.004, 0) == 0.0 && Embed_FrameDt(&pend, 0.004, 1) == 0.008);
        CHECK(Embed_FrameDt(&pend, 0.5, 0) == 0.0 && pend == 0.1);   /* idle ticks keep at most 0.1 s too */
    }

    if (fails) return 1;
    /* menu ease: 0 -> 1, monotonic, clamped, ease-out (ahead of linear) */
    CHECK(Embed_MenuEase(0.0f) == 0.0f && Embed_MenuEase(1.0f) == 1.0f);
    CHECK(Embed_MenuEase(-1.0f) == 0.0f && Embed_MenuEase(2.0f) == 1.0f);
    CHECK(Embed_MenuEase(0.5f) > 0.5f && Embed_MenuEase(0.5f) < Embed_MenuEase(0.6f));
    CHECK(Embed_BackEase(0.0f) == 0.0f && Embed_BackEase(1.0f) == 1.0f);
    CHECK(Embed_BackEase(0.2f) > 0.5f && Embed_BackEase(0.2f) < Embed_BackEase(0.3f));
    {   /* zoom: card at 0, game rect at 1, halfway between */
        Rectangle c = { 100, 50, 200, 300 }, g = { 240, 0, 1440, 1080 };
        CHECK(RectIs(Embed_ZoomRect(c, g, 0.0f), 100, 50, 200, 300));
        CHECK(RectIs(Embed_ZoomRect(c, g, 1.0f), 240, 0, 1440, 1080));
        CHECK(RectIs(Embed_ZoomRect(c, g, 0.5f), 170, 25, 820, 690));
    }
    CHECK(Embed_LoadBlack(EMBED_LOAD_SEC) == 1.0f && Embed_LoadBlack(0.0f) == 0.0f);
    CHECK(Embed_LoadBlack(0.001f) == 1.0f && Embed_LoadBlack(EMBED_LOAD_SEC * 0.5f) == 1.0f);   /* hard cut: no fade either way */
    CHECK(EMBED_LOAD_SEC > 0.45f && EMBED_LOAD_SEC < 0.6f);
    {   /* data source: the config value wins, else the card's default, else none (a ROM key) */
        CHECK(strcmp(Embed_DataSource("repos/x", "saves/y"), "repos/x") == 0);
        CHECK(strcmp(Embed_DataSource("", "saves/y"), "saves/y") == 0);
        CHECK(strcmp(Embed_DataSource(NULL, "saves/y"), "saves/y") == 0);
        CHECK(Embed_DataSource("", NULL) == NULL && Embed_DataSource(NULL, "") == NULL);
    }
    {   /* NsoLusEmbedHost's answer: the module's own size, else the NSO window, else none */
        int w = -1, h = -1;
        CHECK(Embed_LusHostSize(FakeLusSize, 1920, 1080, &w, &h) && w == 1440 && h == 1080);
        CHECK(Embed_LusHostSize(NULL, 1920, 1080, &w, &h) && w == 1920 && h == 1080);
        CHECK(Embed_LusHostSize(FakeLusZero, 800, 600, &w, &h) && w == 800 && h == 600);
        w = h = -1;
        CHECK(!Embed_LusHostSize(NULL, 0, 0, &w, &h) && w == -1 && h == -1);
        CHECK(Embed_LusHostSize(FakeLusSize, 0, 0, NULL, NULL));
    }
    {   /* Suspend Menu -> Rewind: top level only */
        CHECK(Embed_RewindHandoffOk(true, false, false, false, false, false));
        CHECK(!Embed_RewindHandoffOk(false, false, false, false, false, false));   /* menu not open */
        CHECK(!Embed_RewindHandoffOk(true, true, false, false, false, false));     /* save slots */
        CHECK(!Embed_RewindHandoffOk(true, false, true, false, false, false));     /* CRT Effect / port settings */
        CHECK(!Embed_RewindHandoffOk(true, false, false, true, false, false));     /* closing / quitting */
        CHECK(!Embed_RewindHandoffOk(true, false, false, false, true, false));     /* a slot was chosen */
        CHECK(!Embed_RewindHandoffOk(true, false, false, false, false, true));     /* loading */
    }
    {   /* Mednafen's scanlines (90%): at 4x the lower two of every four rows; none at 1x */
        CHECK(Embed_ScanlineAlpha() == 229);   /* a dark row keeps 255 - 229 = 26 of 255 */
        CHECK(!Embed_ScanlineDark(0, 240, 960) && !Embed_ScanlineDark(1, 240, 960));
        CHECK(Embed_ScanlineDark(2, 240, 960) && Embed_ScanlineDark(3, 240, 960));
        CHECK(!Embed_ScanlineDark(956, 240, 960) && Embed_ScanlineDark(959, 240, 960));
        CHECK(!Embed_ScanlineDark(1, 240, 720) && Embed_ScanlineDark(2, 240, 720));   /* 3x: rows 0, 1 | 2 */
        int dark = 0, wrong = 0;
        for (int y = 0; y < 960; y++) {
            dark += Embed_ScanlineDark(y, 240, 960);
            wrong += Embed_ScanlineDark(y, 240, 960) != (y % 4 >= 2);
        }
        CHECK(dark == 480 && wrong == 0);
        for (int y = 0; y < 240; y++) CHECK(!Embed_ScanlineDark(y, 240, 240));
    }
    puts("embed_test: ok");
    return 0;
}
