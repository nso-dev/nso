/* rewind.h - the rewind / forward bar (Switch Online style) inside NSO.
 *
 * In play, a press of ZL (keyboard: Backspace) freezes the game at once (Mednafen: its pause key on F15, pressed
 * by NSO with XTest; in-process games: their frames stop) and opens the screen with only the rewind-open UI sound:
 * the game shrinks over the gray panel and the strip of thumbnails (one per second of play, plus the frame the
 * game was frozen at, NOW) shows what can be gone back to. D-pad / left stick Left and Right (keyboard arrows;
 * held: repeats) pick a thumbnail; the large picture shows it at once. Nothing runs and no game sound plays
 * while choosing. A (Enter / Space) goes to the chosen thumbnail in one jump, without playing the frames in
 * between, and the game zooms back and resumes once A is released; B (Escape in-process), ZL or Backspace
 * close without changing anything. ZR opens the Suspend Menu (also while the screen is open: it closes first and
 * the game resumes, Rewind_MenuTap). N64 (Z is the game's ZL): the Star button opens and closes the screen.
 *
 * Mednafen runs with -srwautoenable 1 (1800 frames = 30 s of history). A small patch in the Mednafen tree
 * (src/drivers/main.cpp, NSO_REWIND_SHM) publishes every emulated frame, the number of frames that can still be
 * rewound, whether the game is paused, and a thumbnail every second (60 frames) to a shared file; NSO writes
 * jump_to there and Mednafen loads that frame's recorded state at once (state_rewind.cpp MDFNSRW_NsoJump) and
 * shows it with one silent frame advance, staying paused. While the screen is open NSO hides the emulator's
 * window (X Shape: it keeps the keyboard focus) and draws the frames itself, per rewindanim.h.
 * With "Show controls in game" a black caption bar is drawn over the bottom edge of the game: at game start
 * for a few seconds, and while the screen is open. Linux only.
 *
 * In-process games (embed.h) use the same screen in "local" mode: no file, no keys sent. NSO holds the same
 * header and frames in memory (Rewind_BeginLocal); embed.h keeps a snapshot of the game every second (the
 * thumbnails' frames) and goes to the chosen one in one step (Rewind_LocalCtl, Rewind_LocalStopAt). */
#ifndef NSO_REWIND_H
#define NSO_REWIND_H
#include <stdbool.h>
#include "raylib.h"

/* scanlines: the Scanlines toggle (with crtgeom, the CRT shader's beam scanlines); crtgeom: draw the live
 * frame with shaders/crtgeom.glsl (crtgeom.h) like Mednafen does, so rewinding does not change the look. */
void Rewind_Begin(const char *shmPath, const char *menuDir, bool pixel, bool scanlines, bool crtgeom, bool showControls);
void Rewind_End(void);
/* Back to the plain game window at once (key released, window shown): before the Suspend Menu grabs it. */
void Rewind_Reset(void);
/* Once a frame; inGame = an external game is on screen (not its Suspend Menu). */
/* zl / zr: the pad's triggers; a / b: its A (apply the chosen frame) and B (close without applying). The
 * keyboard's B applies, like A. */
/* left / right: the pad's D-pad or left stick (the keyboard's arrows are read here). */
void Rewind_Frame(float dt, bool inGame, bool zl, bool zr, bool a, bool b, bool left, bool right);
/* True once after a press of ZR: open the Suspend Menu. The game is paused first and stays paused until the
 * menu has opened, so no game sound plays in between. */
bool Rewind_MenuTap(void);
/* The Suspend Menu asks for the rewind screen (ZL / Backspace / Star there): false when it cannot open (no
 * pause support). The game is held paused; once the menu has closed the screen opens at once. */
bool Rewind_RequestOpen(void);
bool Rewind_Session(void);
/* True when the rewind panel, live frame or start-of-game caption must be drawn. */
bool Rewind_NeedsDraw(void);
/* The game's latest raw frame (what Mednafen's own shader receives), uploaded to a texture: the CRT
 * Geometry sub-screen previews on it, because the End menu's screenshot already carries the shader.
 * false while no frame was published yet. */
bool Rewind_LiveFrame(Texture2D *tex, Rectangle *src);
void Rewind_Draw(Font font, const char *capSuspend, const char *capRewind, const char *capSelect,
                 const char *capApply, const char *capBack);
/* N64 (the 8BitDo mod kit's pad), set after Rewind_Begin / Rewind_BeginLocal: Z arrives as ZL and is the
 * game's, so zl is the Star button instead: Star opens and closes the screen, and ZR opens the Suspend Menu.
 */
void Rewind_SetN64(bool on);
/* Local mode, N64 PC ports: the history is one snapshot a second (embed.h), so the rewind button is a tap: each
 * tap moves the selection back one snapshot (a hold does not repeat). Set after Rewind_BeginLocal. */
void Rewind_SetTap(bool on);
/* Tap mode: the oldest frame that still has a snapshot (any = false: none yet). Drops older thumbnails and sets how
 * far back the game can go. */
void Rewind_LocalSetOldest(bool any, uint32_t frame);
/* The frame a step in progress stops at (0 = none), and the game's frames per thumbnail / snapshot. */
uint32_t Rewind_LocalStopAt(void);
uint32_t Rewind_LocalStride(void);
/* The font holding nf-fa-star (U+F005), for the N64 captions' Star button. */
void Rewind_SetStarFont(Font font);
/* Local mode (in-process games): pic = where the game is drawn on screen; fw x fh = its frame size. */
void Rewind_BeginLocal(bool pixel, bool scanlines, bool crtgeom, bool showControls, Rectangle pic, int fw, int fh);
bool Rewind_IsLocal(void);
/* The rewind screen covers the game (draw it instead of the game's own picture). */
bool Rewind_HidesGame(void);
/* What the game must do now: hold still, run backwards, run fast. */
void Rewind_LocalCtl(bool *paused, bool *rewind, bool *ff);
/* How many frames can still be rewound. */
unsigned Rewind_LocalHistory(void);
/* One game frame was made (rewound: the one before the frame on display). A rewound frame may come
 * with rgb24 NULL: only counted (a game that goes back several frames at once shows the last one with
 * Rewind_LocalShow). */
void Rewind_LocalPublish(const unsigned char *rgb24, int w, int h, bool rewound);
/* A game frame without its picture (a GPU-drawn port reads one back only when Rewind_LocalPixelsDue). */
void Rewind_LocalPublishCount(void);
/* The next published frame becomes a thumbnail: give it a picture. */
bool Rewind_LocalPixelsDue(void);
/* The picture of the frame on display, without counting a frame. */
void Rewind_LocalShow(const unsigned char *rgb24, int w, int h);
/* The game's frame rate: one thumbnail per second of the game, as Mednafen's (60 frames at 60 fps). */
void Rewind_SetLocalFps(double fps);
/* The game jumped (suspend point, restart): the history no longer leads to it. */
void Rewind_LocalClear(void);

#ifdef REWIND_IMPLEMENTATION
#ifndef REWIND_IMPLEMENTATION_ONCE
#define REWIND_IMPLEMENTATION_ONCE
#include "rewindanim.h"
#include "crtgeom.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#if defined(__linux__)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#define Font X11Font
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/shape.h>
#undef Font

