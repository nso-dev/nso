/* ctl_ui.h - the Controllers screen (the dock's controller icon), included by main.c.
 * Left: the keyboard, then only the pads connected now (player LEDs, the drawing of the pad's
 * type, its name, the battery when Linux reports one). Right: Change Grip/Order, Search for
 * Controllers, Button Mapping (Controller, Map Controller). A pad's type is found from the name it
 * reports (Ctrl_TypeOfName) against NSO's own system list; no match draws the dock's controller glyph.
 * Menus clamp at the first and last row (no wrap), as the rest of NSO; long lists scroll.
 * Bottom left: the main controller (player 1, else the pad that last moved the menus).
 * Every pad gets a gamepad mapping built from its own capabilities and taught buttons
 * (ctrl.h), so raylib reads any pad; a pad raylib still cannot read moves the menus
 * from /dev/input/js* (Ctl_RawEdge). Data and parsing are in ctrl.h; Bluetooth is BlueZ on the
 * system bus (bluez.h, a worker thread while the screen is open): the search list, pairing, and Y
 * on any listed pad removes it (after a confirmation). */
#include "ctrl.h"
#include "bluez.h"

#define CTL_PADS 16   /* raylib pads looked at: GLFW's 16 joysticks (raylib built with MAX_GAMEPADS 16) */

static CtrlDev ctlDev[CTRL_MAX];   /* js devices, js order */
static int ctlDevN;
static int ctlPadDev[CTL_PADS] = { -1, -1, -1, -1 };    /* raylib pad -> ctlDev, -1 none */
static int ctlPadPlayer[CTL_PADS];                      /* raylib pad -> player 1..4, 0 none */
static int ctlLearnJs[CTL_PADS] = { -1, -1, -1, -1 };   /* js seen pressed with the pad */
static bool ctlGuessed, ctlOrderSaved;
static CtrlDb ctlDb;
static double ctlNextScan;
static unsigned ctlPress[CTRL_MAX];
static double ctlJsHitT[CTRL_MAX], ctlPadHitT[CTL_PADS];
static bool ctlJsChecked[CTRL_MAX], ctlDevRaw[CTRL_MAX];   /* a press raylib did not see: menus from raw js */
static unsigned ctlJsSeq[CTRL_MAX];
static double ctlJsAnyT[CTRL_MAX], ctlPadAnyT[CTL_PADS];   /* any press (buttons, axes) per device / raylib pad */
static bool ctlRawDown[CTRL_MAX][CTRL_NAV_COUNT], ctlRawEdge[CTRL_NAV_COUNT];
static char ctlNavUid[96];   /* the device that last moved the menus */
static char ctlApplied[CTRL_MAX][1200];   /* mapping lines given to raylib, one per GUID */
static int ctlAppliedN;

enum { CTL_VIEW_MAIN = 0, CTL_VIEW_GRIP, CTL_VIEW_BT, CTL_VIEW_MAP, CTL_VIEW_TEACH };
enum { CTL_ROW_GRIP = 0, CTL_ROW_SEARCH, CTL_ROW_MAPPING, CTL_ROW_COUNT };
static bool ctlOpen;
static int ctlView, ctlRow;
static ScreenAnim ctlAnim;               /* open / close motion */
static int ctlViewShown = -1;            /* the view drawn; another one in ctlView starts a slide */
static int ctlGripSlot[CTL_PADS], ctlGripNext;
static char ctlMsg[160];
static double ctlMsgUntil;
/* Motion (drawing only; input never waits for it) */
static int ctlViewPrev = -1, ctlViewDir = 1;   /* the view sliding out; +1 forward (new from the right), -1 back */
static float ctlViewT = 1.0f;                  /* 0..1 through the slide */
static double ctlOpenAt, ctlPulseAt = -10.0, ctlConfirmAt = -10.0, ctlGripAt[CTRL_PLAYERS + 1];
static int ctlPulseView = -1;
static double ctlTileAt[CTL_PADS];             /* when each raylib pad connected (its tile pops in) */
static bool ctlTileWas[CTL_PADS], ctlTileBase;
static void Ctl_Pulse(void) { ctlPulseAt = GetTime(); ctlPulseView = ctlView; }   /* the press dip on the focus */

/* Bluetooth */
#define CTL_BT_MAX 16
static BtDev ctlBt[CTL_BT_MAX];
static int ctlBtN, ctlBtRow, ctlBtStep, ctlBtOp;
static bool ctlBtMissing, ctlBtBusy, ctlBtConfirm;
static int ctlBtConfirmRow = 1;          /* 0 Remove, 1 Cancel (the default) */
static char ctlBtName[64], ctlBtConfirmMac[18];
static unsigned ctlBtSeq;
static double ctlBtNextRead;

/* Button Mapping: 0 controller, 1 Map Controller */
enum { CTL_MAP_PAD = 0, CTL_MAP_TEACH, CTL_MAP_ROWS };
static int ctlMapTop, ctlBtTop;   /* first row drawn, when the list is longer than the screen */
#define CTL_TEACH_SEC 6.0
static int ctlMapRow, ctlMapPad;
static int ctlTeachJs = -1, ctlTeachStep, ctlTeachN;
static const CtrlStep *ctlTeachSteps;
static char ctlTeachUid[96], ctlTeachName[128], ctlTeachMap[CTRL_MAP_LEN];
static unsigned ctlTeachSeq;
static double ctlTeachUntil;
/* ---- data ---- */

static void Ctl_ApplyMappings(void);

static void Ctl_LoadDb(void) {
    char cfg[2112];
    Lang_ConfigPath(cfg, sizeof(cfg));
    char *text = Cfg_ReadAll(cfg);
    Ctrl_DbLoad(&ctlDb, text ? text : "");
    free(text);
}

static void Ctl_SaveDb(void) {
    char cfg[2112];
    Lang_ConfigPath(cfg, sizeof(cfg));
    if (!Ctrl_DbSave(&ctlDb, cfg)) fprintf(stderr, "NSO: cannot save %s\n", cfg);
    Ctl_ApplyMappings();
}

static const CtrlRec *Ctl_RecOf(int d) {
    return d >= 0 && d < ctlDevN ? Ctrl_DbFind(&ctlDb, ctlDev[d].uid, false) : NULL;
}

static int Ctl_TypeOfDev(int d);
/* What Map Controller taught device d; an N64-typed pad's C buttons made whole (Ctrl_CompleteC), so a
 * pad whose C buttons are a stick works with only one of each pair taught. */
static const char *Ctl_TaughtOf(int d) {
    static char done[CTRL_MAX][CTRL_MAP_LEN];
    const CtrlRec *r = Ctl_RecOf(d);
    if (!r) return "";
    if (d < 0 || d >= CTRL_MAX || Ctl_TypeOfDev(d) != CTRL_TYPE_N64) return r->map;
    Ctrl_CompleteC(r->map, done[d], sizeof(done[d]));
    return done[d];
}

/* The words a pad's name is matched with, from NSO's system list: for each system whose id is a pad
 * type (nes, snes, n64, gamecube) its id, its name and its playlist name without the maker prefix. */
#define CTL_WORDS_MAX 24
static CtrlWord ctlWords[CTL_WORDS_MAX];
static int ctlWordsN;

static void Ctl_WordsInit(void) {
    static bool done;
    if (done) return;
    done = true;
    for (int s = 0; s < SYSTEM_COUNT; s++) {
        const PlatformEntry *p = systems[s].platform;
        int t = Ctrl_TypeParse(p->id);
        const char *pl = Scrape_Playlist(p->id), *dash = pl ? strstr(pl, " - ") : NULL;
        const char *w[3] = { p->id, p->name, dash ? dash + 3 : pl };
        if (t <= CTRL_TYPE_GENERIC) continue;
        for (int i = 0; i < 3; i++) if (w[i] && w[i][0] && ctlWordsN < CTL_WORDS_MAX) ctlWords[ctlWordsN++] = (CtrlWord){ w[i], t };
    }
}

static int Ctl_TypeOfDev(int d) {
    Ctl_WordsInit();
    return d >= 0 && d < ctlDevN ? Ctrl_TypeOfName(ctlDev[d].name, ctlWords, ctlWordsN) : CTRL_TYPE_GENERIC;
}

/* Every connected pad's mapping (its capabilities + what was taught) to raylib, when it changed.
 * Two pads of one model share a GUID, so the first one's mapping is used for both. */
static void Ctl_ApplyMappings(void) {
    char line[1200];
    if (getenv("NSO_PAD_NOMAP")) return;   /* debug: raylib gets no mapping (tests the raw js menus) */
    for (int d = 0; d < ctlDevN; d++) {
        bool done = false;
        if (Ctrl_GlfwMapping(&ctlDev[d], Ctl_TaughtOf(d), line, sizeof(line)) <= 0) continue;
        for (int e = 0; e < d; e++)
            if (ctlDev[e].bus == ctlDev[d].bus && ctlDev[e].vendor == ctlDev[d].vendor && ctlDev[e].product == ctlDev[d].product
                && ctlDev[e].version == ctlDev[d].version) done = true;
        for (int i = 0; i < ctlAppliedN && !done; i++) {
            if (strncmp(ctlApplied[i], line, 32) != 0) continue;
            done = true;
            if (strcmp(ctlApplied[i], line) != 0) {
                SetGamepadMappings(line);
                Ctrl_Copy(ctlApplied[i], sizeof(ctlApplied[i]), line);
                fprintf(stderr, "NSO: pad %s (%s): %s\n", ctlDev[d].name, ctlDev[d].uid, line);
            }
        }
        if (done) continue;
        SetGamepadMappings(line);   /* also remaps a pad that is connected now */
        fprintf(stderr, "NSO: pad %s (%s): %s\n", ctlDev[d].name, ctlDev[d].uid, line);
        if (ctlAppliedN < CTRL_MAX) Ctrl_Copy(ctlApplied[ctlAppliedN++], sizeof(ctlApplied[0]), line);
        else Ctrl_Copy(ctlApplied[CTRL_MAX - 1], sizeof(ctlApplied[0]), line);
    }
}

/* A raylib pad that is a game controller. GLFW opens every evdev device with absolute axes it can read
 * (raylib then lists it), so on Linux a pad must also be one of the kernel's joystick devices (js,
 * ctlDev): its matched device. Without js devices (no Linux joystick support) every raylib pad counts. */
static bool Ctl_IsPad(int p) {
    if (p < 0 || p >= CTL_PADS || !IsGamepadAvailable(p)) return false;
#if defined(__linux__)
    return ctlPadDev[p] >= 0;
#else
    return true;
#endif
}

static void Ctl_Match(void) {
    const char *names[CTL_PADS];
    int saved[CTL_PADS], idx[CTL_PADS], rank[CTL_PADS], pl[CTL_PADS], n = 0;
    for (int p = 0; p < CTL_PADS; p++) names[p] = IsGamepadAvailable(p) ? GetGamepadName(p) : NULL;
    Ctrl_MatchPads(ctlDev, ctlDevN, names, CTL_PADS, ctlLearnJs, ctlPadDev, &ctlGuessed);
    ctlOrderSaved = false;
    for (int p = 0; p < CTL_PADS; p++) {   /* players: the controllers only, in their saved slots, else slot order */
        ctlPadPlayer[p] = 0;
        if (!Ctl_IsPad(p)) continue;
        const CtrlRec *r = ctlPadDev[p] >= 0 ? Ctrl_DbFind(&ctlDb, ctlDev[ctlPadDev[p]].uid, false) : NULL;
        saved[n] = r ? r->player : 0;
        if (saved[n]) ctlOrderSaved = true;
        rank[n] = n;
        idx[n++] = p;
    }
    Ctrl_AssignPlayers(saved, rank, n, pl);
    for (int i = 0; i < n; i++) ctlPadPlayer[idx[i]] = pl[i];
}

static void Ctl_Rescan(void) {
    int js[CTRL_MAX];
    char ids[CTRL_MAX][40];
    int n = JsPad_ListDevs(js, ids, CTRL_MAX);
    ctlDevN = Ctrl_Scan("/sys", js, ids, n, ctlDev);
    for (int p = 0; p < CTL_PADS; p++) {   /* a link to a js device that left is void */
        bool found = false;
        for (int d = 0; d < ctlDevN; d++) if (ctlDev[d].js == ctlLearnJs[p]) found = true;
        if (!found || !IsGamepadAvailable(p)) ctlLearnJs[p] = -1;
    }
    for (int d = 0; d < ctlDevN; d++) {
        static int seenJs[CTRL_MAX] = { -1, -1, -1, -1, -1, -1, -1, -1 };
        ctlPress[d] = JsPad_Presses(ctlDev[d].js);
        if (seenJs[d] != ctlDev[d].js) {   /* another device at this place: forget the old one's state */
            int kind, idx;
            seenJs[d] = ctlDev[d].js;
            ctlDevRaw[d] = ctlJsChecked[d] = false;
            ctlJsSeq[d] = JsPad_LastPress(ctlDev[d].js, &kind, &idx);
            for (int n = 0; n < CTRL_NAV_COUNT; n++) ctlRawDown[d][n] = false;
        }
    }
    Ctl_ApplyMappings();
    Ctl_Match();
}

