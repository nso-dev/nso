/* theme.h - per-system controller themes. A system's game grid keeps the default look (red sidebar,
 * gray background) and the default sounds unless that system's official Nintendo controller is
 * connected; then only that system's menu uses its themed colors and its Mario sound set.
 * Themed sounds are files the user provides: assets/sounds/<system>/{move,select,back,start,edge}.{ogg,wav,mp3,flac}.
 * A missing file falls back to the default sound of that action. */
#ifndef NSO_THEME_H
#define NSO_THEME_H

#include <dirent.h>
#include <strings.h>

typedef enum { THEME_MOVE, THEME_SELECT, THEME_BACK, THEME_START, THEME_EDGE, THEME_SFX_COUNT } ThemeSfx;

static Color Theme_Color(const unsigned char c[4]) { return (Color){ c[0], c[1], c[2], c[3] }; }

/* Each system's theme colors come from that system's module descriptor (src/sysmod.h); NULL when
 * the system or its module library is missing. Order: the Theme_PadSystem() indices. */
#include "../sdk/nsomod.h"

static const NsomodThemeDesc *themeDefs[4];

static void Theme_LoadDefs(void) {
    static const char *const ids[4] = { "nes", "snes", "n64", "gamecube" };
    for (int i = 0; i < 4; i++) {
        const NsomodSystemDesc *d = SysMod_Find(ids[i]);
        themeDefs[i] = d ? d->theme : NULL;
    }
}
#define THEME_COUNT ((int)(sizeof themeDefs / sizeof themeDefs[0]))

static bool themeConnected[THEME_COUNT];
static double themeScanAt = -1.0;
static Sound themeSound[THEME_COUNT][THEME_SFX_COUNT];
static bool themeSoundTried[THEME_COUNT][THEME_SFX_COUNT];

static bool Theme_Contains(const char *s, const char *word) {
    size_t n = strlen(word);
    for (; *s; s++) if (!strncasecmp(s, word, n)) return true;
    return false;
}

/* Which system a pad is the official controller of, or -1. Nintendo's USB vendor is 0x057e;
 * product ids from the kernel hid-nintendo driver: SNES 0x2017, N64 0x2019, Switch 2 GameCube
 * 0x2073. The NES controllers are NES Joy-Cons and share the Joy-Con ids (0x2006 / 0x2007), so
 * they are told apart by "NES" in the name. The NSO Genesis pad reports 0x2017 over Bluetooth.
 * Without a vendor id, the name decides; any other vendor is never official (an 8BitDo N64 pad
 * also calls itself "N64 Controller"). */
static int Theme_PadSystem(unsigned vendor, unsigned product, const char *name) {
    if (vendor && vendor != 0x057e) return -1;
    if (vendor == 0x057e && product) {
        if (product == 0x2017) return Theme_Contains(name, "genesis") ? -1 : 1;
        if (product == 0x2019) return 2;
        if (product == 0x2073) return 3;
        if (product == 0x2006 || product == 0x2007) return Theme_Contains(name, "nes") ? 0 : -1;
        return -1;
    }
    if (Theme_Contains(name, "snes controller")) return 1;
    if (Theme_Contains(name, "nes controller")) return 0;
    if (Theme_Contains(name, "n64 controller")) return 2;
    if (Theme_Contains(name, "gamecube controller") || Theme_Contains(name, "gamecub controller")) return 3;
    return -1;
}

static unsigned Theme_SysHex(const char *dev, const char *leaf) {
    char path[300], v[32] = "";
    snprintf(path, sizeof path, "/sys/class/input/%s/device/id/%s", dev, leaf);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(v, sizeof v, f)) v[0] = '\0';
    fclose(f);
    return (unsigned)strtoul(v, NULL, 16);
}

static void Theme_Scan(void) {
    memset(themeConnected, 0, sizeof themeConnected);
    DIR *d = opendir("/sys/class/input");
    if (d) {
        for (struct dirent *e = readdir(d); e; e = readdir(d)) {
            if (strncmp(e->d_name, "js", 2) && strncmp(e->d_name, "event", 5)) continue;
            if (strchr(e->d_name + 2, ':')) continue;   /* eventN sub-devices */
            char path[300], name[128] = "";
            snprintf(path, sizeof path, "/sys/class/input/%s/device/name", e->d_name);
            FILE *f = fopen(path, "r");
            if (f) { if (fgets(name, sizeof name, f)) name[strcspn(name, "\n")] = '\0'; fclose(f); }
            int s = Theme_PadSystem(Theme_SysHex(e->d_name, "vendor"), Theme_SysHex(e->d_name, "product"), name);
            if (s >= 0) themeConnected[s] = true;
        }
        closedir(d);
    }
    /* raylib names, for pads sysfs does not list with ids */
    for (int p = 0; p < 16; p++) {
        if (!IsGamepadAvailable(p)) continue;
        const char *nm = GetGamepadName(p);
        if (!nm) continue;
        int s = Theme_PadSystem(0, 0, nm);
        /* a name alone cannot tell an official N64 pad from a clone: only trust it for the others */
        if (s >= 0 && s != 2) themeConnected[s] = true;
    }
}