enum { RW_MAGIC = 0x3157524E, RW_FW = 256, RW_FH = 240, RW_SLOTS = 64, RW_HEAD = 4096,
       RW_FRAME_BYTES = RW_FW * RW_FH * 4,
       RW_KC_REWIND = 191, RW_KC_FF = 192, RW_KC_PAUSE = 193 };   /* X keycodes of F13-F15 (evdev) */
typedef struct {   /* same layout as Mednafen's NsoRwHeader */
    uint32_t magic, version, seq, enabled, w, h, rewinding, history, maxhist, frame, stride, nslots, head;
    uint32_t slot_frame[RW_SLOTS];
    uint32_t fastforward;   /* the fast-forward key is active (0 with an older Mednafen) */
    uint32_t paused;        /* Mednafen's pause (frame advance) holds the game (version 2) */
    uint32_t stop_at;       /* written by NSO: Mednafen pauses when frame reaches it (version 3) */
    uint32_t jump_to;       /* written by NSO while paused: Mednafen goes there at once, silently; 0 once shown (version 5) */
} RewindShm;
#define RW_REPEAT_FIRST 0.32f    /* Left / Right held: first repeat */
#define RW_REPEAT_NEXT 0.10f     /* then one thumbnail this often */

static struct {
    bool session, pixel, scanlines, crtgeom, showControls, texOk, hidden, injBack, injIns, injPause, menuTap, filterPoint;
    bool open;       /* the rewind screen is open */
    bool holdPause;  /* closed with A / B: the game stays paused until the close button is released */
    int run;         /* inside the screen: 0 paused, 3 / 4 the game goes back / forward to the chosen frame */
    int applyState;  /* A pressed: 1 waiting for the pause, 2 the game is going to the chosen frame */
    int off;         /* the chosen point: frames before the game's current frame (negative: ahead of it) */
    uint32_t sel;    /* the chosen frame (the game's current one less off); kept while the game goes to it */
    uint32_t entF, entOld;   /* the game's frame and the oldest it can go to, when ent was made */
    uint32_t ent[RW_SLOTS + 1];   /* the strip's frames, oldest first, the game's current frame last */
    int entTex[RW_SLOTS + 1];     /* their textures: a slot index, or -1 for the live frame */
    int entN;
    bool prevRwIn, prevFfIn, prevBack, prevCancel;   /* the inputs last frame (a tap is its press) */
    bool stepRan;    /* the seek's game ran (Mednafen unpaused) */
    bool snap;       /* the strip is drawn at the slide's position (stepFrom -> stepTo, chosen frames) */
    int stepFrom, stepTo, seekFrom;
    float snapT;
    float pauseCool, pauseDown, stepT;
    char shmPath[1300], menuDir[1200];
    void *map;
    size_t mapSize;
    volatile RewindShm *shm;
    Display *dpy;
    Window child;
    RewindAnim anim;
    Texture2D liveTex, slotTex[RW_SLOTS];
    uint32_t slotLoaded[RW_SLOTS], seenSeq, liveW, liveH;
    float retry, startT, pressAlpha;
    int picX, picY, picW, picH;
    bool local;      /* in-process game: the header below lives in memory, keys are flags */
    Rectangle localPic;
    bool n64;        /* Rewind_SetN64 */
    bool tap, tapAny;   /* Rewind_SetTap; a snapshot exists */
    uint32_t tapOldest; /* tap mode: the oldest frame with a snapshot */
    int fw, fh;      /* the largest frame: Mednafen's RW_FW x RW_FH, or the in-process game's own */
    size_t frameBytes;
    uint8_t *upBuf;  /* Rewind_UploadLive's copy of the live frame */
    int idx;         /* the chosen entry (ent[idx]); entN - 1 = NOW, the frame the game was frozen at */
    float idxFrom, idxTo;   /* the strip's slide between entries (snap, snapT) */
    int repDir;      /* Left / Right held: 1 back, 2 forward */
    float repT;
    bool prevOpenIn, prevZr;   /* the opening button / ZR last frame (a press is an edge) */
    bool menuPend;   /* ZR asked for the Suspend Menu: once the screen has left and the game is paused */
    float menuT;
    bool menuSent;   /* the menu was requested: the game stays paused until it has taken over (inGame false) */
    float menuSentT;
    bool openPend;   /* the Suspend Menu asked for this screen: it opens as soon as the game is back on screen */
    float openT;
    bool jumping;    /* A: Mednafen goes to jump_to */
    bool prevL, prevR;
} rw;

static int Rewind_XError(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }
static Font rwStarFont;   /* Rewind_SetStarFont, kept across sessions */
#define RW_STAR_CP 0xF005 /* nf-fa-star */

void Rewind_SetN64(bool on) { rw.n64 = on; }
void Rewind_SetTap(bool on) { rw.tap = on; }
void Rewind_SetStarFont(Font font) { rwStarFont = font; }

bool Rewind_Session(void) { return rw.session; }
bool Rewind_NeedsDraw(void)
{
    if (!rw.session) return false;
    if (RewindAnim_Active(&rw.anim)) return true;
    if (rw.showControls && RewindAnim_StartAlpha(rw.startT) > 0.003f) return true;
    return false;
}

static void Rewind_SetHidden(bool hide)
{
    if (!rw.dpy || !rw.child || rw.hidden == hide) return;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(Rewind_XError);
    if (hide) XShapeCombineRectangles(rw.dpy, rw.child, ShapeBounding, 0, 0, NULL, 0, ShapeSet, Unsorted);
    else XShapeCombineMask(rw.dpy, rw.child, ShapeBounding, 0, 0, None, ShapeSet);
    XSync(rw.dpy, False);
    XSetErrorHandler(old);
    rw.hidden = hide;
}

static void Rewind_Key(int code, bool *injected, bool down)
{
    if (rw.local) {   /* the game reads the flags; the pause key toggles, as Mednafen's does */
        if (*injected == down) return;
        *injected = down;
        if (code == RW_KC_PAUSE && down && rw.shm) rw.shm->paused = !rw.shm->paused;
        return;
    }
    if (!rw.dpy || *injected == down) return;
    XTestFakeKeyEvent(rw.dpy, (unsigned)code, down, CurrentTime);
    XSync(rw.dpy, False);
    *injected = down;
}

/* Releases the injected keys and forgets the trigger press. */
static void Rewind_KeysUp(void)
{
    Rewind_Key(RW_KC_REWIND, &rw.injBack, false);
    Rewind_Key(RW_KC_FF, &rw.injIns, false);
    Rewind_Key(RW_KC_PAUSE, &rw.injPause, false);
    rw.menuPend = false;
    rw.menuSent = false;
    rw.run = 0;
    rw.applyState = 0;
    rw.off = 0;
    rw.prevRwIn = rw.prevFfIn = rw.prevBack = rw.prevCancel = false;
    rw.snap = false;
    if (rw.shm) rw.shm->stop_at = 0;
}