/* Equal names: the pad pressed within 0.15 s of exactly one js device's press is that device. */
static void Ctl_Learn(void) {
    double now = GetTime();
    bool hit = false;
    for (int d = 0; d < ctlDevN; d++) {
        unsigned c = JsPad_Presses(ctlDev[d].js), seq;
        int kind, idx;
        if (c != ctlPress[d]) { ctlPress[d] = c; ctlJsHitT[d] = now; hit = true; }
        seq = JsPad_LastPress(ctlDev[d].js, &kind, &idx);
        if (seq != ctlJsSeq[d]) { ctlJsSeq[d] = seq; ctlJsAnyT[d] = now; ctlJsChecked[d] = false; }
    }
    for (int p = 0; p < CTL_PADS; p++) {
        static bool pushed[CTL_PADS];
        bool push;
        if (!IsGamepadAvailable(p)) continue;
        for (int b = 1; b <= GAMEPAD_BUTTON_RIGHT_THUMB; b++)
            if (IsGamepadButtonPressed(p, b)) { ctlPadHitT[p] = ctlPadAnyT[p] = now; hit = true; break; }
        push = fabsf(GetGamepadAxisMovement(p, GAMEPAD_AXIS_LEFT_X)) > 0.5f || fabsf(GetGamepadAxisMovement(p, GAMEPAD_AXIS_LEFT_Y)) > 0.5f;
        if (push && !pushed[p]) ctlPadAnyT[p] = now;
        pushed[p] = push;
    }
    /* a js press its raylib pad did not show within 0.3 s: raylib cannot read that pad, the menus
     * take it from js; one it did show: raylib can */
    for (int d = 0; d < ctlDevN; d++) {
        int pad = -1;
        if (ctlJsChecked[d] || ctlJsAnyT[d] <= 0.0 || now - ctlJsAnyT[d] < 0.3) continue;
        ctlJsChecked[d] = true;
        for (int p = 0; p < CTL_PADS; p++) if (ctlPadDev[p] == d && IsGamepadAvailable(p)) pad = p;
        ctlDevRaw[d] = pad < 0 || fabs(ctlPadAnyT[pad] - ctlJsAnyT[d]) > 0.3;
    }
    if (!hit || !ctlGuessed) return;
    for (int p = 0; p < CTL_PADS; p++) {
        int dj = -1, nd = 0, np = 0;
        if (now - ctlPadHitT[p] > 0.15) continue;
        for (int q = 0; q < CTL_PADS; q++) if (now - ctlPadHitT[q] <= 0.15) np++;
        for (int d = 0; d < ctlDevN; d++) if (now - ctlJsHitT[d] <= 0.15) { dj = ctlDev[d].js; nd++; }
        if (np == 1 && nd == 1 && ctlLearnJs[p] != dj) {
            for (int q = 0; q < CTL_PADS; q++) if (ctlLearnJs[q] == dj) ctlLearnJs[q] = -1;
            ctlLearnJs[p] = dj;
            Ctl_Match();
        }
    }
}

/* Menu edges from raw js for the pads raylib cannot read (no raylib pad, or presses it missed). */
static void Ctl_RawTick(void) {
    for (int n = 0; n < CTRL_NAV_COUNT; n++) ctlRawEdge[n] = false;
    for (int d = 0; d < ctlDevN; d++) {
        CtrlRaw nav[CTRL_NAV_COUNT];
        bool hasPad = false;
        for (int p = 0; p < CTL_PADS; p++) if (ctlPadDev[p] == d && IsGamepadAvailable(p)) hasPad = true;
        Ctrl_RawNav(&ctlDev[d].caps, Ctl_TaughtOf(d), nav);
        for (int n = 0; n < CTRL_NAV_COUNT; n++) {
            bool down = nav[n].kind && JsPad_DownOn(ctlDev[d].js, nav[n].kind, nav[n].idx);
            if (down && !ctlRawDown[d][n] && (ctlDevRaw[d] || !hasPad)) {
                ctlRawEdge[n] = true;
                Ctrl_Copy(ctlNavUid, sizeof(ctlNavUid), ctlDev[d].uid);
            }
            ctlRawDown[d][n] = down;
        }
    }
}

/* nsoNavPad: the raylib pad pressed (or its stick pushed) last; another one when it leaves. */
/* True for the frame the menu pad changed to a pad because of that pad's own press or push: that
 * input is the player's first move with it and must count (no settle, axes armed). */
static bool ctlNavByInput;

static void Ctl_NavTick(void) {
    static bool pushed[CTL_PADS];
    ctlNavByInput = false;
    for (int p = 0; p < CTL_PADS; p++) {
        bool press = false, push;
        if (!Ctl_IsPad(p)) { pushed[p] = false; continue; }
        for (int b = 1; b <= GAMEPAD_BUTTON_RIGHT_THUMB && !press; b++) press = IsGamepadButtonPressed(p, b);
        push = fabsf(GetGamepadAxisMovement(p, GAMEPAD_AXIS_LEFT_X)) > 0.5f || fabsf(GetGamepadAxisMovement(p, GAMEPAD_AXIS_LEFT_Y)) > 0.5f;
        if (press || (push && !pushed[p])) {
            if (nsoNavPad != p) ctlNavByInput = true;
            nsoNavPad = p;
            if (ctlPadDev[p] >= 0) Ctrl_Copy(ctlNavUid, sizeof(ctlNavUid), ctlDev[ctlPadDev[p]].uid);
        }
        pushed[p] = push;
    }
    if (!Ctl_IsPad(nsoNavPad)) {   /* player 1's controller, else the first one; none: a free slot (reads nothing) */
        int pick = -1;
        for (int p = 0; p < CTL_PADS && pick < 0; p++) if (Ctl_IsPad(p) && ctlPadPlayer[p] == 1) pick = p;
        for (int p = 0; p < CTL_PADS && pick < 0; p++) if (Ctl_IsPad(p)) pick = p;
        for (int p = 0; p < CTL_PADS && pick < 0; p++) if (!IsGamepadAvailable(p)) pick = p;
        nsoNavPad = pick >= 0 ? pick : 0;
    }
    padMapNavPad = nsoNavPad;
}

static bool Ctl_RawEdge(int nav) { return nav >= 0 && nav < CTRL_NAV_COUNT && ctlRawEdge[nav]; }

/* A menu action: edge (raylib's pad, the system map's js bindings) or this module's raw js edge,
 * which can see the same press a frame apart; one press within 0.15 s counts once. */
static bool Ctl_NavOnce(int nav, bool edge) {
    static double last[CTRL_NAV_COUNT];
    double now = GetTime();
    if (nav < 0 || nav >= CTRL_NAV_COUNT || !(edge || Ctl_RawEdge(nav)) || now - last[nav] < 0.15) return false;
    last[nav] = now;
    return true;
}

/* The main controller's device: player 1's pad when an order is saved, else the one that last
 * moved the menus, else nsoNavPad's. -1: no pad. */
static int Ctl_MainDev(void) {
    if (ctlOrderSaved) {
        for (int p = 0; p < CTL_PADS; p++) if (Ctl_IsPad(p) && ctlPadPlayer[p] == 1 && ctlPadDev[p] >= 0) return ctlPadDev[p];
    }
    for (int d = 0; d < ctlDevN; d++) if (ctlNavUid[0] && !strcmp(ctlDev[d].uid, ctlNavUid)) return d;
    return Ctl_IsPad(nsoNavPad) ? ctlPadDev[nsoNavPad] : (ctlDevN > 0 ? 0 : -1);
}

/* Every frame: the device list about once a second (sysfs reads), press links, menu pads. */
static void Ctl_Tick(void) {
    static bool loaded;
    static unsigned slots;
    unsigned now = 0;
    if (!loaded) {
        loaded = true;
        Ctl_LoadDb();
        if (!GetGamepadName(CTL_PADS - 1))   /* raylib's MAX_GAMEPADS: GetGamepadName is NULL past it */
            fprintf(stderr, "NSO: raylib has fewer than %d gamepad slots (MAX_GAMEPADS); controllers past them are not seen\n", CTL_PADS);
    }
    for (int p = 0; p < CTL_PADS; p++) if (IsGamepadAvailable(p)) now |= 1u << p;
    if (now != slots) { slots = now; ctlNextScan = 0.0; }   /* a raylib pad came or left: match it now */
    if (GetTime() >= ctlNextScan) {
        int main;
        ctlNextScan = GetTime() + 1.0;
        Ctl_Rescan();
        main = Ctl_MainDev();
        N64Pad_PreferJs(main >= 0 ? ctlDev[main].js : -1);
    }
    Ctl_Learn();
    Ctl_NavTick();
    Ctl_RawTick();
}

static int Ctl_PlayerOfPad(int gp) {
    if (gp < 0 || gp >= CTL_PADS) return 0;
    return Ctl_IsPad(gp) ? ctlPadPlayer[gp] : 0;
}

/* The pad's level: its sysfs power_supply (ctrl.h), else BlueZ's Battery1 for its address (bluez.h,
 * while the screen is open); -1 unknown. */
static int Ctl_BatteryOfPad(int gp) {
    const CtrlDev *d;
    if (gp < 0 || gp >= CTL_PADS || ctlPadDev[gp] < 0) return -1;
    d = &ctlDev[ctlPadDev[gp]];
    return d->battery >= 0 ? d->battery : Bz_Battery(d->uniq);
}

static int Ctl_PadOfPlayer(int player) {
    for (int p = 0; p < CTL_PADS; p++) if (Ctl_IsPad(p) && ctlPadPlayer[p] == player) return p;
    return -1;
}

static int Ctl_DevOfPlayer(int player) {
    int p = Ctl_PadOfPlayer(player);
    return p >= 0 ? ctlPadDev[p] : -1;
}

static int Ctl_TypeOfPad(int gp) {
    return Ctl_IsPad(gp) ? Ctl_TypeOfDev(ctlPadDev[gp]) : CTRL_TYPE_GENERIC;
}

/* The first connected pad detected as an N64 one (-1 none): the N64 hint bar and notice. */
static int Ctl_N64Pad(void) {
    for (int p = 0; p < CTL_PADS; p++) if (Ctl_IsPad(p) && ctlPadDev[p] >= 0 && Ctl_TypeOfDev(ctlPadDev[p]) == CTRL_TYPE_N64) return p;
    return -1;
}

/* USB or Bluetooth, from the pad's sysfs bus. */
static NsoPadLink Ctl_LinkOfPad(int gp) {
    int d = gp >= 0 && gp < CTL_PADS ? ctlPadDev[gp] : -1;
    if (d < 0) return NSO_PAD_LINK_NONE;
    return ctlDev[d].bus == 0x05 ? NSO_PAD_LINK_BT : NSO_PAD_LINK_USB;
}

/* n64pad.h N64Pad_RightAxes: an N64-typed pad with taught C buttons. */
static bool Ctl_PadUsesCButtons(int gp) {
    int d = gp >= 0 && gp < CTL_PADS ? ctlPadDev[gp] : -1;
    return d >= 0 && Ctl_TypeOfDev(d) == CTRL_TYPE_N64 && Ctrl_HasCButtons(Ctl_TaughtOf(d));
}

/* The main pad's taught Star button (raw js), for the N64 rewind; false when none was taught. */
static bool Ctl_StarDown(void) {
    int d = Ctl_MainDev();
    char raw[16];
    CtrlRaw r;
    if (d < 0 || !Ctrl_MapGet(Ctl_TaughtOf(d), "star", raw, sizeof(raw))) return false;
    r = Ctrl_RawParse(raw);
    return r.kind && JsPad_DownOn(ctlDev[d].js, r.kind, r.idx);
}

/* The pad's Home / guide button, read from the raw js device (as Star is): what Map Controller taught
 * as "guide", else the button the kernel calls BTN_MODE. raylib only knows the guide button through the
 * mapping it was given, and a pad whose guide is not a raylib gamepad button never reaches it; the raw
 * js device sees every button. Any connected pad counts. */
static bool Ctl_GuideDown(void) {
    for (int d = 0; d < ctlDevN; d++) {
        char raw[16];
        CtrlRaw r = { 0, -1 };
        if (Ctrl_MapGet(Ctl_TaughtOf(d), "guide", raw, sizeof(raw))) r = Ctrl_RawParse(raw);
        if (!r.kind) {
            int b = Ctrl_JsButtonOf(&ctlDev[d].caps, CTRL_BTN_MODE);
            if (b >= 0) r = (CtrlRaw){ 1, b };
        }
        if (r.kind && JsPad_DownOn(ctlDev[d].js, r.kind, r.idx)) return true;
    }
    return false;
}

/* True once per press of Home / guide: the raylib guide button or the raw js one. */
static bool Ctl_GuidePressed(bool raylibPressed) {
    static bool was = false;
    bool down = Ctl_GuideDown(), edge = down && !was;
    was = down;
    return raylibPressed || edge;
}

/* SDL_GAMECONTROLLERCONFIG for an SDL port (env word N64PAD_SDL): the connected N64-typed pads
 * with taught C buttons; 0 when there is none. */
static int Ctl_SdlN64Config(char *out, size_t cap) {
    int o = 0;
    if (cap) out[0] = '\0';
    Ctl_Rescan();
    for (int d = 0; d < ctlDevN && (size_t)o < cap; d++)
        if (Ctl_TypeOfDev(d) == CTRL_TYPE_N64 && Ctrl_HasCButtons(Ctl_TaughtOf(d)))
            o += Ctrl_SdlN64Mapping(&ctlDev[d], Ctl_TaughtOf(d), out + o, cap - (size_t)o);
    return (size_t)o < cap ? o : (int)cap - 1;
}

/* The raylib pad of each player for the in-process games (embed.h): the controllers' players (saved
 * order, else slot order); -1 none. Ctl_EmbedPads rescans first (launch); Ctl_PlayerPads is per frame. */
static void Ctl_PlayerPads(int pads[4]) {
    for (int i = 0; i < 4; i++) pads[i] = Ctl_PadOfPlayer(i + 1);
}