/* The theme of the system whose menu is showing, or -1 for the default look. */
static int Theme_Current(void) {
    double now = GetTime();
    if (themeScanAt < 0.0 || now - themeScanAt > 1.0) { Theme_Scan(); themeScanAt = now; }
    if (currentState == SYSTEMS || currentState == SPLASH) return -1;
    int mc = Modes_MenuColors();
    if (mc == 1) return -1;   /* Standard: always the default look and sounds */
    const char *id = ActiveSystem()->platform ? ActiveSystem()->platform->id : "";
    for (int i = 0; i < THEME_COUNT; i++)
        if ((mc == 2 || themeConnected[i]) && themeDefs[i] && !strcmp(themeDefs[i]->id, id)) return i;
    return -1;
}

#define THEME_FADE_SEC 0.35f
#define THEME_DARK_TEXT ((Color){ 0x50, 0x50, 0x50, 255 })

/* Each system fades independently between the default and its themed palette. */
static bool themeFadeInit;
static bool themeFadeOn[THEME_COUNT];
static float themeFadeFrom[THEME_COUNT], themeFadeT[THEME_COUNT];

static float Theme_FadeValue(int i) {
    float x = themeFadeT[i], to = themeFadeOn[i] ? 1.0f : 0.0f;
    if (x >= 1.0f) return to;
    float u = 1.0f - x;
    return themeFadeFrom[i] + (to - themeFadeFrom[i]) * (1.0f - u * u * u);
}

static int Theme_Shown(void);

static void Theme_Update(void) {
    Theme_Current();   /* refresh controller connections */
    float dt = GetFrameTime();
    for (int i = 0; i < THEME_COUNT; i++) {
        if (!themeFadeInit) {
            themeFadeOn[i] = themeConnected[i];
            themeFadeT[i] = 1.0f;
        } else {
            int shown = Theme_Shown();
            int mc = Modes_MenuColors();
            bool on = mc == 1 ? false : mc == 2 ? i == shown : themeConnected[i];
            if (themeFadeOn[i] == on) continue;
            themeFadeFrom[i] = Theme_FadeValue(i);
            themeFadeOn[i] = on;
            themeFadeT[i] = 0.0f;
        }
        if (themeFadeT[i] < 1.0f) {
            themeFadeT[i] = fminf(1.0f, themeFadeT[i] + dt / THEME_FADE_SEC);
        }
    }
    themeFadeInit = true;
}

/* The active system that supports a theme, connected or not; -1 otherwise. */
static int Theme_Shown(void) {
    Theme_Current();
    if (currentState == SYSTEMS || currentState == SPLASH) return -1;
    const char *id = ActiveSystem()->platform ? ActiveSystem()->platform->id : "";
    for (int i = 0; i < THEME_COUNT; i++)
        if (themeDefs[i] && !strcmp(themeDefs[i]->id, id)) return i;
    return -1;
}

static Color Theme_Blend(Color def, Color themed, int t) {
    float m = t < 0 ? 0.0f : Theme_FadeValue(t);
    return m <= 0.0f ? def : m >= 1.0f ? themed : ColorLerp(def, themed, m);
}

static Color Theme_Background(Color def) {
    int t = Theme_Shown();
    return t < 0 ? def : Theme_Blend(def, Theme_Color(themeDefs[t]->background), t);
}

static Color Theme_Sidebar(Color def) {
    int t = Theme_Shown();
    return t < 0 ? def : Theme_Blend(def, Theme_Color(themeDefs[t]->sidebar), t);
}

static Color Theme_Text(void) {
    int t = Theme_Shown();
    return t >= 0 && themeDefs[t]->light ? Theme_Blend(WHITE, THEME_DARK_TEXT, t) : WHITE;
}

static Color Theme_SelectedIcon(Color sidebar) {
    int t = Theme_Shown();
    return t >= 0 && themeDefs[t]->light ? Theme_Blend(GetColor(0xEE0010FF), WHITE, t) : sidebar;
}

static Color Theme_Border(Color def) {
    return Theme_Blend(def, (Color){ 0xE6, 0x00, 0x12, def.a }, Theme_Shown());
}

static Sound Theme_Load(int t, ThemeSfx s) {
    static const char *const slot[THEME_SFX_COUNT] = { "move", "select", "back", "start", "edge" };
    static const char *const ext[] = { "ogg", "wav", "mp3", "flac" };
    themeSoundTried[t][s] = true;
    if (!IsAudioDeviceReady()) { themeSoundTried[t][s] = false; return (Sound){ 0 }; }
    for (size_t e = 0; e < sizeof ext / sizeof ext[0]; e++) {
        const char *path = GetDataPath(TextFormat("assets/sounds/%s/%s.%s", themeDefs[t]->id, slot[s], ext[e]));
        if (!FileExists(path) || DirectoryExists(path)) continue;
        Sound snd = LoadSound(path);
        if (IsSoundValid(snd)) return snd;
    }
    return (Sound){ 0 };
}

/* Plays the current theme's sound for an action; false when there is none (use the default). */
static bool Theme_Play(ThemeSfx s) {
    int t = Theme_Current();
    if (t < 0) return false;
    if (!themeSoundTried[t][s]) themeSound[t][s] = Theme_Load(t, s);
    if (!IsSoundValid(themeSound[t][s])) return false;
    PlaySound(themeSound[t][s]);
    return true;
}

static void Theme_Unload(void) {
    for (int t = 0; t < THEME_COUNT; t++)
        for (int s = 0; s < THEME_SFX_COUNT; s++) {
            if (IsSoundValid(themeSound[t][s])) UnloadSound(themeSound[t][s]);
            themeSound[t][s] = (Sound){ 0 };
        }
}

#endif /* NSO_THEME_H */