/* The physical keyboard, whatever window has the focus. */
static bool Rewind_KeyDown(const char keys[32], KeySym sym)
{
    if (rw.local) {   /* NSO's own window has the keyboard */
        int k = sym == XK_BackSpace ? KEY_BACKSPACE : sym == XK_Left ? KEY_LEFT : sym == XK_Right ? KEY_RIGHT
              : sym == XK_Return ? KEY_ENTER : sym == XK_space ? KEY_SPACE : sym == XK_Escape ? KEY_ESCAPE : 0;
        return k && IsKeyDown(k);
    }
    KeyCode c = rw.dpy ? XKeysymToKeycode(rw.dpy, sym) : 0;
    return c && (keys[c >> 3] & (1 << (c & 7)));
}

/* A Mednafen that publishes its pause state (shared file version 2). */
static bool Rewind_CanPause(void) { return rw.shm && rw.shm->version >= 3; }

/* Brings Mednafen's pause to `want`: one press of its pause key (held a few frames so Mednafen sees it),
 * then a wait for the shared file to show the new state before trying again. */
static void Rewind_Pause(bool want, float dt)
{
    if (rw.injPause) {
        rw.pauseDown -= dt;
        if (rw.pauseDown <= 0.0f) Rewind_Key(RW_KC_PAUSE, &rw.injPause, false);
        return;
    }
    if (rw.pauseCool > 0.0f) { rw.pauseCool -= dt; return; }
    if (!Rewind_CanPause() || (rw.shm->paused != 0) == want) return;
    Rewind_Key(RW_KC_PAUSE, &rw.injPause, true);
    rw.pauseDown = 0.05f;
    rw.pauseCool = 0.25f;
}

/* The thumbnails the game can still go back to (not older than its history), oldest first, then the game's
 * current frame (NOW, drawn from the live texture). Frozen while the screen is open or animating, so the strip
 * and the chosen entry do not change under the user. */
static void Rewind_EntriesNow(void)
{
    if (!rw.shm) return;
    volatile RewindShm *s = rw.shm;
    rw.entN = RewindStrip_Entries(s->slot_frame, RW_SLOTS, s->frame, s->history, rw.ent, rw.entTex);
    rw.entF = s->frame;
    rw.entOld = s->frame > s->history ? s->frame - s->history : 0;
    if (rw.idx < 0 || rw.idx >= rw.entN) rw.idx = rw.entN - 1;
    rw.sel = rw.ent[rw.idx];
}
static void Rewind_Entries(void)
{
    if (rw.open || RewindAnim_Active(&rw.anim)) return;
    rw.idx = -1;   /* NOW */
    Rewind_EntriesNow();
}

/* The strip's chosen entry now, sliding between entries. */
static float Rewind_IdxAnim(void)
{
    if (!rw.snap) return (float)rw.idx;
    return rw.idxFrom + (rw.idxTo - rw.idxFrom) * RewindStrip_Ease(rw.snapT / REWIND_SNAP_SEC);
}

/* One thumbnail back (1) or forward (2), at most to NOW. The game does not move; the big picture shows it at once. */
static void Rewind_MoveIdx(int dir, bool sound)
{
    int to = rw.idx + (dir == 1 ? -1 : 1);
    if (to < 0 || to >= rw.entN || dir < 1 || dir > 2) return;
    rw.idxFrom = Rewind_IdxAnim();   /* a step during a slide goes on from where the strip is */
    rw.idxTo = (float)to;
    rw.idx = to;
    rw.sel = rw.ent[to];
    rw.snapT = 0.0f;
    rw.snap = true;
    if (sound) Sfx_Play(SFX_NAVIGATE);
}

/* A: the game goes to the chosen frame `to` (a thumbnail's), back at fast-forward speed, stopping there by itself. */
static void Rewind_Seek(int to)
{
    int f = (int)rw.shm->frame;
    if (to <= 0 || to == f) return;
    rw.seekFrom = f;
    rw.shm->stop_at = (uint32_t)to;
    rw.run = to < f ? 3 : 4;
    rw.stepT = 0.0f;
    rw.stepRan = false;
}

static void Rewind_Unload(void)
{
    if (rw.texOk) {
        UnloadTexture(rw.liveTex);
        for (int i = 0; i < RW_SLOTS; i++) UnloadTexture(rw.slotTex[i]);
        rw.texOk = false;
    }
    if (rw.upBuf) {
        free(rw.upBuf);
        rw.upBuf = NULL;
    }
}

void Rewind_End(void)
{
    if (!rw.session) return;
    Rewind_KeysUp();
    Rewind_SetHidden(false);
    Rewind_Unload();
    if (rw.map && rw.local) free(rw.map);
    else if (rw.map) munmap(rw.map, rw.mapSize);
    if (rw.dpy) XCloseDisplay(rw.dpy);
    memset(&rw, 0, sizeof(rw));
}

void Rewind_Begin(const char *shmPath, const char *menuDir, bool pixel, bool scanlines, bool crtgeom, bool showControls)
{
    Rewind_End();
    if (!shmPath || !menuDir) return;
    memset(&rw, 0, sizeof(rw));
    snprintf(rw.shmPath, sizeof(rw.shmPath), "%s", shmPath);
    snprintf(rw.menuDir, sizeof(rw.menuDir), "%s", menuDir);
    rw.fw = RW_FW;
    rw.fh = RW_FH;
    rw.frameBytes = RW_FRAME_BYTES;
    rw.pixel = pixel;
    rw.scanlines = scanlines;
    rw.crtgeom = crtgeom;
    rw.showControls = showControls;
    rw.session = true;
    RewindAnim_Init(&rw.anim);
}

void Rewind_Reset(void)
{
    if (!rw.session) return;
    Rewind_KeysUp();
    rw.open = false;
    RewindAnim_Init(&rw.anim);
    Rewind_SetHidden(false);
}

static void Rewind_Open(void)
{
    if (rw.local) return;
    if (!rw.map) {
        int fd = open(rw.shmPath, O_RDWR);   /* read-write: NSO sets stop_at */
        struct stat st;
        size_t want = RW_HEAD + (size_t)RW_FRAME_BYTES * (1 + RW_SLOTS);
        if (fd >= 0 && fstat(fd, &st) == 0 && (size_t)st.st_size >= want) {
            void *m = mmap(NULL, want, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (m != MAP_FAILED) {
                const RewindShm *h = m;
                if (h->magic == RW_MAGIC) { rw.map = m; rw.mapSize = want; rw.shm = m; }
                else munmap(m, want);
            }
        }
        if (fd >= 0) close(fd);
    }
    if (!rw.dpy) rw.dpy = XOpenDisplay(NULL);
    if (!rw.child) {
        char path[1300];
        snprintf(path, sizeof(path), "%s/nso-menu-window", rw.menuDir);
        FILE *f = fopen(path, "rb");
        unsigned long id = 0;
        if (f) { if (fscanf(f, "%lu", &id) != 1) id = 0; fclose(f); }
        rw.child = (Window)id;
    }
}

static void Rewind_Textures(void)
{
    if (rw.texOk) return;
    if (!rw.upBuf) rw.upBuf = malloc(rw.frameBytes);
    if (!rw.upBuf) return;
    Image img = GenImageColor(rw.fw, rw.fh, BLACK);
    rw.liveTex = LoadTextureFromImage(img);
    for (int i = 0; i < RW_SLOTS; i++) rw.slotTex[i] = LoadTextureFromImage(img);
    UnloadImage(img);
    rw.texOk = true;
    memset(rw.slotLoaded, 0, sizeof(rw.slotLoaded));
    rw.seenSeq = 0;
    rw.liveW = rw.liveH = 0;
}

/* The live frame into liveTex, unless Mednafen was writing it meanwhile (seq odd or changed: tried
 * again next frame), so a half-written picture is never shown. */
static void Rewind_UploadLive(void)
{
    uint8_t *buf = rw.upBuf;
    const uint8_t *base = (const uint8_t *)rw.map + RW_HEAD;
    uint32_t seq = __atomic_load_n(&rw.shm->seq, __ATOMIC_ACQUIRE);
    if (seq == rw.seenSeq || (seq & 1u)) return;
    uint32_t w = rw.shm->w, h = rw.shm->h;
    if (!buf || !w || !h || w > (uint32_t)rw.fw || h > (uint32_t)rw.fh) return;
    memcpy(buf, base, (size_t)w * h * 4);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&rw.shm->seq, __ATOMIC_ACQUIRE) != seq) return;
    rw.seenSeq = seq;
    rw.liveW = w;
    rw.liveH = h;
    UpdateTextureRec(rw.liveTex, (Rectangle){ 0, 0, (float)w, (float)h }, buf);   /* packed rows of the frame's own width */
}