static void Ctl_EmbedPads(int pads[4]) {
    Ctl_Rescan();
    Ctl_PlayerPads(pads);
}

/* Words appended at words[n] / buf + *used; the new count. */
static int Ctl_Append(int n, int k, char **words, char *buf, size_t *used) {
    if (k > 0) *used = (size_t)(words[n + k - 1] + strlen(words[n + k - 1]) + 1 - buf);
    return n + (k > 0 ? k : 0);
}

typedef struct { const CtrlCaps *caps; const char *taught; } CtlRawCtx;

static bool Ctl_RawOf(void *ctx, const char *sdl, bool onlyTaught, int *kind, int *idx) {
    const CtlRawCtx *c = ctx;
    CtrlRaw r = Ctrl_RawOfSdl(c->caps, c->taught, sdl, onlyTaught);
    *kind = r.kind;
    *idx = r.idx;
    return r.kind != 0;
}

/* A system's map for the pad of device d (-1: none), the one mapping of every system: a pad with
 * Map Controller done takes its buttons from it (over the system's own map, keys kept); a pad
 * without, and a system without a map of the player's own, takes the pad's default positions;
 * a system map the player made stays for a pad that was not mapped when it is the model it was
 * recorded on; another model takes its default positions under that map's keys (else no button of
 * it would reach the game). needLive: no pad (d -1) is not enough. false: nothing to hand to the emulator. */
static bool Ctl_LiveMap(const PadSys *sys, const PadSysMap *map, int d, bool needLive, PadSysMap *live) {
    PadSysMap probe = *map;
    bool otherModel = d >= 0 && map->custom && !PadMap_BindLive(&probe, ctlDev[d].joyId);   /* its js bindings are another pad's */
    if (d >= 0 && (Ctl_TaughtOf(d)[0] || !map->custom || otherModel)) {
        CtlRawCtx ctx = { &ctlDev[d].caps, Ctl_TaughtOf(d) };
        if (map->custom) *live = *map;
        else PadMap_Defaults(sys, live);
        PadMap_DeriveJs(sys, live, Ctl_RawOf, &ctx);
        Ctrl_Copy(live->joyId, sizeof(live->joyId), ctlDev[d].joyId);
        live->custom = true;
        return true;
    }
    if (!map->custom) return false;
    *live = *map;
    return d < 0 ? !needLive : PadMap_BindLive(live, ctlDev[d].joyId) || !needLive;
}

/* The map the games NSO runs itself read (embed.h) for the main pad; NULL: their built-in controls. */
static const PadSysMap *Ctl_GameMap(const PadSys *sys, const PadSysMap *map) {
    static PadSysMap live;
    int d = Ctl_MainDev();
    if (d >= 0 && Ctl_TaughtOf(d)[0] && Ctl_LiveMap(sys, map, d, false, &live)) return &live;
    return map->custom ? map : NULL;
}

/* Mednafen NES / SNES: player 1's map on port 1 (keyboard and pad), the same map on ports 2-4
 * for the other players' pads (pad only). No order saved: port 1 only, on the main pad. */
static int Ctl_MednafenWords(const PadSys *sys, const PadSysMap *map, char *buf, size_t cap, char **words, int max) {
    int n = 0;
    size_t used = 0;
    Ctl_Rescan();
    for (int p = 1; p <= 4; p++) {
        PadSysMap live;
        int d = p == 1 && !ctlOrderSaved ? Ctl_MainDev() : Ctl_DevOfPlayer(p);
        if (p > 1 && (!ctlOrderSaved || d < 0)) continue;
        if (!Ctl_LiveMap(sys, map, d, p > 1, &live)) continue;
        if (p > 1) for (int i = 0; i < PAD_MAX_BTN; i++) live.b[i].key = 0;
        n = Ctl_Append(n, PadMap_MednafenWordsPort(sys, &live, p, buf + used, cap - used, words + n, max - n),
                       words, buf, &used);
    }
    return n;
}

/* ---- screen state ---- */

static void Ctl_Message(const char *s) {
    Ctrl_Copy(ctlMsg, sizeof(ctlMsg), s);
    ctlMsgUntil = GetTime() + 4.0;
}

static void Ctl_BtStop(void) {
    Bz_Scan(false);
    ctlBtConfirm = false;
}

static void Ctl_BtStart(void) {
    ctlBtN = ctlBtRow = 0;
    ctlBtConfirm = false;
    ctlBtNextRead = 0.0;
    Bz_Op(NULL, NULL, &ctlBtSeq, NULL, 0);   /* only operations started from now are reported */
    Bz_Scan(true);
}

/* The worker's list and the state of a pairing / removal (a message when one ends). */
static void Ctl_BtPoll(void) {
    int result = 0;
    unsigned seq;
    if (GetTime() < ctlBtNextRead) return;
    ctlBtNextRead = GetTime() + 0.25;
    {
        char keep[18] = "";
        if (ctlBtRow < ctlBtN) Ctrl_Copy(keep, sizeof(keep), ctlBt[ctlBtRow].mac);
        ctlBtN = Bz_Devices(ctlBt, CTL_BT_MAX, &ctlBtMissing);
        ctlBtRow = 0;
        for (int i = 0; i < ctlBtN; i++) if (strcmp(ctlBt[i].mac, keep) == 0) ctlBtRow = i;
    }
    ctlBtOp = Bz_Op(&ctlBtStep, &result, &seq, ctlBtName, sizeof(ctlBtName));
    ctlBtBusy = ctlBtOp != BZ_OP_NONE && result == 0;
    if (seq != ctlBtSeq) {
        ctlBtSeq = seq;
        const char *msg = ctlBtOp == BZ_OP_REMOVE ? TextFormat(T(result > 0 ? S_CTL_BT_REMOVED : S_CTL_BT_REMOVE_FAIL), ctlBtName)
                                                  : TextFormat(T(result > 0 ? S_CTL_BT_OK : S_CTL_BT_FAIL), ctlBtName);
        if (result < 0) {   /* with BlueZ's reason */
            char why[128];
            Bz_OpError(why, sizeof(why));
            if (why[0]) msg = TextFormat("%s: %s", msg, why);
        }
        Ctl_Message(msg);
        ctlNextScan = 0.0;   /* the pad shows (or leaves) at once */
    }
}

/* The highlighted search row can be removed: any device BlueZ has, paired or not, in range or saved. */
static bool Ctl_BtRemovable(void) {
    return ctlView == CTL_VIEW_BT && !ctlBtConfirm && !ctlBtBusy && ctlBtRow < ctlBtN;
}

static void Ctl_Open(void) {
    Bz_Start();   /* battery levels; the search list when it opens */
    ctlOpen = true;
    ctlView = CTL_VIEW_MAIN;
    ctlViewShown = CTL_VIEW_MAIN;
    ctlViewT = 1.0f;
    ctlViewPrev = -1;
    ctlOpenAt = GetTime();
    ctlTileBase = false;
    ctlPulseAt = ctlConfirmAt = -10.0;
    ctlAnim.open = true;
    ctlRow = 0;
    ctlMsg[0] = '\0';
    ctlNextScan = 0.0;
    SetExitKey(KEY_NULL);   /* Esc is Back here */
}

static void Ctl_Close(void) {
    Ctl_BtStop();
    Bz_Stop();
    ctlOpen = false;
    SetExitKey(KEY_ESCAPE);
}

/* The connected pads in player order (raylib indexes); the count. */
static int Ctl_Pads(int out[CTL_PADS]) {
    int n = 0;
    for (int pl = 1; pl <= 4; pl++)
        for (int p = 0; p < CTL_PADS; p++)
            if (Ctl_IsPad(p) && Ctl_PlayerOfPad(p) == pl) { out[n++] = p; break; }
    for (int p = 0; p < CTL_PADS; p++) {   /* past 4 players: still listed */
        bool in = false;
        for (int i = 0; i < n; i++) if (out[i] == p) in = true;
        if (!in && Ctl_IsPad(p) && n < CTL_PADS) out[n++] = p;
    }
    return n;
}

/* The player a pad shows on the Controllers screen: in Change Grip/Order the slot it just took (0 = none
 * yet), else its player. */
static int Ctl_BarPlayer(int gp) {
    if (gp < 0 || gp >= CTL_PADS) return 0;
    return ctlOpen && ctlView == CTL_VIEW_GRIP ? ctlGripSlot[gp] : Ctl_PlayerOfPad(gp);
}

/* The bottom bar's pads: the connected pads left to right in player order. In Change Grip/Order the pads
 * that took a slot come first in that order, the others after them in their current order. */
static int Ctl_BarPads(int out[CTL_PADS]) {
    int base[CTL_PADS], n = Ctl_Pads(base), m = 0;
    if (!ctlOpen || ctlView != CTL_VIEW_GRIP) {
        for (int i = 0; i < n; i++) out[i] = base[i];
        return n;
    }
    for (int sl = 1; sl <= CTRL_PLAYERS; sl++)
        for (int i = 0; i < n; i++) if (ctlGripSlot[base[i]] == sl) out[m++] = base[i];
    for (int i = 0; i < n; i++) if (!ctlGripSlot[base[i]]) out[m++] = base[i];
    return m;
}

/* The controller tips: every newly connected pad and every disconnected pad (any type) is queued, from
 * the same per-frame diff of the live pad list as the bottom bar (Ctl_Pads: raylib availability). Pads
 * already connected on the first check (startup) are only recorded. Each queued tip is shown for
 * PAD_NOTICE_SEC, one after another, in the order the changes were seen. */
static CtlTip ctlTipQ[CTL_PADS * 2];
static int ctlTipN;
static double ctlTipUntil;
static bool ctlTipBase, ctlTipShowing, ctlTipSeen[CTL_PADS];
static char ctlTipSeenName[CTL_PADS][128];
static int ctlTipSeenPlayer[CTL_PADS], ctlTipSeenType[CTL_PADS];

static int Ctl_TipType(int gp, const char *name) {
    int type = Ctl_TypeOfPad(gp);
    if (type == CTRL_TYPE_GENERIC) {   /* its js device is not matched: the type from the pad's name */
        Ctl_WordsInit();
        type = Ctrl_TypeOfName(name, ctlWords, ctlWordsN);
    }
    return type;
}

static void Ctl_TipQueue(const char *name, int player, int type, bool gone) {
    CtlTip *t;
    if (ctlTipN >= (int)(sizeof ctlTipQ / sizeof ctlTipQ[0])) return;
    t = &ctlTipQ[ctlTipN++];
    snprintf(t->name, sizeof t->name, "%s", name ? name : "");
    t->player = player;
    t->type = type;
    t->gone = gone;
}

static void Ctl_TipPush(int gp) {
    const char *name = Ctl_IsPad(gp) ? GetGamepadName(gp) : NULL;
    Ctl_TipQueue(name, Ctl_PlayerOfPad(gp), Ctl_TipType(gp, name), false);
}

static void Ctl_TipPoll(void) {
    int pads[CTL_PADS], n = Ctl_Pads(pads);
    bool now[CTL_PADS] = { false }, fresh[CTL_PADS] = { false }, left[CTL_PADS] = { false };
    const char *name[CTL_PADS] = { NULL };
    bool rescan = false;
    for (int i = 0; i < n; i++) {
        int p = pads[i];
        now[p] = true;
        name[p] = GetGamepadName(p);
    }
    for (int p = 0; p < CTL_PADS; p++) {
        bool renamed = now[p] && ctlTipSeen[p] && strcmp(name[p] ? name[p] : "", ctlTipSeenName[p]) != 0;
        if (now[p] != ctlTipSeen[p] || renamed) rescan = true;
        if (ctlTipSeen[p] && (!now[p] || renamed)) left[p] = true;    /* the pad that was in this slot left */
    }
    if (rescan) Ctl_Rescan();   /* match the pads to their devices now, for their player and type */
    n = Ctl_Pads(pads);         /* player order after the match */
    for (int i = 0; i < n; i++) {
        int p = pads[i];
        const char *nm = GetGamepadName(p) ? GetGamepadName(p) : "";
        if (!ctlTipSeen[p] || strcmp(nm, ctlTipSeenName[p]) != 0) fresh[p] = true;
    }
    if (ctlTipBase) {
        for (int p = 0; p < CTL_PADS; p++)   /* disconnects: what the slot showed while the pad was there */
            if (left[p]) Ctl_TipQueue(ctlTipSeenName[p], ctlTipSeenPlayer[p], ctlTipSeenType[p], true);
        for (int i = 0; i < n; i++)
            if (fresh[pads[i]]) Ctl_TipPush(pads[i]);
    }
    ctlTipBase = true;
    for (int p = 0; p < CTL_PADS; p++) {
        ctlTipSeen[p] = now[p];
        if (!now[p]) { ctlTipSeenName[p][0] = '\0'; continue; }
        if (fresh[p] || !ctlTipSeenName[p][0] || left[p]) {
            const char *nm = GetGamepadName(p) ? GetGamepadName(p) : "";
            snprintf(ctlTipSeenName[p], sizeof ctlTipSeenName[p], "%s", nm);
            ctlTipSeenType[p] = Ctl_TipType(p, nm);
        }
        ctlTipSeenPlayer[p] = Ctl_PlayerOfPad(p);   /* kept current while the pad is connected */
    }
}