/* Closes the screen; the game resumes once A / B are released (they are the game's buttons too). */
static void Rewind_Close(void)
{
    rw.open = false;
    rw.holdPause = true;
    rw.applyState = 0;
    rw.jumping = false;
    rw.repDir = 0;
}

void Rewind_Frame(float dt, bool inGame, bool zl, bool zr, bool padA, bool padB, bool padL, bool padR)
{
    if (!rw.session) return;
    if (!inGame) {
        Rewind_KeysUp();
        rw.prevOpenIn = rw.prevZr = true;   /* a button held across the Suspend Menu does nothing when the game is back */
        rw.open = false;
        rw.holdPause = false;
        rw.jumping = false;
        if (rw.shm) rw.shm->jump_to = 0;
        if (rw.anim.phase) RewindAnim_Init(&rw.anim);
        Rewind_SetHidden(false);
        if (rw.openPend) {   /* asked from the Suspend Menu: the game must not run while that closes */
            rw.openT += dt;
            if (rw.openT > 3.0f) rw.openPend = false;
            else if (rw.local) Rewind_Pause(true, dt);   /* (Mednafen was paused before the menu stopped it) */
        }
        return;
    }
    if (rw.openPend && (rw.openT += dt) > 3.0f) rw.openPend = false;
    if (rw.menuSent && (rw.menuSentT += dt) > 3.0f) rw.menuSent = false;
    if (rw.child || rw.local) rw.startT += dt;   /* the game's window exists: the start caption's clock */
    if (!rw.local && (!rw.map || !rw.dpy || !rw.child)) {
        rw.retry -= dt;
        if (rw.retry <= 0.0f) { rw.retry = 0.25f; Rewind_Open(); }
    }
    char keys[32] = { 0 };
    if (rw.dpy) XQueryKeymap(rw.dpy, keys);
    bool kRw = Rewind_KeyDown(keys, XK_BackSpace);
    bool kL = Rewind_KeyDown(keys, XK_Left), kR = Rewind_KeyDown(keys, XK_Right);
    bool kOk = Rewind_KeyDown(keys, XK_Return) || Rewind_KeyDown(keys, XK_space);
    bool kEsc = rw.local && Rewind_KeyDown(keys, XK_Escape);   /* Mednafen's own window: Escape is not ours */
    bool back = padA || kOk, cancel = padB || kEsc;
    /* the button that opens the screen (N64: Star, Z being the game's ZL), which also closes it; ZR: Suspend Menu */
    bool opener = zl || kRw;
    bool closer = opener;
    bool L = padL || kL, R = padR || kR;
    Rewind_Entries();
    bool zrPress = zr && !rw.prevZr;
    rw.prevZr = zr;
    if (!rw.open) {
        const bool canOpen = Rewind_CanPause() && rw.shm->enabled;
        if ((opener && !rw.prevOpenIn && !rw.holdPause && !zr && canOpen) || (rw.openPend && canOpen)) {
            rw.openPend = false;
            rw.open = true;
            Sfx_Play(SFX_REWIND_OPEN);
            rw.run = 0;
            rw.applyState = 0;
            rw.jumping = false;
            rw.snap = false;
            rw.idx = -1;
            Rewind_EntriesNow();   /* NOW: the frame the game was frozen at */
            rw.prevRwIn = true;    /* this press does not close it again */
            rw.prevBack = back;
            rw.prevCancel = cancel;
            rw.repDir = L != R ? (L ? 1 : 2) : 0;   /* a direction already held waits for its repeat */
            rw.repT = RW_REPEAT_FIRST;
        } else if (zrPress && !rw.menuPend && !rw.menuSent) {
            if (!rw.local && Rewind_CanPause()) {   /* Mednafen: pause first, the menu then stops it already silent */
                rw.menuPend = true;
                rw.menuT = 0.0f;
            } else {
                rw.menuTap = true;
            }
        }
    } else if (zrPress && !rw.applyState) {   /* ZR: leave the screen as it was and open the Suspend Menu */
        Rewind_Close();
        rw.idx = rw.entN - 1;
        rw.sel = rw.ent[rw.idx];
        rw.snap = false;
        rw.menuPend = true;
        rw.menuT = 0.0f;
    }
    rw.prevOpenIn = opener;
    if (rw.menuPend) {
        rw.menuT += dt;
        /* the screen has finished leaving (the game back at full size) before the menu takes the game over */
        RewindHandoff h = RewindHandoff_MenuStep(Rewind_CanPause(), rw.shm && rw.shm->paused, rw.injPause,
                                                  RewindAnim_Active(&rw.anim), rw.menuT);
        if (h != REWIND_HANDOFF_WAIT) {   /* the game is paused all the way: the menu takes it over silently */
            rw.menuPend = false;
            rw.menuTap = true;
            rw.menuSent = true;
            rw.menuSentT = 0.0f;
        }
    }
    if (rw.open) {

        if (rw.snap) {
            rw.snapT += dt;
            if (rw.snapT >= REWIND_SNAP_SEC) rw.snap = false;
        }
        /* Left / Right: a press moves one thumbnail, a hold repeats */
        int dir = 0;
        if (L != R) {
            int d = L ? 1 : 2;
            if (d != rw.repDir) { rw.repDir = d; rw.repT = RW_REPEAT_FIRST; dir = d; }
            else if ((rw.repT -= dt) <= 0.0f) { rw.repT += RW_REPEAT_NEXT; dir = d; }
        } else rw.repDir = 0;
        if (rw.run >= 3) {   /* in-process game: it goes to the chosen snapshot (one step); done once paused there */
            rw.stepT += dt;
            if (!rw.shm->paused || (int)rw.shm->frame != rw.seekFrom) rw.stepRan = true;
            bool stuck = rw.stepT > 2.0f || (rw.stepRan && rw.shm->history == 0 && (int)rw.shm->frame > (int)rw.sel);
            if ((rw.stepRan && rw.shm->paused) || stuck) { rw.shm->stop_at = 0; rw.run = 0; }
        }
        if (!rw.applyState) {
            if (dir) Rewind_MoveIdx(dir, true);
            if (back && !rw.prevBack) rw.applyState = 1;
            else if ((cancel && !rw.prevCancel) || (closer && !rw.prevRwIn)) {   /* as it was: the frame it froze at */
                Rewind_Close();
                rw.idx = rw.entN - 1;
                rw.sel = rw.ent[rw.idx];
                rw.snap = false;
            }
        }
        if (rw.applyState == 1 && rw.run == 0 && rw.shm->paused) {   /* the game is still: go to the chosen frame */
            int to = (int)rw.sel, f = (int)rw.shm->frame;
            if (rw.idx >= rw.entN - 1 || to <= 0 || to >= f) rw.applyState = 3;   /* NOW: nothing to change */
            else if (!rw.local && rw.shm->version >= 5) {   /* Mednafen: one jump, silent, it stays paused */
                rw.shm->jump_to = (uint32_t)to;
                rw.jumping = true;
                rw.stepT = 0.0f;
                rw.applyState = 2;
            } else {   /* in-process game (or an older Mednafen): a step to the frame, stopping there by itself */
                Rewind_Seek(to);
                rw.applyState = rw.run ? 2 : 3;
            }
        }
        if (rw.applyState == 2 && rw.jumping) {
            rw.stepT += dt;
            if (rw.shm->jump_to == 0 || rw.stepT > 3.0f) { rw.shm->jump_to = 0; rw.jumping = false; rw.applyState = 3; }
        }
        if (rw.applyState == 3 || (rw.applyState == 2 && !rw.jumping && rw.run == 0)) {
            rw.snap = false;
            Rewind_Close();   /* the strip keeps the chosen thumbnail while it zooms back */
        }
    }
    rw.prevRwIn = closer;
    rw.prevBack = back;
    rw.prevCancel = cancel;
    rw.prevL = L;
    rw.prevR = R;
    if (rw.holdPause && !back && !cancel && !closer) rw.holdPause = false;
    /* rewind / fast-forward key before unpausing, and pausing before letting go of it, so no frame
     * plays forward in between */
    bool wantPause = RewindHandoff_WantPause(rw.open, rw.run, rw.holdPause, rw.menuPend, rw.menuSent, rw.openPend);
    if (wantPause) Rewind_Pause(true, dt);
    Rewind_Key(RW_KC_REWIND, &rw.injBack, rw.open && rw.run == 3);
    Rewind_Key(RW_KC_FF, &rw.injIns, rw.open && (rw.run == 3 || rw.run == 4));
    if (!wantPause) Rewind_Pause(false, dt);
    bool was = RewindAnim_Active(&rw.anim);
    if (!was && rw.open) rw.pressAlpha = RewindAnim_StartAlpha(rw.startT);   /* caption 1 only if it is showing */
    RewindAnim_Step(&rw.anim, rw.open, dt);
    if (!was && RewindAnim_Active(&rw.anim)) {
        XWindowAttributes at;
        int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(Rewind_XError);
        if (rw.local && rw.localPic.width > 0.0f) {
            rw.picX = (int)rw.localPic.x; rw.picY = (int)rw.localPic.y;
            rw.picW = (int)rw.localPic.width; rw.picH = (int)rw.localPic.height;
        } else if (rw.dpy && rw.child && XGetWindowAttributes(rw.dpy, rw.child, &at) && at.width > 0) {
            rw.picX = at.x; rw.picY = at.y; rw.picW = at.width; rw.picH = at.height;
        } else {
            rw.picW = GetScreenWidth(); rw.picH = GetScreenHeight(); rw.picX = rw.picY = 0;
        }
        XSetErrorHandler(old);
        Rewind_Textures();
    }
    Rewind_SetHidden(!RewindAnim_RealWindowShows(&rw.anim));
    if (RewindAnim_Active(&rw.anim) && rw.shm && rw.texOk) Rewind_UploadLive();
}

#ifdef NSO_RUNAHEAD
/* Shelved (off; build with -DNSO_RUNAHEAD and a Mednafen built with it): run-ahead previews from commit
 * c53f23d. Mednafen (shared file version 4) publishes, while paused, the 2 frames before and the 2 after
 * the shown one (rewound_last, near_seq, near_valid after stop_at; 4 frames after the 64 slots). Not wired
 * in: it flickered and needs a frozen-texture design before it comes back. Kept for future work. */
enum { RW_NEAR = 4 };
typedef struct { uint32_t rewound_last, near_seq, near_valid; } RewindShmNear;   /* follows RewindShm */
static Texture2D rwNearTex[RW_NEAR];
static uint32_t rwNearSeen, rwNearValid, rwNearFrame;
[[maybe_unused]] static void Rewind_NearUpload(void)
{
    const volatile RewindShmNear *n = (const volatile RewindShmNear *)(rw.shm + 1);
    const uint8_t *base = (const uint8_t *)rw.map + RW_HEAD;
    uint32_t nseq = __atomic_load_n(&n->near_seq, __ATOMIC_ACQUIRE);
    if (nseq == rwNearSeen || !rw.shm->paused) return;
    rwNearSeen = nseq;
    rwNearValid = n->near_valid;
    rwNearFrame = rw.shm->frame;
    for (int i = 0; i < RW_NEAR; i++)
        if (rwNearValid & (1u << i) && rw.liveW && rw.liveH)
            UpdateTextureRec(rwNearTex[i], (Rectangle){ 0, 0, (float)rw.liveW, (float)rw.liveH },
                             base + rw.frameBytes * (1 + RW_SLOTS + i));
}
/* slots -2..2 around cx, shifted by `shift` slots during a tap's slide */
[[maybe_unused]] static void Rewind_NearDraw(Rectangle src, float cx, float ty, float tw, float th, float step, float shift, float alpha)
{
    for (int k = -2; k <= 2; k++) {
        int i = k < 0 ? k + 2 : k + 1;
        if (k && !(rwNearValid & (1u << i))) continue;
        float mx = cx + step * ((float)k + shift);
        float a = RewindStrip_Alpha(fabsf((float)k + shift) + 1.0f) * alpha;
        DrawTexturePro(k ? rwNearTex[i] : rw.liveTex, src, (Rectangle){ mx - tw * 0.5f, ty, tw, th },
                       (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, a));
    }
}
#endif

bool Rewind_LiveFrame(Texture2D *tex, Rectangle *src)
{
    if (!rw.session || !rw.shm || !rw.map || !rw.shm->w || !rw.shm->h) return false;
    Rewind_Textures();
    Rewind_UploadLive();
    if (!rw.liveW || !rw.liveH) return false;
    *tex = rw.liveTex;
    *src = (Rectangle){ 0, 0, (float)rw.liveW, (float)rw.liveH };
    return true;
}

bool Rewind_MenuTap(void)
{
    bool t = rw.menuTap;
    rw.menuTap = false;
    return t;
}

bool Rewind_RequestOpen(void)
{
    if (!rw.session || rw.open || !Rewind_CanPause() || !rw.shm->enabled) return false;
    rw.openPend = true;
    rw.openT = 0.0f;
    if (rw.local) Rewind_Pause(true, 0.0f);   /* at once: the menu's exit must not let a frame through */
    return true;
}