/* The tip being shown (false: none). The next queued one starts when this one ends. */
static bool Ctl_TipCurrent(const CtlTip **out) {
    double now = GetTime();
    if (ctlTipShowing && now >= ctlTipUntil) {
        memmove(&ctlTipQ[0], &ctlTipQ[1], (size_t)(ctlTipN - 1) * sizeof ctlTipQ[0]);
        ctlTipN--;
        ctlTipShowing = false;
    }
    if (!ctlTipShowing && ctlTipN > 0) {
        ctlTipShowing = true;
        ctlTipUntil = now + (double)PAD_NOTICE_SEC;
    }
    if (!ctlTipShowing) return false;
    *out = &ctlTipQ[0];
    return true;
}

static void Ctl_GripFinish(void) {
    int pads[CTL_PADS], n = Ctl_Pads(pads), next = ctlGripNext;
    for (int i = 0; i < n; i++) if (!ctlGripSlot[pads[i]]) ctlGripSlot[pads[i]] = next++;
    for (int i = 0; i < ctlDb.n; i++) {   /* a pad not here keeps its slot unless one here took it */
        bool here = false;
        for (int j = 0; j < n; j++)
            if (ctlPadDev[pads[j]] >= 0 && strcmp(ctlDev[ctlPadDev[pads[j]]].uid, ctlDb.r[i].uid) == 0) here = true;
        for (int j = 0; j < n && !here; j++) if (ctlGripSlot[pads[j]] == ctlDb.r[i].player) ctlDb.r[i].player = 0;
    }
    for (int i = 0; i < n; i++) {
        int d = ctlPadDev[pads[i]];
        CtrlRec *r = d >= 0 ? Ctrl_DbFind(&ctlDb, ctlDev[d].uid, true) : NULL;
        if (!r) continue;
        r->player = ctlGripSlot[pads[i]];
        Ctrl_Copy(r->joyId, sizeof(r->joyId), ctlDev[d].joyId);
    }
    Ctl_SaveDb();
    Ctl_Match();
    ctlView = CTL_VIEW_MAIN;
    Sfx_Play(SFX_CLICK);
}

static void Ctl_GripInput(void) {
    if (IsKeyPressed(KEY_B) || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_A) || IsKeyPressed(KEY_ENTER)) {
        Ctl_GripFinish();
        return;
    }
    for (int p = 0; p < CTL_PADS; p++) {
        if (!Ctl_IsPad(p)) continue;
        if (ctlGripSlot[p]) {
            if (IsGamepadButtonPressed(p, NSO_BTN_B)) { Ctl_GripFinish(); return; }
            continue;
        }
        for (int b = 1; b <= GAMEPAD_BUTTON_RIGHT_THUMB; b++) {
            if (!IsGamepadButtonPressed(p, b)) continue;
            if (ctlGripNext <= CTRL_PLAYERS) { ctlGripAt[ctlGripNext] = GetTime(); ctlGripSlot[p] = ctlGripNext++; Sfx_Play(SFX_NAVIGATE); }
            break;
        }
    }
}

static void Ctl_TeachStart(int gp) {
    int d = gp >= 0 && gp < CTL_PADS ? ctlPadDev[gp] : -1, kind, idx;
    if (d < 0) return;
    JsPad_Open();
    JsPad_Update();
    ctlTeachJs = ctlDev[d].js;
    Ctrl_Copy(ctlTeachUid, sizeof(ctlTeachUid), ctlDev[d].uid);
    Ctrl_Copy(ctlTeachName, sizeof(ctlTeachName), ctlDev[d].name);
    ctlTeachN = Ctrl_TeachSteps(Ctl_TypeOfDev(d), &ctlTeachSteps);
    ctlTeachStep = 0;
    ctlTeachMap[0] = '\0';
    ctlTeachSeq = JsPad_LastPress(ctlTeachJs, &kind, &idx);
    ctlTeachUntil = GetTime() + CTL_TEACH_SEC;
    ctlView = CTL_VIEW_TEACH;
}

/* Map Controller: each prompt takes the pad's next press (raw js); none in CTL_TEACH_SEC skips it. */
static void Ctl_TeachInput(void) {
    int kind = 0, idx = 0;
    unsigned seq;
    if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE)) { ctlView = CTL_VIEW_MAP; Sfx_Play(SFX_CLICK); return; }
    seq = JsPad_LastPress(ctlTeachJs, &kind, &idx);
    if (seq != ctlTeachSeq) {
        char raw[16], used[16];
        bool dup = false;
        ctlTeachSeq = seq;
        snprintf(raw, sizeof(raw), kind == 1 ? "b%d" : kind == 2 ? "-a%d" : "+a%d", idx);
        for (int i = 0; i < ctlTeachStep && !dup; i++)
            dup = Ctrl_MapGet(ctlTeachMap, ctlTeachSteps[i].key, used, sizeof(used)) && !strcmp(used, raw);
        if (dup) return;   /* the button of an earlier prompt: a bounce, wait */
        Ctrl_MapPut(ctlTeachMap, sizeof(ctlTeachMap), ctlTeachSteps[ctlTeachStep].key, raw);
        ctlTeachStep++;
        ctlTeachUntil = GetTime() + CTL_TEACH_SEC;
        Sfx_Play(SFX_NAVIGATE);
    } else if (GetTime() >= ctlTeachUntil) {
        ctlTeachStep++;
        ctlTeachUntil = GetTime() + CTL_TEACH_SEC;
    }
    if (ctlTeachStep < ctlTeachN) return;
    {
        CtrlRec *r = Ctrl_DbFind(&ctlDb, ctlTeachUid, true);
        if (r) {
            Ctrl_Copy(r->map, sizeof(r->map), ctlTeachMap);
            for (int d = 0; d < ctlDevN; d++) if (!strcmp(ctlDev[d].uid, ctlTeachUid)) Ctrl_Copy(r->joyId, sizeof(r->joyId), ctlDev[d].joyId);
            Ctl_SaveDb();
        }
    }
    Ctl_Message(TextFormat(T(S_CTL_TEACH_DONE), ctlTeachName));
    ctlView = CTL_VIEW_MAP;
    Sfx_Play(SFX_CLICK);
}

/* One frame of input while the screen is open (the systems menu's arrows / A / B). */
static void Ctl_Input(bool up, bool down, bool left, bool right, bool ok, bool back) {
    int pads[CTL_PADS], np = Ctl_Pads(pads);
    back = back || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE);
    ok = ok || IsKeyPressed(KEY_ENTER);
    if (ctlView == CTL_VIEW_GRIP) { Ctl_GripInput(); return; }
    if (ctlView == CTL_VIEW_BT) {
        bool y = Ctl_NavOnce(CTRL_NAV_Y, IsKeyPressed(KEY_Y) || (IsGamepadAvailable(nsoNavPad) && IsGamepadButtonPressed(nsoNavPad, NSO_BTN_Y)));
        Ctl_BtPoll();
        if (ctlBtRow >= ctlBtN) ctlBtRow = ctlBtN > 0 ? ctlBtN - 1 : 0;
        if (ctlBtConfirm) {   /* Remove <pad>? Remove / Cancel */
            if (back) { ctlBtConfirm = false; Sfx_Play(SFX_CLICK); return; }
            if ((up && ctlBtConfirmRow > 0) || (down && ctlBtConfirmRow < 1)) { ctlBtConfirmRow = up ? 0 : 1; Sfx_Play(SFX_NAVIGATE); }
            if (ok) {
                ctlBtConfirm = false;
                Sfx_Play(SFX_CLICK);
                for (int i = 0; i < ctlBtN && ctlBtConfirmRow == 0; i++)
                    if (!strcmp(ctlBt[i].mac, ctlBtConfirmMac)) { Bz_Remove(&ctlBt[i]); ctlBtBusy = true; ctlBtOp = BZ_OP_REMOVE; Ctrl_Copy(ctlBtName, sizeof(ctlBtName), ctlBt[i].name); }
            }
            return;
        }
        if (back) { Ctl_BtStop(); ctlView = CTL_VIEW_MAIN; Sfx_Play(SFX_CLICK); return; }
        if (up && ctlBtRow > 0) { ctlBtRow--; Sfx_Play(SFX_NAVIGATE); }
        if (down && ctlBtRow < ctlBtN - 1) { ctlBtRow++; Sfx_Play(SFX_NAVIGATE); }
        if (y && Ctl_BtRemovable()) {
            Ctrl_Copy(ctlBtConfirmMac, sizeof(ctlBtConfirmMac), ctlBt[ctlBtRow].mac);
            ctlBtConfirm = true;
            ctlBtConfirmRow = 1;
            ctlConfirmAt = GetTime();
            Sfx_Play(SFX_CLICK);
            return;
        }
        if (ok && ctlBtRow < ctlBtN && !ctlBtBusy && !ctlBtMissing) {
            Ctrl_Copy(ctlBtName, sizeof(ctlBtName), ctlBt[ctlBtRow].name);
            ctlBtStep = BT_STEP_PAIR;
            ctlBtOp = BZ_OP_PAIR;
            ctlBtBusy = true;
            Bz_Pair(&ctlBt[ctlBtRow]);
            Ctl_Pulse();
            Sfx_Play(SFX_CLICK);
        }
        return;
    }
    if (ctlView == CTL_VIEW_TEACH) { Ctl_TeachInput(); return; }
    if (ctlView == CTL_VIEW_MAP) {
        int rows = CTL_MAP_ROWS, gp = np > 0 ? pads[ctlMapPad < np ? ctlMapPad : 0] : -1;
        if (ctlMapPad >= np) ctlMapPad = np > 0 ? np - 1 : 0;
        if (ctlMapRow > rows - 1) ctlMapRow = rows - 1;
        if (back) { ctlView = CTL_VIEW_MAIN; Sfx_Play(SFX_CLICK); return; }
        if (up && ctlMapRow > 0) { ctlMapRow--; Sfx_Play(SFX_NAVIGATE); }
        if (down && ctlMapRow < rows - 1) { ctlMapRow++; Sfx_Play(SFX_NAVIGATE); }
        if (ctlMapRow == CTL_MAP_PAD && np > 1 && (left || right)) {
            ctlMapPad = (ctlMapPad + (right ? 1 : -1) + np) % np;
            Sfx_Play(SFX_NAVIGATE);
        }
        if (ctlMapRow == CTL_MAP_TEACH && gp >= 0 && ok) { Sfx_Play(SFX_CLICK); Ctl_Pulse(); Ctl_TeachStart(gp); }
        return;
    }
    if (back) { Ctl_Close(); Sfx_Play(SFX_CLICK); return; }
    if (up && ctlRow > 0) { ctlRow--; Sfx_Play(SFX_NAVIGATE); }
    if (down && ctlRow < CTL_ROW_COUNT - 1) { ctlRow++; Sfx_Play(SFX_NAVIGATE); }
    if (!ok) return;
    Sfx_Play(SFX_CLICK);
    Ctl_Pulse();
    if (ctlRow == CTL_ROW_GRIP) {
        for (int p = 0; p < CTL_PADS; p++) ctlGripSlot[p] = 0;
        ctlGripNext = 1;
        ctlView = CTL_VIEW_GRIP;
    } else if (ctlRow == CTL_ROW_SEARCH) {
        ctlView = CTL_VIEW_BT;
        ctlBtTop = 0;
        Ctl_BtStart();
    } else {
        ctlView = CTL_VIEW_MAP;
        ctlMapRow = ctlMapTop = 0;
        ctlMapPad = 0;
    }
}

/* ---- drawing ---- */
/* The Switch 2 look: a dark system screen, a header (icon, title, rule) and a legend bar; the main view
 * splits the body (left: the console and the connected controllers; right: the actions); Change
 * Grip/Order is four player slots across the body, Search for Controllers a list of device cards.
 * Motion: the screen zooms and fades in from the home menu (and out back to it), a sub-view slides
 * sideways and cross-fades (forward: from the right, back: from the left), the focus frame glides
 * between rows and dips on a press, a controller pops into its tile or slot. Only the drawing moves:
 * input acts at once. */

#define CTL_OPEN_SEC    0.24f   /* home -> Controllers: zoom + fade in */
#define CTL_CLOSE_SEC   0.17f   /* back to home */
#define CTL_OPEN_SCALE  0.06f   /* grows from 94 % */
#define CTL_CLOSE_SCALE 0.04f   /* shrinks to 96 % */
#define CTL_SLIDE_SEC   0.26f   /* sub-view push / pop */
#define CTL_SLIDE_PX    80.0f   /* how far a sub-view slides (1080p) */
#define CTL_GLIDE_RATE  26.0f   /* focus frame: 1 - e^(-rate t) of the way */
#define CTL_PULSE_SEC   0.22f   /* the dip of the focus frame on a press */
#define CTL_POP_SEC     0.38f   /* a controller popping into its tile / slot */

static const Color CTL_CARD = { 44, 44, 44, 255 };
static const Color CTL_CARD_HI = { 54, 54, 54, 255 };   /* a filled player slot */
static const Color CTL_BADGE = { 64, 64, 64, 255 };
static const Color CTL_LINE = { 78, 78, 78, 255 };
static const Color CTL_SEP = { 96, 96, 96, 255 };    /* the right list's row lines, the pane divider */
static const Color CTL_BAT = { 220, 220, 220, 255 };
static const Color CTL_DIM = { 128, 128, 128, 255 };
static const Color CTL_GHOST = { 60, 60, 60, 255 };   /* an empty slot's pad */

typedef struct { bool on; int key; float x, y; } CtlGlide;
static CtlGlide ctlCur, ctlTileCur, ctlDlgCur;   /* the list's focus, Button Mapping's pad tile, the dialog */