/* ---- local mode (in-process games) ---- */
void Rewind_BeginLocal(bool pixel, bool scanlines, bool crtgeom, bool showControls, Rectangle pic, int fw, int fh)
{
    Rewind_End();
    if (fw <= 0 || fh <= 0) return;
    size_t frameBytes = (size_t)fw * (size_t)fh * 4;
    size_t want = RW_HEAD + frameBytes * (1 + RW_SLOTS);
    void *m = calloc(1, want);
    if (!m) return;
    memset(&rw, 0, sizeof(rw));
    rw.local = true;
    rw.localPic = pic;
    rw.fw = fw;
    rw.fh = fh;
    rw.frameBytes = frameBytes;
    rw.map = m;
    rw.mapSize = want;
    rw.shm = m;
    rw.shm->magic = RW_MAGIC;
    rw.shm->version = 3;
    rw.shm->enabled = 1;
    rw.shm->stride = 60;
    rw.shm->nslots = RW_SLOTS;
    rw.shm->maxhist = 599;   /* Mednafen's -srwframes 600 */
    rw.pixel = pixel;
    rw.scanlines = scanlines;
    rw.crtgeom = crtgeom;
    rw.showControls = showControls;
    rw.session = true;
    RewindAnim_Init(&rw.anim);
}

bool Rewind_IsLocal(void) { return rw.session && rw.local; }

bool Rewind_HidesGame(void)
{
    return rw.session && rw.texOk && rw.liveW && RewindAnim_Active(&rw.anim) && !RewindAnim_RealWindowShows(&rw.anim);
}

void Rewind_LocalCtl(bool *paused, bool *rewind, bool *ff)
{
    bool on = rw.session && rw.local && rw.shm;
    *paused = on && rw.shm->paused;
    *rewind = on && rw.injBack;
    *ff = on && rw.injIns;
}

unsigned Rewind_LocalHistory(void) { return (rw.session && rw.local && rw.shm) ? rw.shm->history : 0; }
uint32_t Rewind_LocalStopAt(void) { return (rw.session && rw.local && rw.shm) ? rw.shm->stop_at : 0; }
uint32_t Rewind_LocalStride(void) { return (rw.session && rw.local && rw.shm && rw.shm->stride) ? rw.shm->stride : 60; }

void Rewind_LocalSetOldest(bool any, uint32_t frame)
{
    if (!rw.session || !rw.local || !rw.shm) return;
    rw.tapAny = any;
    rw.tapOldest = frame;
    volatile RewindShm *s = rw.shm;
    s->history = any && s->frame > frame ? s->frame - frame : 0;
    for (int i = 0; i < RW_SLOTS; i++)   /* a thumbnail before the oldest snapshot cannot be stepped to */
        if (!any || s->slot_frame[i] < frame) s->slot_frame[i] = 0;
}

void Rewind_SetLocalFps(double fps)
{
    if (!rw.session || !rw.local || !rw.shm || fps < 1.0 || fps > 240.0) return;
    rw.shm->stride = (uint32_t)(fps + 0.5);
}

static void Rewind_LocalPixels(const unsigned char *rgb24, int w, int h)
{
    uint8_t *live = (uint8_t *)rw.map + RW_HEAD;
    for (int i = 0, n = w * h; i < n; i++) {
        live[4 * i] = rgb24[3 * i];
        live[4 * i + 1] = rgb24[3 * i + 1];
        live[4 * i + 2] = rgb24[3 * i + 2];
        live[4 * i + 3] = 255;
    }
    rw.shm->w = (uint32_t)w;
    rw.shm->h = (uint32_t)h;
}

void Rewind_LocalShow(const unsigned char *rgb24, int w, int h)
{
    if (!rw.session || !rw.local || !rw.shm || !rgb24 || w <= 0 || h <= 0 || w > rw.fw || h > rw.fh) return;
    __atomic_add_fetch(&rw.shm->seq, 1, __ATOMIC_ACQ_REL);
    Rewind_LocalPixels(rgb24, w, h);
    __atomic_add_fetch(&rw.shm->seq, 1, __ATOMIC_RELEASE);
}

/* As Mednafen's NsoRw_Frame: counters, then the frame (RGBA) and every stride-th one as a thumbnail. */
static void Rewind_LocalPublishEx(const unsigned char *rgb24, int w, int h, bool rewound, bool countOnly);
void Rewind_LocalPublish(const unsigned char *rgb24, int w, int h, bool rewound)
{
    Rewind_LocalPublishEx(rgb24, w, h, rewound, false);
}
void Rewind_LocalPublishCount(void) { Rewind_LocalPublishEx(NULL, 0, 0, false, true); }
bool Rewind_LocalPixelsDue(void)
{
    if (!rw.session || !rw.local || !rw.shm) return false;
    uint32_t st = rw.shm->stride ? rw.shm->stride : 60;
    return (rw.shm->frame + 1) % st == 0;
}
static void Rewind_LocalPublishEx(const unsigned char *rgb24, int w, int h, bool rewound, bool countOnly)
{
    if (!rw.session || !rw.local || !rw.shm) return;
    if (!rgb24 && !rewound && !countOnly) return;
    if (rgb24 && (w <= 0 || h <= 0 || w > rw.fw || h > rw.fh)) return;
    volatile RewindShm *s = rw.shm;
    uint8_t *live = (uint8_t *)rw.map + RW_HEAD;
    bool due = false;
    s->rewinding = rw.injBack;
    s->fastforward = rw.injIns;
    if (rewound) {
        if (s->history) { s->history--; s->frame--; }
    } else {
        for (int i = 0; i < RW_SLOTS; i++)   /* as Mednafen: played on from here, the future they showed is gone */
            if (s->slot_frame[i] > s->frame) s->slot_frame[i] = 0;
        s->frame++;
        if (rw.tap) s->history = rw.tapAny && s->frame > rw.tapOldest ? s->frame - rw.tapOldest : 0;   /* snapshots, not frames */
        else if (s->history < s->maxhist) s->history++;
        due = s->frame % s->stride == 0;
    }
    __atomic_add_fetch(&s->seq, 1, __ATOMIC_ACQ_REL);
    if (rgb24) Rewind_LocalPixels(rgb24, w, h);
    if (due) {
        unsigned slot = s->head;
        memcpy(live + rw.frameBytes * (1 + slot), live, (size_t)w * h * 4);
        s->slot_frame[slot] = s->frame;
        s->head = (slot + 1) % RW_SLOTS;
    }
    if (s->stop_at && s->frame == s->stop_at) {   /* a one-thumbnail step is done */
        s->paused = 1;
        s->stop_at = 0;
    }
    __atomic_add_fetch(&s->seq, 1, __ATOMIC_RELEASE);
}

void Rewind_LocalClear(void)
{
    if (!rw.session || !rw.local || !rw.shm) return;
    rw.tapAny = false;
    rw.shm->history = 0;
    for (int i = 0; i < RW_SLOTS; i++) rw.shm->slot_frame[i] = 0;
}

/* ---- drawing ---- */
typedef struct { int kind; const char *text; float gap; } RwItem;   /* kind: 0 text, 1 ZL, 2 ZR, 3 plus, 4 B, 5 A, 6 Star, 7 D-pad Left/Right */

static bool Rw_StarOk(void)
{
    if (rwStarFont.texture.id == 0 || rwStarFont.baseSize <= 0) return false;
    int gi = GetGlyphIndex(rwStarFont, RW_STAR_CP);
    return gi >= 0 && rwStarFont.glyphs[gi].value == RW_STAR_CP;
}

static float Rw_ItemW(Font f, float k, RwItem it)
{
    switch (it.kind) {
    case 1: case 2: return 28.0f * k;
    case 4: case 5: case 7: return 24.0f * k;
    case 6: return Rw_StarOk() ? GetGlyphInfo(rwStarFont, RW_STAR_CP).advanceX * 24.0f * k / (float)rwStarFont.baseSize
                               : 24.0f * k;
    default: return MeasureTextEx(f, it.kind == 3 ? "+" : it.text, 21.0f * k, 0.0f).x;
    }
}

/* Items laid out right-aligned at xr, vertically centred on cy. */
static void Rw_Row(Font f, float k, const RwItem *it, int n, float xr, float cy, float alpha)
{
    if (alpha <= 0.003f) return;
    float total = 0.0f, x;
    for (int i = 0; i < n; i++) total += Rw_ItemW(f, k, it[i]) + (i ? it[i].gap * k : 0.0f);
    x = xr - total;
    Color ink = Fade((Color){ 235, 235, 235, 255 }, alpha);
    for (int i = 0; i < n; i++) {
        if (i) x += it[i].gap * k;
        float w = Rw_ItemW(f, k, it[i]);
        switch (it[i].kind) {
        case 1: case 2: {
            Rectangle r = { x, cy - 11.0f * k, w, 22.0f * k };
            DrawRectangleRounded(r, 0.3f, 6, Fade(WHITE, alpha));
            const char *t = it[i].kind == 1 ? "ZL" : "ZR";
            Vector2 m = MeasureTextEx(f, t, 14.0f * k, 0.0f);
            DrawTextEx(f, t, (Vector2){ x + (w - m.x) * 0.5f, cy - m.y * 0.5f }, 14.0f * k, 0.0f, Fade(BLACK, alpha));
            break; }
        case 4: case 5: {
            DrawCircle((int)(x + w * 0.5f), (int)cy, w * 0.5f, Fade((Color){ 232, 232, 232, 255 }, alpha));
            const char *t = it[i].kind == 4 ? "B" : "A";
            Vector2 m = MeasureTextEx(f, t, 16.0f * k, 0.0f);
            DrawTextEx(f, t, (Vector2){ x + (w - m.x) * 0.5f, cy - m.y * 0.5f }, 16.0f * k, 0.0f, Fade(BLACK, alpha));
            break; }
        case 7: {   /* a D-pad: the cross in gray, its Left and Right arms lit */
            float cx = x + w * 0.5f, a = 7.5f * k, t = 3.6f * k;
            Color dim = Fade((Color){ 120, 120, 120, 255 }, alpha), lit = Fade((Color){ 232, 232, 232, 255 }, alpha);
            DrawRectangleRounded((Rectangle){ cx - t, cy - 2.0f * a + t, 2.0f * t, 4.0f * a - 2.0f * t }, 0.4f, 4, dim);
            DrawRectangleRounded((Rectangle){ cx - 2.0f * a + t, cy - t, 2.0f * a - t, 2.0f * t }, 0.4f, 4, lit);
            DrawRectangleRounded((Rectangle){ cx, cy - t, 2.0f * a - t, 2.0f * t }, 0.4f, 4, lit);
            break; }
        case 6:   /* the Star glyph, as tall as the B / A circles, in their light gray */
            if (Rw_StarOk())
                DrawTextCodepoint(rwStarFont, RW_STAR_CP, (Vector2){ x, cy - 12.0f * k }, 24.0f * k,
                                  Fade((Color){ 232, 232, 232, 255 }, alpha));
            break;
        default: {
            const char *t = it[i].kind == 3 ? "+" : it[i].text;
            Vector2 m = MeasureTextEx(f, t, 21.0f * k, 0.0f);
            DrawTextEx(f, t, (Vector2){ x, cy - m.y * 0.5f }, 21.0f * k, 0.0f, ink);
            break; }
        }
        x += w;
    }
}

/* The texture of entry i (the live frame's, or a thumbnail's, loaded when it is not yet). */
static Texture2D Rw_EntryTex(int i, const uint8_t *base)
{
    int t = rw.entTex[i];
    if (t < 0) return rw.liveTex;
    if (rw.slotLoaded[t] != rw.ent[i]) {
        UpdateTextureRec(rw.slotTex[t], (Rectangle){ 0, 0, (float)rw.liveW, (float)rw.liveH },
                         base + rw.frameBytes * (1 + t));
        rw.slotLoaded[t] = rw.ent[i];
        SetTextureFilter(rw.slotTex[t], TEXTURE_FILTER_BILINEAR);
    }
    return rw.slotTex[t];
}