static float Ctl_EaseOutBack(float x) {
    const float c1 = 1.70158f, c3 = c1 + 1.0f;
    float u = Anim_Clamp01(x) - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

/* How deep a view is: a slide goes forward (from the right) into a deeper one, back otherwise. */
static int Ctl_ViewDepth(int v) { return v == CTL_VIEW_MAIN ? 0 : v == CTL_VIEW_TEACH ? 2 : 1; }

/* The opening stagger: element i rises into place a moment after the one before it. */
static float Ctl_Rise(int i, float k) {
    float t = (float)(GetTime() - ctlOpenAt) - 0.03f * (float)i;
    return 22.0f * k * (1.0f - Anim_EaseOutCubic(t / 0.28f));
}

static void Ctl_PushScale(float cx, float cy, float s) {
    rlPushMatrix();
    rlTranslatef(cx, cy, 0.0f);
    rlScalef(s, s, 1.0f);
    rlTranslatef(-cx, -cy, 0.0f);
}

/* The focus of the live view glides to its target; a view sliding out (live false) keeps it still.
 * Another key (another list) starts it at the target. */
static Rectangle Ctl_Glide(CtlGlide *g, Rectangle t, bool live, int key) {
    float a;
    if (!live) return t;
    if (!g->on || g->key != key) { g->on = true; g->key = key; g->x = t.x; g->y = t.y; return t; }
    a = 1.0f - expf(-GetFrameTime() * CTL_GLIDE_RATE);
    g->x += (t.x - g->x) * a;
    g->y += (t.y - g->y) * a;
    if (fabsf(t.x - g->x) < 0.2f) g->x = t.x;
    if (fabsf(t.y - g->y) < 0.2f) g->y = t.y;
    return (Rectangle){ g->x, g->y, t.width, t.height };
}

/* Text cut to maxW with "..." */
static const char *Ctl_Fit(Font f, const char *s, float fs, float maxW) {
    static char buf[160];
    size_t n;
    Ctrl_Copy(buf, sizeof(buf), s ? s : "");
    if (MeasureTextEx(f, buf, fs, 0.0f).x <= maxW) return buf;
    for (n = strlen(buf); n > 0; n--) {
        while (n > 0 && ((unsigned char)buf[n] & 0xC0) == 0x80) n--;   /* whole UTF-8 characters */
        snprintf(buf + n, sizeof(buf) - n, "...");
        if (MeasureTextEx(f, buf, fs, 0.0f).x <= maxW) break;
        Ctrl_Copy(buf, sizeof(buf), s);
    }
    return buf;
}

/* The focus ring: the pastel ring turning (MenuBarRingGrad), a gap outside the shape (a rounded
 * rectangle of corner radius rad; rad = height / 2 is a row's stadium). Each size is a texture
 * recoloured each frame, like the dock's cursor; a few sizes are kept (a slide shows two views). */
typedef struct { Texture2D tex; Color *pix; float *ang, *a; int w, h; float rad; unsigned used; } CtlRing;
#define CTL_RINGS 4
static CtlRing ctlRing[CTL_RINGS];
static unsigned ctlRingClock;

static CtlRing *Ctl_RingGet(int w, int h, float rw, float rh, float rad, float gap, float th) {
    CtlRing *g = NULL;
    for (int i = 0; i < CTL_RINGS && !g; i++)
        if (ctlRing[i].tex.id && ctlRing[i].w == w && ctlRing[i].h == h && fabsf(ctlRing[i].rad - rad) < 0.5f) g = &ctlRing[i];
    if (!g) {
        g = &ctlRing[0];
        for (int i = 1; i < CTL_RINGS; i++) if (ctlRing[i].used < g->used) g = &ctlRing[i];
        if (g->tex.id) UnloadTexture(g->tex);
        free(g->pix); free(g->ang); free(g->a);
        *g = (CtlRing){ 0 };
        g->pix = calloc((size_t)w * (size_t)h, sizeof(Color));
        g->ang = calloc((size_t)w * (size_t)h, sizeof(float));
        g->a = calloc((size_t)w * (size_t)h, sizeof(float));
        if (!g->pix || !g->ang || !g->a) { free(g->pix); free(g->ang); free(g->a); *g = (CtlRing){ 0 }; return NULL; }
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {   /* distance outside the rounded shape */
                float px = (float)x + 0.5f - (float)w * 0.5f, py = (float)y + 0.5f - (float)h * 0.5f;
                float qx = fmaxf(fabsf(px) - (rw * 0.5f - rad), 0.0f), qy = fmaxf(fabsf(py) - (rh * 0.5f - rad), 0.0f);
                float d = sqrtf(qx * qx + qy * qy) - rad;
                g->a[y * w + x] = fminf(fmaxf(d - gap + 0.75f, 0.0f), 1.5f) / 1.5f * fminf(fmaxf(gap + th - d + 0.75f, 0.0f), 1.5f) / 1.5f;
                g->ang[y * w + x] = atan2f(py, px);
            }
        Image img = { g->pix, w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
        g->tex = LoadTextureFromImage(img);
        if (!g->tex.id) return NULL;
        SetTextureFilter(g->tex, TEXTURE_FILTER_BILINEAR);
        g->w = w;
        g->h = h;
        g->rad = rad;
    }
    g->used = ++ctlRingClock;
    return g;
}

static void Ctl_DrawRing(Rectangle r, float rad, float k, float alpha) {
    float gap = 5.0f * k, th = 5.0f * k, m = gap + th + 2.0f;
    int w = (int)ceilf(r.width + 2.0f * m), h = (int)ceilf(r.height + 2.0f * m);
    float ang0 = (float)GetTime() * 3.0f;
    CtlRing *g = Ctl_RingGet(w, h, r.width, r.height, fminf(rad, r.height * 0.5f), gap, th);
    if (!g) return;
    for (int i = 0; i < w * h; i++) {
        Color c = { 0, 0, 0, 0 };
        if (g->a[i] > 0.0f) { c = MenuBarRingGrad(g->ang[i] + ang0); c.a = (unsigned char)(g->a[i] * alpha * 255.0f + 0.5f); }
        g->pix[i] = c;
    }
    UpdateTexture(g->tex, g->pix);
    DrawTextureV(g->tex, (Vector2){ r.x + r.width * 0.5f - (float)w * 0.5f, r.y + r.height * 0.5f - (float)h * 0.5f }, WHITE);
}

/* The dip of a press on view's focus frame (1: none). */
static float Ctl_PulseScale(int view) {
    float u = (float)(GetTime() - ctlPulseAt) / CTL_PULSE_SEC;
    if (view != ctlPulseView || u < 0.0f || u >= 1.0f) return 1.0f;
    return 1.0f - 0.035f * sinf(u * PI);
}

/* The selection on a row: #4a4a4a fill and the ring, scaled s about its centre (the press dip). */
static void Ctl_DrawSelectS(Rectangle r, float k, float s) {
    bool scaled = s != 1.0f;
    if (scaled) Ctl_PushScale(r.x + r.width * 0.5f, r.y + r.height * 0.5f, s);
    DrawRectangleRounded(r, 1.0f, 24, MENU_BAR_CURSOR_FILL);
    Ctl_DrawRing(r, r.height * 0.5f, k, 1.0f);
    if (scaled) rlPopMatrix();
}

static void Ctl_DrawSelect(Rectangle r, float k) { Ctl_DrawSelectS(r, k, 1.0f); }

static void Ctl_DrawKeyboard(Rectangle a, Color c) {
    float w = a.width * 0.78f, h = w * 0.36f, x = a.x + (a.width - w) * 0.5f, y = a.y + (a.height - h) * 0.5f;
    float th = fmaxf(2.0f, w * 0.02f), kw = (w - th * 2.0f) / 12.0f;
    DrawRectangleRoundedLinesEx((Rectangle){ x, y, w, h }, 0.12f, 8, th, c);
    for (int row = 0; row < 3; row++)
        for (int i = 0; i < 11 - row; i++)
            DrawRectangleRec((Rectangle){ x + th * 2.0f + kw * ((float)i + (float)row * 0.5f) + kw * 0.12f,
                                          y + th * 2.0f + (float)row * h * 0.22f, kw * 0.76f, h * 0.15f }, c);
    DrawRectangleRec((Rectangle){ x + w * 0.28f, y + h * 0.74f, w * 0.44f, h * 0.12f }, c);
}

/* A generic pad: body with two grips, D-pad, four face buttons. */
static void Ctl_DrawPad(Rectangle a, Color c, Color bg) {
    float w = a.width * 0.8f, h = w * 0.5f, x = a.x + (a.width - w) * 0.5f, y = a.y + (a.height - h) * 0.5f;
    float u = w / 20.0f;
    DrawRectangleRounded((Rectangle){ x, y, w, h * 0.72f }, 0.6f, 12, c);
    DrawCircleV((Vector2){ x + w * 0.2f, y + h * 0.62f }, h * 0.36f, c);
    DrawCircleV((Vector2){ x + w * 0.8f, y + h * 0.62f }, h * 0.36f, c);
    DrawRectangleRec((Rectangle){ x + w * 0.2f - u * 2.0f, y + h * 0.36f - u * 0.6f, u * 4.0f, u * 1.2f }, bg);
    DrawRectangleRec((Rectangle){ x + w * 0.2f - u * 0.6f, y + h * 0.36f - u * 2.0f, u * 1.2f, u * 4.0f }, bg);
    for (int i = 0; i < 4; i++) {
        float bx = x + w * 0.8f + (i == 1 ? u * 1.6f : i == 3 ? -u * 1.6f : 0.0f);
        float by = y + h * 0.36f + (i == 0 ? -u * 1.6f : i == 2 ? u * 1.6f : 0.0f);
        DrawCircleV((Vector2){ bx, by }, u * 0.75f, bg);
    }
    DrawRectangleRounded((Rectangle){ x + w * 0.42f, y + h * 0.3f, w * 0.16f, u * 0.8f }, 1.0f, 6, bg);
}

/* The generic pad: the dock's controller glyph (nf-md-google_controller), else the drawn pad. */
static void Ctl_DrawGeneric(Rectangle a, Color c, Color bg) {
    float size = fminf(a.height * 1.3f, a.width * 0.8f);   /* the glyph has padding: about the other icons' size */
    Vector2 m;
    if (!menuBarFontLoaded) { Ctl_DrawPad(a, c, bg); return; }
    m = StatusMeasureCp(menuBarFont, MENU_BAR_CONTROLLERS, size);
    StatusDrawCp(menuBarFont, MENU_BAR_CONTROLLERS, a.x + (a.width - m.x) * 0.5f, a.y + a.height * 0.5f, size, c);
}

/* The drawing of a pad's type: assets/images/ui/pad-<type>.png (the dock's art), else the generic glyph. */
static Texture2D ctlTypeTex[CTRL_TYPE_COUNT];
static bool ctlTypeTried[CTRL_TYPE_COUNT];

static void Ctl_TypeTexLoad(int type) {
    if (type <= CTRL_TYPE_GENERIC || type >= CTRL_TYPE_COUNT || ctlTypeTried[type]) return;
    const char *path = GetDataPath(TextFormat("assets/images/ui/pad-%s.png", ctrlTypeKey[type]));
    ctlTypeTried[type] = true;
    if (FileExists(path)) {
        ctlTypeTex[type] = LoadTexture(path);
        if (ctlTypeTex[type].id) {
            GenTextureMipmaps(&ctlTypeTex[type]);
            SetTextureFilter(ctlTypeTex[type], TEXTURE_FILTER_TRILINEAR);
        }
    }
}

/* One scale for every pad picture in the box a: the pictures come from one sheet at one scale, so each
 * one fitted on its own (a wide, flat SNES pad grows until it fills the box) breaks their relative sizes.
 * The scale is the one that fits the largest picture of the set (widest and tallest of them). */
static float Ctl_TypeScale(Rectangle a) {
    float mw = 0.0f, mh = 0.0f;
    for (int t = CTRL_TYPE_GENERIC + 1; t < CTRL_TYPE_COUNT; t++) {
        Ctl_TypeTexLoad(t);
        if (!ctlTypeTex[t].id) continue;
        mw = fmaxf(mw, (float)ctlTypeTex[t].width);
        mh = fmaxf(mh, (float)ctlTypeTex[t].height);
    }
    if (mw <= 0.0f || mh <= 0.0f) return 1.0f;
    return fminf(a.width * 0.8f / mw, a.height * 0.9f / mh);
}

static void Ctl_DrawType(Rectangle a, int type, bool dim, Color bg) {
    Ctl_TypeTexLoad(type);
    if (type <= CTRL_TYPE_GENERIC || type >= CTRL_TYPE_COUNT || !ctlTypeTex[type].id) {
        Ctl_DrawGeneric(a, dim ? CTL_LINE : MENU_BAR_ICON_COL, bg);
        return;
    }
    Texture2D t = ctlTypeTex[type];
    float sc = Ctl_TypeScale(a);
    float w = (float)t.width * sc, h = (float)t.height * sc;
    DrawTexturePro(t, (Rectangle){ 0, 0, (float)t.width, (float)t.height },
                   (Rectangle){ a.x + (a.width - w) * 0.5f, a.y + (a.height - h) * 0.5f, w, h }, (Vector2){ 0 }, 0.0f,
                   dim ? Fade(WHITE, 0.35f) : WHITE);
}

static void Ctl_DrawLeds(float cx, float y, float sq, float g, int player) {
    float x0 = cx - (4.0f * sq + 3.0f * g) * 0.5f;
    for (int l = 0; l < 4; l++)
        DrawRectangleRec((Rectangle){ x0 + (float)l * (sq + g), y, sq, sq }, Nso_PadPlayerLedOn(player, l + 1) ? STATUS_LED_ON : STATUS_LED_OFF);
}

/* One pad picture at one scale for all types: source pixels x scale (the home bar: its N64 picture at
 * k), bottom-centred at (cx, bot). A type without a picture gets the generic glyph in a box of the N64
 * picture's size. */
static void Ctl_DrawTypeNative(float cx, float bot, float scale, int type, Color bg) {
    Ctl_TypeTexLoad(type);
    if (type > CTRL_TYPE_GENERIC && type < CTRL_TYPE_COUNT && ctlTypeTex[type].id) {
        Texture2D t = ctlTypeTex[type];
        float w = (float)t.width * scale, h = (float)t.height * scale;
        DrawTexturePro(t, (Rectangle){ 0, 0, (float)t.width, (float)t.height },
                       (Rectangle){ cx - w * 0.5f, bot - h, w, h }, (Vector2){ 0 }, 0.0f, WHITE);
        return;
    }
    Ctl_TypeTexLoad(CTRL_TYPE_N64);
    float w = (ctlTypeTex[CTRL_TYPE_N64].id ? (float)ctlTypeTex[CTRL_TYPE_N64].width : 78.0f) * scale;
    float h = (ctlTypeTex[CTRL_TYPE_N64].id ? (float)ctlTypeTex[CTRL_TYPE_N64].height : 75.0f) * scale;
    Ctl_DrawGeneric((Rectangle){ cx - w * 0.5f, bot - h, w, h }, MENU_BAR_ICON_COL, bg);
}

/* The bottom-left player bar, on every screen that has it (home, the Controllers screen): one mini pad
 * with its own player lights per connected pad, left to right in player order (Ctl_BarPads). The first
 * one is centred at cx0; the next follow it step apart. scale > 0: source pixels x scale for every
 * picture (home); 0: fitted into the box (boxW x boxH, bottom at bot) as on the Controllers screen. */
static void Ctl_DrawPlayerBar(float cx0, float bot, float boxW, float boxH, float step, float scale,
                              float ledGap, float sq, float g, Color bg) {
    int bp[CTL_PADS], bn = Ctl_BarPads(bp);
    for (int i = 0; i < bn; i++) {
        float cx = cx0 + (float)i * step;
        int type = Ctl_TypeOfPad(bp[i]);
        Ctl_DrawLeds(cx, bot - boxH - ledGap - sq, sq, g, Ctl_BarPlayer(bp[i]));
        if (scale > 0.0f) Ctl_DrawTypeNative(cx, bot, scale, type, bg);
        else Ctl_DrawType((Rectangle){ cx - boxW * 0.5f, bot - boxH, boxW, boxH }, type, false, bg);
    }
}

/* A pad's battery: a rounded outline with a nub on the right, filled to its level. */
static void Ctl_DrawBattery(float cx, float y, float k, int pct) {
    float w = 52.0f * k, h = 26.0f * k, th = fmaxf(1.0f, 2.5f * k), nubW = 4.0f * k, nubH = 11.0f * k;
    float x = cx - (w + nubW) * 0.5f, in = th + fmaxf(1.0f, 2.0f * k);
    float fw = (w - in * 2.0f) * (float)(pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100.0f;
    DrawRectangleRoundedLinesEx((Rectangle){ x, y, w, h }, 0.3f, 8, th, CTL_BAT);
    DrawRectangleRounded((Rectangle){ x + w, y + (h - nubH) * 0.5f, nubW, nubH }, 0.5f, 4, CTL_BAT);
    if (fw > 0.5f) DrawRectangleRounded((Rectangle){ x + in, y + in, fw, h - in * 2.0f }, 0.2f, 4, CTL_BAT);
}

/* A thin separator under a right-list row, inset from both sides. */
static void Ctl_DrawRowLine(Rectangle r, float gap, float k) {
    float ly = r.y + r.height + gap * 0.5f;
    DrawLineEx((Vector2){ r.x + 24.0f * k, ly }, (Vector2){ r.x + r.width - 24.0f * k, ly }, fmaxf(1.0f, 1.5f * k), CTL_SEP);
}

/* A row's text (the selection is drawn under it first, gliding on its own). */
static void Ctl_DrawRowText(Font f, Rectangle r, const char *s, const char *right, bool sel, float k) {
    float fs = 40.0f * k;
    Vector2 m = MeasureTextEx(f, s, fs, 0.0f);
    DrawTextEx(f, s, (Vector2){ r.x + 36.0f * k, r.y + (r.height - m.y) * 0.5f }, fs, 0.0f, sel ? WHITE : MENU_BAR_ICON_COL);
    if (right && right[0]) {
        Vector2 rm = MeasureTextEx(f, right, fs * 0.85f, 0.0f);
        DrawTextEx(f, right, (Vector2){ r.x + r.width - 36.0f * k - rm.x, r.y + (r.height - rm.y) * 0.5f },
                   fs * 0.85f, 0.0f, sel ? MENU_BAR_LABEL_COL : MENU_BAR_ICON_COL);
    }
}

/* A row with its selection under it, in place (the Updates screen). */
static void Ctl_DrawRow(Font f, Rectangle r, const char *s, const char *right, bool sel, float k) {
    if (sel) Ctl_DrawSelect(r, k);
    Ctl_DrawRowText(f, r, s, right, sel, k);
}

/* Small arrows when rows are hidden above / below the list. */
static void Ctl_DrawMore(float cx, float yTop, float yBottom, bool above, bool below, float k) {
    float s = 11.0f * k;
    if (above) DrawTriangle((Vector2){ cx - s, yTop }, (Vector2){ cx + s, yTop }, (Vector2){ cx, yTop - s * 1.3f }, MENU_BAR_ICON_COL);
    if (below) DrawTriangle((Vector2){ cx - s, yBottom }, (Vector2){ cx, yBottom + s * 1.3f }, (Vector2){ cx + s, yBottom }, MENU_BAR_ICON_COL);
}

/* The busy indicator: eight dots round a circle, the bright one going round. */
static void Ctl_DrawSpinner(float cx, float cy, float r) {
    float t = (float)GetTime();
    for (int i = 0; i < 8; i++) {
        float a = (float)i / 8.0f * 2.0f * PI, ph = t * 1.25f - (float)i / 8.0f;
        ph -= floorf(ph);
        DrawCircleV((Vector2){ cx + cosf(a) * r, cy + sinf(a) * r }, r * 0.24f, Fade(MENU_BAR_LABEL_COL, 0.22f + 0.78f * (1.0f - ph)));
    }
}

/* A connected pad's tile: player lights, its picture, its link (USB / Bluetooth) and battery, its name.
 * A pad that just connected pops in. gp -1: the keyboard. */
static void Ctl_DrawTile(Font f, Rectangle t, int gp, float k) {
    float fs = 34.0f * k * 0.8f, rnd = 40.0f * k / fminf(t.width, t.height), pop = 1.0f;
    Rectangle art = { t.x, t.y + 58.0f * k, t.width, 92.0f * k };   /* the player lights above it, link and battery below */
    if (gp >= 0) {
        float u = (float)(GetTime() - ctlTileAt[gp]) / CTL_POP_SEC;
        if (u >= 0.0f && u < 1.0f) pop = 0.82f + 0.18f * Ctl_EaseOutBack(u);
    }
    if (pop != 1.0f) Ctl_PushScale(t.x + t.width * 0.5f, t.y + t.height * 0.5f, pop);
    DrawRectangleRounded(t, rnd, 16, CTL_CARD);
    if (gp < 0) Ctl_DrawKeyboard(art, MENU_BAR_ICON_COL);
    else Ctl_DrawType(art, Ctl_TypeOfPad(gp), false, CTL_CARD);
    {
        const char *fit = Ctl_Fit(f, gp < 0 ? T(S_CTL_KEYBOARD) : GetGamepadName(gp), fs, t.width - 24.0f * k);
        Vector2 m = MeasureTextEx(f, fit, fs, 0.0f);
        DrawTextEx(f, fit, (Vector2){ t.x + (t.width - m.x) * 0.5f, t.y + 212.0f * k }, fs, 0.0f, WHITE);
    }
    if (gp >= 0) {
        NsoPadLink link = Ctl_LinkOfPad(gp);
        int bat = Ctl_BatteryOfPad(gp);
        const char *ls = link == NSO_PAD_LINK_BT ? "Bluetooth" : link == NSO_PAD_LINK_USB ? "USB" : NULL;
        float bfs = 19.0f * k, bh = 26.0f * k, lw = 0.0f, bw = bat >= 0 ? 56.0f * k : 0.0f, gap, x, y = t.y + 166.0f * k;
        Vector2 lm = { 0 };
        if (ls) { lm = MeasureTextEx(f, ls, bfs, 0.0f); lw = lm.x + 20.0f * k; }
        gap = lw > 0.0f && bw > 0.0f ? 12.0f * k : 0.0f;
        x = t.x + (t.width - (lw + gap + bw)) * 0.5f;
        Ctl_DrawLeds(t.x + t.width * 0.5f, t.y + 26.0f * k, 16.0f * k, 8.0f * k, Ctl_PlayerOfPad(gp));
        if (ls) {
            DrawRectangleRounded((Rectangle){ x, y, lw, bh }, 1.0f, 12, CTL_BADGE);
            DrawTextEx(f, ls, (Vector2){ x + 10.0f * k, y + (bh - lm.y) * 0.5f }, bfs, 0.0f, MENU_BAR_ICON_COL);
        }
        if (bat >= 0) Ctl_DrawBattery(x + lw + gap + 28.0f * k, y, k, bat);
    }
    if (pop != 1.0f) rlPopMatrix();
}

/* The left pane of the split views: the console (keyboard), a rule, the connected controllers. In
 * Button Mapping the controller being mapped has the focus ring (gliding as Left / Right changes it). */
static void Ctl_DrawShowcase(Font f, float sw, float sh, float k, int view, bool live) {
    int pads[CTL_PADS], np = Ctl_Pads(pads);
    float left = 96.0f * k, listX = sw - 96.0f * k - 640.0f * k;
    float tileW = 236.0f * k, tileH = 268.0f * k, tileGap = 28.0f * k, divX = listX - 56.0f * k, paneR = divX - 40.0f * k;
    float secTitle = 44.0f * k, secGap = 34.0f * k;   /* a section: its centred title, then its tiles */
    float row0 = 172.0f * k + secTitle, row1 = row0 + tileH + secGap * 2.0f + secTitle;
    DrawLineEx((Vector2){ divX, 184.0f * k }, (Vector2){ divX, sh - 144.0f * k }, fmaxf(1.0f, 1.5f * k), CTL_SEP);
    {   /* section titles, centred across the whole left pane; a line above the controllers */
        float lfs = 30.0f * k, secCx = divX * 0.5f;
        Vector2 m1 = MeasureTextEx(f, T(S_CTL_SEC_CONSOLE), lfs, 0.0f), m2 = MeasureTextEx(f, T(S_CTL_SEC_PADS), lfs, 0.0f);
        float sepY = row0 + tileH + secGap;
        StatusDrawText(f, T(S_CTL_SEC_CONSOLE), secCx - m1.x * 0.5f, row0 - secTitle * 0.55f, lfs, MENU_BAR_ICON_COL);
        DrawLineEx((Vector2){ left, sepY }, (Vector2){ paneR, sepY }, fmaxf(1.0f, 1.5f * k), CTL_SEP);
        StatusDrawText(f, T(S_CTL_SEC_PADS), secCx - m2.x * 0.5f, row1 - secTitle * 0.55f, lfs, MENU_BAR_ICON_COL);
    }
    for (int i = -1; i < np; i++) {
        int col = i < 0 ? 0 : i;
        Rectangle t = { left + (float)col * (tileW + tileGap), (i < 0 ? row0 : row1) + Ctl_Rise(i + 1, k), tileW, tileH };
        Ctl_DrawTile(f, t, i < 0 ? -1 : pads[i], k);
    }
    if ((view == CTL_VIEW_MAP || view == CTL_VIEW_TEACH) && np > 0) {
        int fi = ctlMapPad < np ? ctlMapPad : 0;
        Rectangle t = { left + (float)fi * (tileW + tileGap), row1, tileW, tileH };
        Ctl_DrawRing(Ctl_Glide(&ctlTileCur, t, live, 1), 20.0f * k, k, 1.0f);
    }
}

static void Ctl_DrawMainList(Font f, float k, float listX, float listW, float y, int view, bool live) {
    static const StrId rows[CTL_ROW_COUNT] = { S_CTL_GRIP, S_CTL_SEARCH, S_CTL_MAPPING };
    float rowH = 92.0f * k, rowGap = 48.0f * k;
    Rectangle r[CTL_ROW_COUNT];
    for (int i = 0; i < CTL_ROW_COUNT; i++) {
        r[i] = (Rectangle){ listX, y + (float)i * (rowH + rowGap) + Ctl_Rise(i + 1, k), listW, rowH };
        Ctl_DrawRowLine(r[i], rowGap, k);
    }
    Ctl_DrawSelectS(Ctl_Glide(&ctlCur, r[ctlRow], live, 1), k, Ctl_PulseScale(view));
    for (int i = 0; i < CTL_ROW_COUNT; i++) Ctl_DrawRowText(f, r[i], T(rows[i]), NULL, ctlRow == i, k);
}

static void Ctl_DrawMapList(Font f, float sh, float k, float listX, float listW, float y, bool live) {
    int pads[CTL_PADS], np = Ctl_Pads(pads), rows = CTL_MAP_ROWS, last;
    int gp = np > 0 ? pads[ctlMapPad < np ? ctlMapPad : 0] : -1, d = gp >= 0 ? ctlPadDev[gp] : -1;
    float rowH = 92.0f * k, rowGap = 48.0f * k, step = rowH + rowGap, avail = sh - 140.0f * k - y;
    char a[200];
    snprintf(a, sizeof(a), "‹ %s ›", gp >= 0 ? Ctl_Fit(f, GetGamepadName(gp), 34.0f * k, listW * 0.45f) : "-");
    Ctrl_ListTop(&ctlMapTop, ctlMapRow, rows, rowH, step, 0.0f, 1 << 20, avail);
    if (ctlMapRow >= ctlMapTop)
        Ctl_DrawSelectS(Ctl_Glide(&ctlCur, (Rectangle){ listX, y + (float)(ctlMapRow - ctlMapTop) * step, listW, rowH }, live, 2), k,
                        Ctl_PulseScale(CTL_VIEW_MAP));
    for (last = ctlMapTop; last < rows; last++) {
        float ry = y + (float)(last - ctlMapTop) * step;
        Rectangle r = { listX, ry, listW, rowH };
        if (ry - y + rowH > avail) break;
        Ctl_DrawRowLine(r, rowGap, k);
        if (last == CTL_MAP_PAD) Ctl_DrawRowText(f, r, T(S_CTL_MAP_CONTROLLER), a, ctlMapRow == last, k);
        else Ctl_DrawRowText(f, r, T(S_CTL_TEACH), T(d >= 0 && Ctl_TaughtOf(d)[0] ? S_CTL_TEACH_SET : S_CTL_TEACH_DEFAULT), ctlMapRow == last, k);
    }
    Ctl_DrawMore(listX + listW * 0.5f, y - 12.0f * k, sh - 128.0f * k, ctlMapTop > 0, last < rows, k);
}

static void Ctl_DrawTeach(Font f, float k, float listX, float listW, float y) {
    const char *label = ctlTeachStep < ctlTeachN ? ctlTeachSteps[ctlTeachStep].label : "";
    float fs = 34.0f * k, rowH = 92.0f * k, left01 = (float)((ctlTeachUntil - GetTime()) / CTL_TEACH_SEC);
    StatusDrawText(f, T(S_CTL_TEACH), listX, y + 20.0f * k, 40.0f * k, WHITE);
    StatusDrawText(f, Ctl_Fit(f, ctlTeachName, fs, listW), listX, y + 72.0f * k, fs, MENU_BAR_LABEL_COL);
    y += 150.0f * k;
    Ctl_DrawSelect((Rectangle){ listX, y, listW, rowH * 1.4f }, k);
    {
        const char *msg = TextFormat(T(S_CTL_TEACH_PRESS), label);
        Vector2 m = MeasureTextEx(f, msg, 52.0f * k, 0.0f);
        DrawTextEx(f, msg, (Vector2){ listX + (listW - m.x) * 0.5f, y + (rowH * 1.4f - m.y) * 0.5f }, 52.0f * k, 0.0f, WHITE);
    }
    y += rowH * 1.4f + 30.0f * k;
    DrawRectangleRounded((Rectangle){ listX, y, listW, 10.0f * k }, 1.0f, 8, CTL_CARD);
    DrawRectangleRounded((Rectangle){ listX, y, listW * fmaxf(0.0f, fminf(1.0f, left01)), 10.0f * k }, 1.0f, 8, MENU_BAR_ICON_COL);
    y += 40.0f * k;
    StatusDrawText(f, TextFormat("%d / %d", ctlTeachStep + 1 <= ctlTeachN ? ctlTeachStep + 1 : ctlTeachN, ctlTeachN), listX, y, fs, MENU_BAR_LABEL_COL);
    StatusDrawText(f, Ctl_Fit(f, T(S_CTL_TEACH_HINT), fs * 0.85f, listW), listX, y + 50.0f * k, fs * 0.85f, MENU_BAR_ICON_COL);
}

/* Change Grip/Order: the prompt, then the four player slots across the body. A pad pops into the slot
 * it takes (lights lit, its picture and name); the slot waiting for the next press breathes its ring. */
static void Ctl_DrawGripBody(Font f, float sw, float k) {
    int pads[CTL_PADS], np = Ctl_Pads(pads);
    bool asking = ctlGripNext <= CTRL_PLAYERS && ctlGripNext <= np;
    const char *prompt = asking ? TextFormat(T(S_CTL_GRIP_PROMPT), ctlGripNext) : T(S_CTL_GRIP_DONE);
    float cw = 320.0f * k, ch = 470.0f * k, gap = 40.0f * k, x0 = (sw - (cw * (float)CTRL_PLAYERS + gap * (float)(CTRL_PLAYERS - 1))) * 0.5f;
    float y0 = 350.0f * k, rad = 24.0f * k, rnd = 2.0f * rad / cw, now = (float)GetTime();
    {
        const char *p = Ctl_Fit(f, prompt, 44.0f * k, sw - 192.0f * k);
        Vector2 m = MeasureTextEx(f, p, 44.0f * k, 0.0f);
        StatusDrawText(f, p, (sw - m.x) * 0.5f, 236.0f * k + Ctl_Rise(0, k), 44.0f * k, WHITE);
        if (asking) {
            const char *h = Ctl_Fit(f, T(S_CTL_GRIP_DONE), 30.0f * k, sw - 192.0f * k);
            m = MeasureTextEx(f, h, 30.0f * k, 0.0f);
            StatusDrawText(f, h, (sw - m.x) * 0.5f, 290.0f * k + Ctl_Rise(0, k), 30.0f * k, MENU_BAR_ICON_COL);
        }
    }
    for (int s = 1; s <= CTRL_PLAYERS; s++) {
        Rectangle c = { x0 + (float)(s - 1) * (cw + gap), y0 + Ctl_Rise(s, k), cw, ch };
        Rectangle art = { c.x, c.y + 130.0f * k, c.width, 190.0f * k };
        int gp = -1;
        bool next = s == ctlGripNext;   /* the slot the next press takes: its ring breathes */
        for (int i = 0; i < np && gp < 0; i++) if (ctlGripSlot[pads[i]] == s) gp = pads[i];
        DrawRectangleRounded(c, rnd, 16, gp >= 0 ? CTL_CARD_HI : CTL_CARD);
        if (gp < 0 && !next) DrawRectangleRoundedLinesEx(c, rnd, 16, fmaxf(1.0f, 2.0f * k), CTL_LINE);
        {   /* the player number */
            const char *n = TextFormat("%d", s);
            Vector2 m = MeasureTextEx(f, n, 60.0f * k, 0.0f);
            StatusDrawText(f, n, c.x + (cw - m.x) * 0.5f, c.y + 70.0f * k, 60.0f * k, gp >= 0 ? WHITE : CTL_DIM);
        }
        if (gp >= 0) {
            float u = (now - (float)ctlGripAt[s]) / CTL_POP_SEC, pop = u >= 0.0f && u < 1.0f ? 0.6f + 0.4f * Ctl_EaseOutBack(u) : 1.0f;
            const char *name = Ctl_Fit(f, GetGamepadName(gp), 28.0f * k, cw - 32.0f * k);
            Vector2 m = MeasureTextEx(f, name, 28.0f * k, 0.0f);
            Ctl_PushScale(art.x + art.width * 0.5f, art.y + art.height * 0.5f, pop);
            Ctl_DrawType(art, Ctl_TypeOfPad(gp), false, CTL_CARD_HI);
            rlPopMatrix();
            StatusDrawText(f, name, c.x + (cw - m.x) * 0.5f, c.y + 350.0f * k, 28.0f * k, WHITE);
        } else {
            Ctl_DrawGeneric(art, next ? CTL_LINE : CTL_GHOST, CTL_CARD);
        }
        {   /* the slot's player lights: lit once a pad holds it */
            float sq = 20.0f * k, g = 10.0f * k, lx = c.x + (cw - (4.0f * sq + 3.0f * g)) * 0.5f, ly = c.y + ch - 64.0f * k;
            for (int l = 0; l < 4; l++) {
                bool on = Nso_PadPlayerLedOn(s, l + 1);
                Color col = on ? (gp >= 0 ? STATUS_LED_ON : CTL_DIM) : STATUS_LED_OFF;
                DrawRectangleRounded((Rectangle){ lx + (float)l * (sq + g), ly, sq, sq }, 0.3f, 6, col);
            }
        }
        if (next) Ctl_DrawRing(c, rad, k, 0.75f + 0.25f * sinf(now * 4.0f));
    }
}

/* Search for Controllers: title, the search state (with the busy dots), then the devices as cards;
 * none yet: a radar pulse round the controller glyph. */
static void Ctl_DrawSearchBody(Font f, float sw, float sh, float k, bool live) {
    float colW = fminf(1200.0f * k, sw - 192.0f * k), x = (sw - colW) * 0.5f, y = 196.0f * k, fs = 34.0f * k;
    const char *status = ctlBtMissing ? T(S_CTL_BT_MISSING)
                       : ctlBtBusy && ctlBtOp == BZ_OP_REMOVE ? TextFormat(T(S_CTL_BT_REMOVING), ctlBtName)
                       : ctlBtBusy ? TextFormat(T(ctlBtStep == BT_STEP_CONNECT ? S_CTL_BT_CONNECTING
                                                     : ctlBtStep == BT_STEP_TRUST ? S_CTL_BT_TRUSTING : S_CTL_BT_PAIRING), ctlBtName)
                       : T(S_CTL_BT_SCANNING);
    StatusDrawText(f, T(S_CTL_SEARCH), x, y + 30.0f * k + Ctl_Rise(0, k), 46.0f * k, WHITE);
    StatusDrawText(f, Ctl_Fit(f, status, fs, colW - 80.0f * k), x, y + 84.0f * k + Ctl_Rise(0, k), fs, MENU_BAR_LABEL_COL);
    if (!ctlBtMissing) Ctl_DrawSpinner(x + colW - 26.0f * k, y + 30.0f * k + Ctl_Rise(0, k), 18.0f * k);
    y += 136.0f * k;
    if (!ctlBtMissing && ctlBtN == 0) {
        float cx = sw * 0.5f, cy = y + 230.0f * k, t = (float)GetTime();
        Vector2 m = MeasureTextEx(f, T(S_CTL_BT_NONE), fs, 0.0f);
        for (int i = 0; i < 3; i++) {
            float u = t * 0.6f + (float)i / 3.0f;
            u -= floorf(u);
            DrawRing((Vector2){ cx, cy }, (60.0f + 150.0f * u) * k - 2.0f * k, (60.0f + 150.0f * u) * k, 0.0f, 360.0f, 64,
                     Fade(MENU_BAR_LABEL_COL, 0.55f * (1.0f - u)));
        }
        Ctl_DrawGeneric((Rectangle){ cx - 60.0f * k, cy - 40.0f * k, 120.0f * k, 80.0f * k }, MENU_BAR_ICON_COL, MENU_BG);
        StatusDrawText(f, T(S_CTL_BT_NONE), cx - m.x * 0.5f, cy + 250.0f * k, fs, MENU_BAR_ICON_COL);
        return;
    }
    {
        float bh = 84.0f * k, step = bh + 18.0f * k, avail = sh - 210.0f * k - y;
        int last;
        Ctrl_ListTop(&ctlBtTop, ctlBtRow, ctlBtN, bh, step, 0.0f, 1 << 20, avail);
        for (last = ctlBtTop; last < ctlBtN && Ctrl_RowOff(last - ctlBtTop, step, 0.0f, 1 << 20) + bh <= avail; last++)
            DrawRectangleRounded((Rectangle){ x, y + (float)(last - ctlBtTop) * step, colW, bh }, 1.0f, 24, CTL_CARD);
        if (ctlBtN > 0 && ctlBtRow >= ctlBtTop && ctlBtRow < last)
            Ctl_DrawSelectS(Ctl_Glide(&ctlCur, (Rectangle){ x, y + (float)(ctlBtRow - ctlBtTop) * step, colW, bh }, live, 3), k,
                            Ctl_PulseScale(CTL_VIEW_BT));
        for (int i = ctlBtTop; i < last; i++) {
            const char *st = ctlBt[i].connected ? T(S_CTL_BT_CONNECTED) : ctlBt[i].paired ? T(S_CTL_BT_PAIRED)
                           : !ctlBt[i].seen ? T(S_CTL_BT_SAVED) : "";   /* saved: BlueZ has it, nothing in range */
            Ctl_DrawRowText(f, (Rectangle){ x, y + (float)(i - ctlBtTop) * step, colW, bh },
                            Ctl_Fit(f, ctlBt[i].name, 40.0f * k, colW * 0.65f), st, i == ctlBtRow, k);
        }
        Ctl_DrawMore(x + colW * 0.5f, y - 10.0f * k, y + avail + 14.0f * k, ctlBtTop > 0, last < ctlBtN, k);
    }
}

/* What moves with a view: everything between the header rule and the legend rule. */
static void Ctl_DrawBody(float sw, float sh, int view, bool live) {
    const float k = StatusHudK(sw, sh);
    Font f = slotFont.texture.id ? slotFont : GetFontDefault();
    float listX = sw - 96.0f * k - 640.0f * k, listW = 640.0f * k, top = 200.0f * k;
    if (view == CTL_VIEW_GRIP) { Ctl_DrawGripBody(f, sw, k); return; }
    if (view == CTL_VIEW_BT) { Ctl_DrawSearchBody(f, sw, sh, k, live); return; }
    Ctl_DrawShowcase(f, sw, sh, k, view, live);
    if (view == CTL_VIEW_MAP) Ctl_DrawMapList(f, sh, k, listX, listW, top, live);
    else if (view == CTL_VIEW_TEACH) Ctl_DrawTeach(f, k, listX, listW, top);
    else Ctl_DrawMainList(f, k, listX, listW, top, view, live);
}

/* What stays: the header, the legend bar (the pads in player order, B Back, A OK, Y Remove), the
 * message line, and the Remove dialog (it scales in over a dimmed screen). */
static void Ctl_DrawChrome(float sw, float sh) {
    const float k = StatusHudK(sw, sh);
    Font f = slotFont.texture.id ? slotFont : GetFontDefault();
    float left = 96.0f * k, fs = 34.0f * k;
    {   /* title */
        float x = left, midY = 96.0f * k;
        if (menuBarFontLoaded) x += StatusDrawCp(menuBarFont, MENU_BAR_CONTROLLERS, x, midY, 72.0f * k, WHITE) + 24.0f * k;
        StatusDrawText(f, T(S_CTL_TITLE), x, midY, 52.0f * k, WHITE);
        DrawLineEx((Vector2){ left * 0.5f, 160.0f * k }, (Vector2){ sw - left * 0.5f, 160.0f * k }, 2.0f * k, CTL_LINE);
    }
    if (ctlMsg[0] && GetTime() < ctlMsgUntil) {
        bool split = ctlView != CTL_VIEW_GRIP && ctlView != CTL_VIEW_BT;
        const char *m = Ctl_Fit(f, ctlMsg, fs, split ? 640.0f * k : sw - 192.0f * k);
        float mx = split ? sw - 96.0f * k - 640.0f * k : (sw - MeasureTextEx(f, m, fs, 0.0f).x) * 0.5f;
        StatusDrawText(f, m, mx, sh - (split ? 190.0f : 165.0f) * k, fs, MENU_BAR_LABEL_COL);
    }
    {   /* bottom bar: the pads (left); B Back, A OK */
        float midBot = sh - 61.0f * k, lfs = 44.0f * k, gs = 40.0f * k, x = sw - 97.0f * k;
        DrawLineEx((Vector2){ left * 0.5f, sh - 120.0f * k }, (Vector2){ sw - left * 0.5f, sh - 120.0f * k }, 2.0f * k, CTL_LINE);
        Ctl_DrawPlayerBar(left + 60.0f * k, sh - 16.0f * k, 120.0f * k, 76.0f * k, 120.0f * k + 28.0f * k, 0.0f,
                          5.0f * k, 11.0f * k, 6.0f * k, MENU_BG);
        x -= MeasureTextEx(f, T(S_CTL_OK), lfs, 0.0f).x;
        StatusDrawText(f, T(S_CTL_OK), x, midBot, lfs, STATUS_INK);
        x -= 15.0f * k + StatusMeasureCp(f, STATUS_A_GLYPH, gs).x;
        StatusDrawCp(f, STATUS_A_GLYPH, x, midBot, gs, STATUS_INK);
        x -= 43.0f * k + MeasureTextEx(f, T(S_CTL_BACK), lfs, 0.0f).x;
        StatusDrawText(f, T(S_CTL_BACK), x, midBot, lfs, STATUS_INK);
        x -= 15.0f * k + StatusMeasureCp(f, 0x1F151, gs).x;
        StatusDrawCp(f, 0x1F151, x, midBot, gs, STATUS_INK);
        if (Ctl_BtRemovable()) {   /* Y Remove: on any search row */
            x -= 43.0f * k + MeasureTextEx(f, T(S_CTL_BT_REMOVE), lfs, 0.0f).x;
            StatusDrawText(f, T(S_CTL_BT_REMOVE), x, midBot, lfs, STATUS_INK);
            x -= 15.0f * k + StatusMeasureCp(f, 0x1F168, gs).x;
            StatusDrawCp(f, 0x1F168, x, midBot, gs, STATUS_INK);
        }
    }
    if (ctlView == CTL_VIEW_BT && ctlBtConfirm) {   /* Remove <pad>? in the power dialog's style */
        const float dfs = 44.0f * k, dRow = 72.0f * k, pad = 28.0f * k, pw = 640.0f * k, ph = pad * 2.0f + dRow * 3.0f;
        float px = (sw - pw) * 0.5f, py = (sh - ph) * 0.5f, u = Anim_EaseOutCubic((float)(GetTime() - ctlConfirmAt) / 0.18f);
        const char *ask = "?";
        for (int i = 0; i < ctlBtN; i++) if (!strcmp(ctlBt[i].mac, ctlBtConfirmMac)) ask = ctlBt[i].name;
        ask = Ctl_Fit(f, TextFormat(T(S_CTL_BT_REMOVE_ASK), ask), dfs * 0.85f, pw - pad * 2.0f);
        DrawRectangle(0, 0, (int)sw, (int)sh, Fade(BLACK, 0.5f * u));
        Ctl_PushScale(sw * 0.5f, sh * 0.5f, 0.92f + 0.08f * u);
        DrawRectangleRounded((Rectangle){ px, py, pw, ph }, 0.12f, 16, MENU_BG);
        DrawRectangleRoundedLinesEx((Rectangle){ px, py, pw, ph }, 0.12f, 16, fmaxf(1.0f, 1.5f * k), CTL_LINE);
        {
            Vector2 m = MeasureTextEx(f, ask, dfs * 0.85f, 0.0f);
            DrawTextEx(f, ask, (Vector2){ px + (pw - m.x) * 0.5f, py + pad + (dRow - m.y) * 0.5f }, dfs * 0.85f, 0.0f, WHITE);
        }
        Ctl_DrawSelect(Ctl_Glide(&ctlDlgCur, (Rectangle){ px + pad * 0.6f, py + pad + dRow * (float)(ctlBtConfirmRow + 1) + 4.0f * k,
                                                          pw - pad * 1.2f, dRow - 8.0f * k }, true, (int)fmod(ctlConfirmAt * 10.0, 1e6)), k);
        for (int i = 0; i < 2; i++) {
            float ry = py + pad + dRow * (float)(i + 1);
            const char *lab = T(i == 0 ? S_CTL_BT_REMOVE : S_PWR_CANCEL);
            Vector2 m = MeasureTextEx(f, lab, dfs, 0.0f);
            DrawTextEx(f, lab, (Vector2){ px + (pw - m.x) * 0.5f, ry + (dRow - m.y) * 0.5f }, dfs, 0.0f, ctlBtConfirmRow == i ? WHITE : MENU_BAR_ICON_COL);
        }
        rlPopMatrix();
    }
}

static bool Ctl_Sliding(void) { return ctlViewT < 1.0f && ctlViewPrev >= 0 && ctlViewPrev != ctlView; }

/* One frame of the screen. body: the live view already drawn (opaque, the screen's size) during a
 * slide, else NULL (it is drawn here). A slide: the old view moves out (forward: to the left) under the
 * new one, which moves in from the other side as it fades in over it. */
static void Ctl_DrawFrame(float sw, float sh, const Texture2D *body) {
    const float k = StatusHudK(sw, sh);
    DrawRectangle(0, 0, (int)sw, (int)sh, MENU_BG);
    if (Ctl_Sliding()) {
        float e = Anim_EaseOutCubic(ctlViewT), d = CTL_SLIDE_PX * k * (float)ctlViewDir;
        rlPushMatrix();
        rlTranslatef(-d * e, 0.0f, 0.0f);
        Ctl_DrawBody(sw, sh, ctlViewPrev, false);
        rlPopMatrix();
        if (body) {
            DrawTexturePro(*body, (Rectangle){ 0, 0, (float)body->width, -(float)body->height },
                           (Rectangle){ d * (1.0f - e), 0, sw, sh }, (Vector2){ 0, 0 }, 0.0f, Fade(WHITE, e));
        } else {   /* no offscreen target: the old view fades out, the new one slides in over it */
            DrawRectangle(0, (int)(162.0f * k), (int)sw, (int)(sh - 284.0f * k), Fade(MENU_BG, e));
            rlPushMatrix();
            rlTranslatef(d * (1.0f - e), 0.0f, 0.0f);
            Ctl_DrawBody(sw, sh, ctlView, true);
            rlPopMatrix();
        }
    } else {
        Ctl_DrawBody(sw, sh, ctlView, true);
    }
    Ctl_DrawChrome(sw, sh);
}

static void Ctl_Draw(float sw, float sh) { Ctl_DrawFrame(sw, sh, NULL); }

/* Once a frame: a view change starts its slide; a pad that connected while the screen is open pops in. */
static void Ctl_MotionTick(void) {
    if (ctlView != ctlViewShown) {
        ctlViewPrev = ctlViewShown;
        ctlViewDir = ctlViewShown >= 0 && Ctl_ViewDepth(ctlView) < Ctl_ViewDepth(ctlViewShown) ? -1 : 1;
        ctlViewShown = ctlView;
        ctlViewT = ctlViewPrev >= 0 ? 0.0f : 1.0f;
        ctlCur.on = false;
    } else {
        ctlViewT = Anim_Clamp01(ctlViewT + GetFrameTime() / CTL_SLIDE_SEC);
    }
    for (int p = 0; p < CTL_PADS; p++) {
        bool on = Ctl_IsPad(p);
        if (on && !ctlTileWas[p]) ctlTileAt[p] = ctlTileBase ? GetTime() : -10.0;
        ctlTileWas[p] = on;
    }
    ctlTileBase = true;
}

static RenderTexture2D ctlSsRt;     /* Ctl_Draw at 2x, shown bilinear: anti-aliased without MSAA */
static RenderTexture2D ctlBodyRt;   /* the live view at 2x during a slide */

/* Blits a full-screen menu drawn 2x into tex onto the screen. v: how much of it shows (screenanim.h).
 * Open: a plain copy (the screen is opaque, MENU_BG first, but alpha blending into the texture left
 * edges (text) below 1 alpha, which would let the menu under it show through). Opening / closing: it
 * fades, grows from 1 - scale and rises rise px (1080p); for those few frames normal blending is right. */
static void Screen_BlitAnimatedEx(Texture2D tex, int w, int h, float sw, float sh, float v, float scale, float rise)
{
    Rectangle src = { 0, 0, (float)w, -(float)h };
    if (v >= 1.0f) {
        rlSetBlendFactors(RL_ONE, RL_ZERO, RL_FUNC_ADD);
        BeginBlendMode(BLEND_CUSTOM);
        DrawTexturePro(tex, src, (Rectangle){ 0, 0, sw, sh }, (Vector2){ 0, 0 }, 0.0f, WHITE);
        EndBlendMode();
        return;
    }
    float sc = 1.0f - scale * (1.0f - v), dw = sw * sc, dh = sh * sc;
    float up = rise * StatusHudK(sw, sh) * (1.0f - v);
    DrawTexturePro(tex, src, (Rectangle){ (sw - dw) * 0.5f, (sh - dh) * 0.5f + up, dw, dh }, (Vector2){ 0, 0 }, 0.0f,
                   Fade(WHITE, v));
}

static void Screen_BlitAnimated(Texture2D tex, int w, int h, float sw, float sh, float v)
{
    Screen_BlitAnimatedEx(tex, w, h, sw, sh, v, SCREEN_ANIM_SCALE, SCREEN_ANIM_RISE);
}

static bool Ctl_RtEnsure(RenderTexture2D *rt, int w, int h) {
    if (rt->id && (rt->texture.width != w || rt->texture.height != h)) {
        UnloadRenderTexture(*rt);
        *rt = (RenderTexture2D){ 0 };
    }
    if (!rt->id) {
        *rt = LoadRenderTexture(w, h);
        if (rt->id) SetTextureFilter(rt->texture, TEXTURE_FILTER_BILINEAR);
    }
    return rt->id != 0;
}

/* Ctl_Draw supersampled 2x (as the home screen); opening zooms in from the home menu, closing zooms out. */
static void Ctl_DrawSmooth(float sw, float sh)
{
    int w = (int)sw * 2, h = (int)sh * 2;
    const Texture2D *body = NULL;
    float v;
    ctlAnim.open = ctlOpen;
    ScreenAnim_Step(&ctlAnim, GetFrameTime(), ctlOpen ? CTL_OPEN_SEC : CTL_CLOSE_SEC);
    if (!ScreenAnim_Drawn(&ctlAnim)) {
        if (ctlBodyRt.id) { UnloadRenderTexture(ctlBodyRt); ctlBodyRt = (RenderTexture2D){ 0 }; }
        return;
    }
    Ctl_MotionTick();
    v = ScreenAnim_Visible(&ctlAnim);
    if (uiInRt || w < 2 || h < 2 || !Ctl_RtEnsure(&ctlSsRt, w, h)) { if (ctlOpen) Ctl_Draw(sw, sh); return; }
    if (Ctl_Sliding() && Ctl_RtEnsure(&ctlBodyRt, w, h)) {
        BeginTextureMode(ctlBodyRt);
        ClearBackground(MENU_BG);
        rlPushMatrix();
        rlScalef(2.0f, 2.0f, 1.0f);
        Ctl_DrawBody(sw, sh, ctlView, true);
        rlPopMatrix();
        EndTextureMode();
        body = &ctlBodyRt.texture;
    }
    BeginTextureMode(ctlSsRt);
    ClearBackground((Color){ 0, 0, 0, 0 });
    rlPushMatrix();
    rlScalef(2.0f, 2.0f, 1.0f);
    Ctl_DrawFrame(sw, sh, body);
    rlPopMatrix();
    EndTextureMode();
    Screen_BlitAnimatedEx(ctlSsRt.texture, w, h, sw, sh, v, ctlOpen ? CTL_OPEN_SCALE : CTL_CLOSE_SCALE, 0.0f);
}