void Rewind_Draw(Font font, const char *capSuspend, const char *capRewind, const char *capSelect,
                 const char *capApply, const char *capBack)
{
    if (!rw.session) return;
    const float W = (float)GetScreenWidth(), H = (float)GetScreenHeight(), k = H / 720.0f;
    RewindLook look = RewindAnim_Look(&rw.anim);
    bool active = RewindAnim_Active(&rw.anim) && rw.texOk;
    const volatile RewindShm *s = rw.shm;
    if (active && s && rw.liveW && rw.liveH) {
        float pw = (float)rw.picW, ph = (float)rw.picH, aspect = pw / ph;
        float q = (1.0f - look.scale) / (1.0f - rewind_table[92 - REWIND_F0].scale);
        if (q > 1.0f) q = 1.0f;
        /* the shrunken game ends just above the panel (the reference: 0.95 of the screen height at its
         * 74.9% width), so a window taller than that shrinks a little further */
        float fit = 0.95f * H / ph;
        if (fit > 1.0f) fit = 1.0f;
        float sc = look.scale * (1.0f + (fit - 1.0f) * q);
        float w = pw * sc, h = ph * sc;
        float x = (float)rw.picX + pw * 0.5f - w * 0.5f, y = (float)rw.picY * (1.0f - q);
        bool point = rw.pixel && look.scale > 0.999f;
        if (point != rw.filterPoint) {
            SetTextureFilter(rw.liveTex, point ? TEXTURE_FILTER_POINT : TEXTURE_FILTER_BILINEAR);
            rw.filterPoint = point;
        }
        Rectangle src = { 0, 0, (float)rw.liveW, (float)rw.liveH };
        bool crt = rw.crtgeom && CrtGeom_Ready();
        const uint8_t *base = (const uint8_t *)rw.map + RW_HEAD;
        /* the chosen entry's picture (NOW: the live frame) */
        int selI = rw.entN > 0 ? (rw.idx >= 0 && rw.idx < rw.entN ? rw.idx : rw.entN - 1) : -1;
        Texture2D selTex = selI >= 0 ? Rw_EntryTex(selI, base) : rw.liveTex;
        if (RewindAnim_RealWindowShows(&rw.anim) == false) {
            if (crt) CrtGeom_Draw(selTex, src, (Rectangle){ x, y, w, h }, rw.scanlines, WHITE);
            else DrawTexturePro(selTex, src, (Rectangle){ x, y, w, h }, (Vector2){ 0, 0 }, 0.0f, WHITE);
        }
        if (rw.scanlines && !crt && look.scale > 0.9f && !RewindAnim_RealWindowShows(&rw.anim)) {
            /* Mednafen's scanlines (90%): the lower half of every source row, only while the
             * picture is close to its real size where the lines are still clean */
            float row = h / (float)rw.liveH, a = 0.9f * fminf(1.0f, (look.scale - 0.9f) / 0.1f);
            for (int r = 0; r < (int)rw.liveH; r++)
                DrawRectangle((int)x, (int)(y + ((float)r + 0.5f) * row), (int)w, (int)(row * 0.5f + 0.5f), Fade(BLACK, a));
        }
        /* gray panel */
        float top = look.panelTop * H;
        if (look.panelAlpha > 0.003f)
            DrawRectangle(0, (int)top, (int)W, (int)(H - top) + 1,
                          Fade((Color){ REWIND_PANEL_GRAY, REWIND_PANEL_GRAY, REWIND_PANEL_GRAY, 255 }, look.panelAlpha));
        /* thumbnails: the chosen frame centred, REWIND_STRIP_SIDE seconds before it on its left and REWIND_STRIP_SIDE
         * after it on its right, each the thumbnail nearest to its second (ahead of the game: a dim placeholder), the
         * farther ones fading; they slide right while rewinding and left while fast-forwarding. The whole strip
         * (2 * SIDE + 1 thumbnails) fits the screen width. */
        if (look.thumbAlpha > 0.003f) {
            float th = REWIND_THUMB_H * k * look.thumbScale, tw = th * aspect, gap = REWIND_GAP * k;
            float full = (2.0f * REWIND_STRIP_SIDE + 1.0f) * tw + 2.0f * REWIND_STRIP_SIDE * gap, margin = 8.0f * k;
            if (full > W - 2.0f * margin) {
                float f = (W - 2.0f * margin) / full;
                tw *= f; th *= f; gap *= f;
            }
            float step = tw + gap, cx = W * 0.5f, ty = top + REWIND_THUMB_DY * k;
            /* entry i sits ia - i slots left of the centre (older to the left, up to NOW on the right); a step
             * slides the strip one slot in REWIND_SNAP_SEC */
            float ia = Rewind_IdxAnim();
            for (int e = 0; e < rw.entN; e++) {
                float p = ia - (float)e;
                float a = RewindStrip_Alpha(p) * look.thumbAlpha;
                if (a <= 0.003f) continue;
                Rectangle dst = { RewindStrip_X(cx, step, p) - tw * 0.5f, ty, tw, th };
                DrawTexturePro(Rw_EntryTex(e, base), src, dst, (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, a));
            }
            float bw = 2.0f * k;
            Rectangle sel = { cx - tw * 0.5f, ty, tw, th };
            DrawRectangleRec((Rectangle){ sel.x - bw, sel.y - bw, sel.width + 2 * bw, sel.height + 2 * bw }, Fade(WHITE, look.thumbAlpha));
            if (selI >= 0) DrawTexturePro(selTex, src, sel, (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, look.thumbAlpha));
            else DrawRectangleRec(sel, Fade((Color){ 24, 24, 24, 255 }, look.thumbAlpha));
        }
    }
    if (!rw.showControls) return;
    float barH = REWIND_BAR_H * H, cy = H - barH * 0.5f, xr = W - 39.0f * k;
    if (!RewindAnim_Active(&rw.anim)) {   /* not rewinding: only the start-of-game caption */
        look.bar = look.cap1 = RewindAnim_StartAlpha(rw.startT);
        look.cap2 = 0.0f;
    } else if (rw.anim.f < (float)REWIND_FSPLIT) {   /* leaving or entering: caption 1 only if it was showing */
        look.bar *= rw.pressAlpha;
        look.cap1 *= rw.pressAlpha;
    }
    if (look.bar > 0.003f) DrawRectangle(0, (int)(H - barH), (int)W, (int)barH + 1, Fade(BLACK, look.bar));
    /* in play: ZR Suspend Menu, ZL (N64: Star) opens the rewind screen */
    const RwItem first[] = { { 2, NULL, 0 }, { 0, capSuspend, 9 }, { 1, NULL, 34 }, { 0, capRewind, 9 } };
    const RwItem firstN64[] = { { 2, NULL, 0 }, { 0, capSuspend, 9 }, { 6, NULL, 34 }, { 0, capRewind, 9 } };
    Rw_Row(font, k, rw.n64 ? firstN64 : first, 4, xr, cy, look.cap1);
    /* inside the screen: Left / Right choose (capSelect), A goes there, B back */
    const RwItem second[] = { { 7, NULL, 0 }, { 0, capSelect, 9 },
                              { 5, NULL, 34 }, { 0, capApply, 9 }, { 4, NULL, 34 }, { 0, capBack, 9 } };
    Rw_Row(font, k, second, 6, xr, cy, look.cap2);
}

#else   /* not Linux: no rewind */
void Rewind_Begin(const char *a, const char *b, bool c, bool d, bool e, bool f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; }
void Rewind_Reset(void) {}
void Rewind_End(void) {}
void Rewind_Frame(float dt, bool a, bool b, bool c, bool d, bool e, bool l, bool r) { (void)dt; (void)a; (void)b; (void)c; (void)d; (void)e; (void)l; (void)r; }
bool Rewind_MenuTap(void) { return false; }
bool Rewind_RequestOpen(void) { return false; }
bool Rewind_Session(void) { return false; }
bool Rewind_NeedsDraw(void) { return false; }
bool Rewind_LiveFrame(Texture2D *t, Rectangle *r) { (void)t; (void)r; return false; }
void Rewind_SetN64(bool on) { (void)on; }
void Rewind_SetTap(bool on) { (void)on; }
void Rewind_LocalSetOldest(bool any, uint32_t frame) { (void)any; (void)frame; }
uint32_t Rewind_LocalStopAt(void) { return 0; }
uint32_t Rewind_LocalStride(void) { return 60; }
void Rewind_SetStarFont(Font font) { (void)font; }
void Rewind_BeginLocal(bool a, bool b, bool c, bool d, Rectangle e, int fw, int fh)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)fw; (void)fh; }
bool Rewind_IsLocal(void) { return false; }
bool Rewind_HidesGame(void) { return false; }
void Rewind_LocalCtl(bool *p, bool *r, bool *f) { *p = *r = *f = false; }
unsigned Rewind_LocalHistory(void) { return 0; }
void Rewind_LocalPublish(const unsigned char *a, int w, int h, bool r) { (void)a; (void)w; (void)h; (void)r; }
void Rewind_LocalPublishCount(void) {}
bool Rewind_LocalPixelsDue(void) { return false; }
void Rewind_LocalShow(const unsigned char *a, int w, int h) { (void)a; (void)w; (void)h; }
void Rewind_SetLocalFps(double fps) { (void)fps; }
void Rewind_LocalClear(void) {}
void Rewind_Draw(Font f, const char *a, const char *b, const char *c, const char *d, const char *e)
{ (void)f; (void)a; (void)b; (void)c; (void)d; (void)e; }
#endif
#endif
#endif
#endif
