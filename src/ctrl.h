/* ctrl.h - data of the Controllers screen (main.c draws it): the connected pads, a stable id per
 * pad, the player order, each pad's taught buttons and type, battery levels and bluetoothctl's output.
 *
 * A pad's id is its Bluetooth address (sysfs uniq), else its USB port (sysfs phys) plus vendor and
 * product, so two identical pads keep apart. Nothing is known about any model: config/nso.cfg holds
 * what the player set, per pad:
 *   ctrl.<id>.player = 1..4                          the slot Change Grip/Order gave it
 *   ctrl.<id>.map    = dpup:b3,b:b1,...              Map Controller: raw js elements (bN, -aN, +aN)
 *   ctrl.<id>.joyid  = Mednafen's id when it was last seen
 * A pad's type (icon, teach prompts, N64 C buttons) is not saved: Ctrl_TypeOfName finds it from the name
 * the pad reports, against words the caller takes from NSO's own system list; no match is generic.
 * A pad's gamepad mapping (GLFW / SDL format) is built from its sysfs capabilities with the Linux
 * gamepad codes (BTN_SOUTH = bottom face button, ...), then the taught buttons on top.
 * Players: the connected pads with a slot come first, lowest slot first, then the rest in raylib
 * order; with no slot saved, player N is raylib pad N-1 as before.
 * Pure helpers, no raylib: unit-tested in ctrl_test.c on fake sysfs trees. */
#ifndef NSO_CTRL_H
#define NSO_CTRL_H

#include <ctype.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lang.h"

#define CTRL_MAX 8
#define CTRL_DB_MAX 32
#define CTRL_PLAYERS 4
#define CTRL_MAP_LEN 400
enum { CTRL_TYPE_GENERIC = 0, CTRL_TYPE_NES, CTRL_TYPE_SNES, CTRL_TYPE_N64, CTRL_TYPE_GC, CTRL_TYPE_COUNT };
static const char *const ctrlTypeKey[CTRL_TYPE_COUNT] = { "generic", "nes", "snes", "n64", "gamecube" };

/* Linux input codes (linux/input-event-codes.h, which clashes with raylib's KEY_*). */
enum {
    CTRL_BTN_MISC = 0x100, CTRL_BTN_JOYSTICK = 0x120, CTRL_BTN_SOUTH = 0x130, CTRL_BTN_EAST = 0x131,
    CTRL_BTN_NORTH = 0x133, CTRL_BTN_WEST = 0x134, CTRL_BTN_TL = 0x136, CTRL_BTN_TR = 0x137, CTRL_BTN_TL2 = 0x138,
    CTRL_BTN_TR2 = 0x139, CTRL_BTN_SELECT = 0x13a, CTRL_BTN_START = 0x13b, CTRL_BTN_MODE = 0x13c,
    CTRL_BTN_THUMBL = 0x13d, CTRL_BTN_THUMBR = 0x13e, CTRL_BTN_DPAD_UP = 0x220, CTRL_BTN_DPAD_DOWN = 0x221,
    CTRL_BTN_DPAD_LEFT = 0x222, CTRL_BTN_DPAD_RIGHT = 0x223, CTRL_KEY_MAX = 0x2ff,
    CTRL_ABS_X = 0, CTRL_ABS_Y = 1, CTRL_ABS_Z = 2, CTRL_ABS_RX = 3, CTRL_ABS_RY = 4, CTRL_ABS_RZ = 5,
    CTRL_ABS_HAT0X = 0x10, CTRL_ABS_HAT0Y = 0x11, CTRL_ABS_HAT3Y = 0x17, CTRL_ABS_MAX = 0x3f,
};

typedef struct { unsigned long long key[12], abs; } CtrlCaps;   /* sysfs capabilities/key and abs */

typedef struct {
    int js;                  /* N of /dev/input/jsN */
    char name[128], uniq[64], phys[128];
    char uid[96];            /* the config id */
    char joyId[40];          /* Mednafen's id, duplicates numbered as Mednafen does */
    unsigned bus, vendor, product, version;
    CtrlCaps caps;
    int battery;             /* 0..100, -1 when Linux reports none */
} CtrlDev;

typedef struct { char uid[96]; int player; char map[CTRL_MAP_LEN], joyId[40]; } CtrlRec;
typedef struct { CtrlRec r[CTRL_DB_MAX]; int n; } CtrlDb;

/* ---- ids ---- */

static inline void Ctrl_Copy(char *dst, size_t n, const char *src)
{
    size_t l = src ? strlen(src) : 0;
    if (!n) return;
    if (l >= n) l = n - 1;
    if (l) memcpy(dst, src, l);
    dst[l] = '\0';
}

/* 12 lower-case hex digits of a MAC ("AA:BB:CC:00:11:22"); false if s is not one or is all zero. */
static inline bool Ctrl_MacHex(const char *s, char out[13])
{
    int n = 0;
    bool nonzero = false;
    for (; s && *s; s++) {
        if (*s == ':' || *s == '-') continue;
        if (!isxdigit((unsigned char)*s) || n >= 12) return false;
        out[n] = (char)tolower((unsigned char)*s);
        if (out[n++] != '0') nonzero = true;
    }
    out[n] = '\0';
    return n == 12 && nonzero;
}

static inline unsigned Ctrl_IdField(const char *id, int field)
{
    char tmp[5];
    if (!id || strlen(id) != 32 || field < 0 || field > 5) return 0;
    memcpy(tmp, id + field * 4, 4);
    tmp[4] = '\0';
    return (unsigned)strtoul(tmp, NULL, 16);
}

/* The config id: MAC, else "<phys>-<vendor><product>" (non-alphanumerics as '-'), else "id-<joyId>". */
static inline void Ctrl_Uid(const char *uniq, const char *phys, const char *joyId, char *out, size_t n)
{
    char mac[13];
    if (!n) return;
    if (Ctrl_MacHex(uniq, mac)) { Ctrl_Copy(out, n, mac); return; }
    if (phys && phys[0]) {
        size_t o = 0;
        for (const char *p = phys; *p && o + 10 < n && o < 80; p++)
            out[o++] = isalnum((unsigned char)*p) ? (char)tolower((unsigned char)*p) : '-';
        snprintf(out + o, n - o, "-%04x%04x", Ctrl_IdField(joyId, 1), Ctrl_IdField(joyId, 2));
        return;
    }
    snprintf(out, n, "id-%.24s", joyId ? joyId : "");
}

/* Mednafen gives the second of two equal ids +1 in its low 64 bits (and so on), in js order. */
static inline void Ctrl_MednafenDupes(char ids[][40], int n)
{
    for (int i = 0; i < n; i++) {
        bool again = true;
        while (again) {
            again = false;
            for (int j = 0; j < i; j++) {
                if (strcmp(ids[j], ids[i]) != 0 || strlen(ids[i]) != 32) continue;
                unsigned long long lo = strtoull(ids[i] + 16, NULL, 16) + 1ULL;
                snprintf(ids[i] + 16, 17, "%016llx", lo);
                again = true;
                break;
            }
        }
    }
}

/* ---- sysfs ---- */

static inline bool Ctrl_ReadLine(const char *path, char *out, size_t n)
{
    FILE *f = fopen(path, "r");
    size_t l;
    if (!n) return false;
    out[0] = '\0';
    if (!f) return false;
    if (!fgets(out, (int)n, f)) out[0] = '\0';
    fclose(f);
    l = strlen(out);
    while (l && (out[l - 1] == '\n' || out[l - 1] == '\r' || out[l - 1] == ' ')) out[--l] = '\0';
    return true;
}

/* A power_supply capacity file: 0..100, else -1. */
static inline int Ctrl_ParseCapacity(const char *text)
{
    char *end = NULL;
    long v;
    if (!text) return -1;
    while (*text == ' ') text++;
    if (!isdigit((unsigned char)*text)) return -1;
    v = strtol(text, &end, 10);
    if (v < 0 || v > 100 || (*end && *end != '\n' && *end != ' ' && *end != '\r')) return -1;
    return (int)v;
}

static inline int Ctrl_CapacityIn(const char *dir)
{
    char path[1040], v[32];
    snprintf(path, sizeof(path), "%s/capacity", dir);
    return Ctrl_ReadLine(path, v, sizeof(v)) ? Ctrl_ParseCapacity(v) : -1;
}

/* s without ':' / '-', lower case, contains the 12-digit mac. */
static inline bool Ctrl_HasMac(const char *s, const char *mac)
{
    char b[512];
    size_t o = 0;
    for (; s && *s && o + 1 < sizeof(b); s++)
        if (*s != ':' && *s != '-') b[o++] = (char)tolower((unsigned char)*s);
    b[o] = '\0';
    return mac && mac[0] && strstr(b, mac) != NULL;
}

/* The battery of jsN: a power_supply under its HID device, else one in class/power_supply named
 * (or announcing in uevent) the pad's MAC. -1 when neither: the screen shows no battery. */
static inline int Ctrl_BatteryRead(const char *root, int js, const char *uniq)
{
    char dir[512], sub[1024], mac[13];
    DIR *d;
    struct dirent *e;
    int cap = -1;
    if (!root || !root[0]) root = "/sys";
    snprintf(dir, sizeof(dir), "%s/class/input/js%d/device/device/power_supply", root, js);
    if ((d = opendir(dir)) != NULL) {
        while (cap < 0 && (e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') continue;
            snprintf(sub, sizeof(sub), "%s/%s", dir, e->d_name);
            cap = Ctrl_CapacityIn(sub);
        }
        closedir(d);
        if (cap >= 0) return cap;
    }
    if (!Ctrl_MacHex(uniq, mac)) return -1;
    snprintf(dir, sizeof(dir), "%s/class/power_supply", root);
    if ((d = opendir(dir)) == NULL) return -1;
    while (cap < 0 && (e = readdir(d)) != NULL) {
        char ue[512] = "";
        if (e->d_name[0] == '.' || !strncmp(e->d_name, "BAT", 3) || !strncmp(e->d_name, "AC", 2)
            || !strncmp(e->d_name, "ADP", 3) || !strncmp(e->d_name, "ucsi", 4)) continue;
        snprintf(sub, sizeof(sub), "%s/%s/uevent", dir, e->d_name);
        {
            FILE *f = fopen(sub, "r");
            if (f) { size_t n = fread(ue, 1, sizeof(ue) - 1, f); ue[n] = '\0'; fclose(f); }
        }
        if (!Ctrl_HasMac(e->d_name, mac) && !Ctrl_HasMac(ue, mac)) continue;
        snprintf(sub, sizeof(sub), "%s/%s", dir, e->d_name);
        cap = Ctrl_CapacityIn(sub);
    }
    closedir(d);
    return cap;
}

static inline unsigned Ctrl_SysHex(const char *root, int js, const char *file)
{
    char path[512], v[32];
    snprintf(path, sizeof(path), "%s/class/input/js%d/device/%s", root, js, file);
    return Ctrl_ReadLine(path, v, sizeof(v)) ? (unsigned)strtoul(v, NULL, 16) : 0;
}

/* Hex words of a sysfs capabilities file (most significant first) into w[0..nw), w[0] lowest. */
static inline void Ctrl_CapsParse(const char *text, unsigned long long *w, int nw)
{
    unsigned long long tmp[16];
    int n = 0;
    const char *p = text;
    for (int i = 0; i < nw; i++) w[i] = 0;
    while (p && n < 16) {
        char *end;
        while (*p == ' ') p++;
        if (!isxdigit((unsigned char)*p)) break;
        tmp[n++] = strtoull(p, &end, 16);
        p = end;
    }
    for (int i = 0; i < n && i < nw; i++) w[i] = tmp[n - 1 - i];
}

/* The connected pads: js numbers and Mednafen ids (jspad.h JsPad_ListDevs, js order) plus sysfs
 * (root "/sys" or a test tree). Returns the count. */
static inline int Ctrl_Scan(const char *root, const int *js, char ids[][40], int n, CtrlDev *out)
{
    char tmp[CTRL_MAX][40], path[512];
    if (!root || !root[0]) root = "/sys";
    if (n > CTRL_MAX) n = CTRL_MAX;
    for (int i = 0; i < n; i++) Ctrl_Copy(tmp[i], sizeof(tmp[i]), ids[i]);
    Ctrl_MednafenDupes(tmp, n);
    for (int i = 0; i < n; i++) {
        CtrlDev *d = &out[i];
        memset(d, 0, sizeof(*d));
        d->js = js[i];
        Ctrl_Copy(d->joyId, sizeof(d->joyId), tmp[i]);
        snprintf(path, sizeof(path), "%s/class/input/js%d/device/name", root, js[i]);
        Ctrl_ReadLine(path, d->name, sizeof(d->name));
        snprintf(path, sizeof(path), "%s/class/input/js%d/device/uniq", root, js[i]);
        Ctrl_ReadLine(path, d->uniq, sizeof(d->uniq));
        snprintf(path, sizeof(path), "%s/class/input/js%d/device/phys", root, js[i]);
        Ctrl_ReadLine(path, d->phys, sizeof(d->phys));
        Ctrl_Uid(d->uniq, d->phys, ids[i], d->uid, sizeof(d->uid));
        d->battery = Ctrl_BatteryRead(root, js[i], d->uniq);
        d->bus = Ctrl_SysHex(root, js[i], "id/bustype");
        d->vendor = Ctrl_SysHex(root, js[i], "id/vendor");
        d->product = Ctrl_SysHex(root, js[i], "id/product");
        d->version = Ctrl_SysHex(root, js[i], "id/version");
        {
            char text[1100];
            unsigned long long absw[1] = { 0 };
            snprintf(path, sizeof(path), "%s/class/input/js%d/device/capabilities/key", root, js[i]);
            if (Ctrl_ReadLine(path, text, sizeof(text))) Ctrl_CapsParse(text, d->caps.key, 12);
            snprintf(path, sizeof(path), "%s/class/input/js%d/device/capabilities/abs", root, js[i]);
            if (Ctrl_ReadLine(path, text, sizeof(text))) Ctrl_CapsParse(text, absw, 1);
            d->caps.abs = absw[0];
        }
    }
    return n;
}

/* ---- capabilities -> gamepad mapping ---- */

static inline bool Ctrl_HasKey(const CtrlCaps *c, int code)
{
    return code >= 0 && code <= CTRL_KEY_MAX && ((c->key[code / 64] >> (code % 64)) & 1ULL);
}

static inline bool Ctrl_HasAbs(const CtrlCaps *c, int code)
{
    return code >= 0 && code <= CTRL_ABS_MAX && ((c->abs >> code) & 1ULL);
}

static inline bool Ctrl_IsHat(int code) { return code >= CTRL_ABS_HAT0X && code <= CTRL_ABS_HAT3Y; }

/* js (joydev) button n -> key code: BTN_JOYSTICK..KEY_MAX first, then BTN_MISC.. (-1 none). */
static inline int Ctrl_JsButtonCode(const CtrlCaps *c, int n)
{
    int j = 0;
    for (int code = CTRL_BTN_JOYSTICK; code <= CTRL_KEY_MAX; code++) if (Ctrl_HasKey(c, code) && j++ == n) return code;
    for (int code = CTRL_BTN_MISC; code < CTRL_BTN_JOYSTICK; code++) if (Ctrl_HasKey(c, code) && j++ == n) return code;
    return -1;
}

static inline int Ctrl_JsButtonOf(const CtrlCaps *c, int code)
{
    for (int n = 0; n < 96; n++) {
        int k = Ctrl_JsButtonCode(c, n);
        if (k < 0) break;
        if (k == code) return n;
    }
    return -1;
}

/* js axis n -> abs code (joydev counts hats as axes). */
static inline int Ctrl_JsAxisCode(const CtrlCaps *c, int n)
{
    int j = 0;
    for (int code = 0; code <= CTRL_ABS_MAX; code++) if (Ctrl_HasAbs(c, code) && j++ == n) return code;
    return -1;
}

static inline int Ctrl_JsAxisOf(const CtrlCaps *c, int code)
{
    int j = 0;
    if (!Ctrl_HasAbs(c, code)) return -1;
    for (int k = 0; k < code; k++) if (Ctrl_HasAbs(c, k)) j++;
    return j;
}

/* A key code's button number: GLFW counts BTN_MISC..KEY_MAX; SDL counts BTN_JOYSTICK..KEY_MAX, then
 * the codes below BTN_JOYSTICK. */
static inline int Ctrl_ButtonIndex(const CtrlCaps *c, int code, bool sdl)
{
    int j = 0;
    if (!Ctrl_HasKey(c, code)) return -1;
    if (!sdl) {
        for (int k = CTRL_BTN_MISC; k < code; k++) if (Ctrl_HasKey(c, k)) j++;
        return j;
    }
    if (code >= CTRL_BTN_JOYSTICK) {
        for (int k = CTRL_BTN_JOYSTICK; k < code; k++) if (Ctrl_HasKey(c, k)) j++;
        return j;
    }
    for (int k = CTRL_BTN_JOYSTICK; k <= CTRL_KEY_MAX; k++) if (Ctrl_HasKey(c, k)) j++;
    for (int k = 0; k < code; k++) if (Ctrl_HasKey(c, k)) j++;
    return j;
}

/* An abs code's axis number (hats are not axes in GLFW or SDL), or its hat number. */
static inline int Ctrl_AxisIndex(const CtrlCaps *c, int code)
{
    int j = 0;
    if (!Ctrl_HasAbs(c, code) || Ctrl_IsHat(code)) return -1;
    for (int k = 0; k < code; k++) if (Ctrl_HasAbs(c, k) && !Ctrl_IsHat(k)) j++;
    return j;
}

static inline int Ctrl_HatIndex(const CtrlCaps *c, int code)
{
    int j = 0;
    if (!Ctrl_HasAbs(c, code) || !Ctrl_IsHat(code)) return -1;
    for (int k = CTRL_ABS_HAT0X; k < code - (code - CTRL_ABS_HAT0X) % 2; k += 2)
        if (Ctrl_HasAbs(c, k) || Ctrl_HasAbs(c, k + 1)) j++;
    return j;
}

/* A mapping element for a key (sign 0) or an abs code (sign 0 whole axis, -1 / +1 one half):
 * "b3", "a1", "-a1", "h0.4". False when the pad has no such control. */
static inline bool Ctrl_Elem(const CtrlCaps *c, bool isKey, int code, int sign, bool sdl, char *out, size_t n)
{
    int i;
    if (isKey) {
        if ((i = Ctrl_ButtonIndex(c, code, sdl)) < 0) return false;
        snprintf(out, n, "b%d", i);
        return true;
    }
    if (Ctrl_IsHat(code)) {
        bool y = (code - CTRL_ABS_HAT0X) % 2 == 1;
        if ((i = Ctrl_HatIndex(c, code)) < 0 || !sign) return false;
        snprintf(out, n, "h%d.%d", i, y ? (sign < 0 ? 1 : 4) : (sign < 0 ? 8 : 2));
        return true;
    }
    if ((i = Ctrl_AxisIndex(c, code)) < 0) return false;
    snprintf(out, n, "%sa%d", sign < 0 ? "-" : sign > 0 ? "+" : "", i);
    return true;
}

/* A taught raw js element ("b2", "-a7", "+a0") as a mapping element. */
static inline bool Ctrl_RawElem(const CtrlCaps *c, const char *raw, bool sdl, char *out, size_t n)
{
    int sign = 0, code;
    if (!raw || !raw[0]) return false;
    if (raw[0] == '-' || raw[0] == '+') {
        sign = raw[0] == '-' ? -1 : 1;
        raw++;
    }
    if (!isdigit((unsigned char)raw[1])) return false;
    if (raw[0] == 'b' && !sign) {
        code = Ctrl_JsButtonCode(c, atoi(raw + 1));
        return code >= 0 && Ctrl_Elem(c, true, code, 0, sdl, out, n);
    }
    if (raw[0] != 'a' || !sign) return false;
    code = Ctrl_JsAxisCode(c, atoi(raw + 1));
    return code >= 0 && Ctrl_Elem(c, false, code, sign, sdl, out, n);
}

/* The value of key in a "key:value,key:value" list (map text), "" when absent. */
static inline bool Ctrl_MapGet(const char *map, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    const char *p = map;
    if (n) out[0] = '\0';
    while (p && *p) {
        const char *end = strchr(p, ','), *colon = strchr(p, ':');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (colon && colon < p + len && (size_t)(colon - p) == kl && !strncmp(p, key, kl)) {
            size_t vl = len - kl - 1;
            if (vl >= n) vl = n - 1;
            memcpy(out, colon + 1, vl);
            out[vl] = '\0';
            return vl > 0;
        }
        p = end ? end + 1 : NULL;
    }
    return false;
}

/* Sets key to value in the map text (replaces, else appends); an empty value removes it. */
static inline void Ctrl_MapPut(char *map, size_t cap, const char *key, const char *value)
{
    char out[1024] = "";
    size_t kl = strlen(key), o = 0;
    const char *p = map;
    while (p && *p) {
        const char *end = strchr(p, ',');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len && !(len > kl && p[kl] == ':' && !strncmp(p, key, kl)) && o + len + 2 < sizeof(out)) {
            memcpy(out + o, p, len);
            o += len;
            out[o++] = ',';
        }
        p = end ? end + 1 : NULL;
    }
    if (value && value[0]) o += (size_t)snprintf(out + o, sizeof(out) - o, "%s:%s,", key, value);
    if (o && out[o - 1] == ',') o--;
    out[o < sizeof(out) ? o : sizeof(out) - 1] = '\0';
    Ctrl_Copy(map, cap, out);
}

/* The mapping body a pad gets with nothing taught: the Linux gamepad codes by position (SDL a =
 * bottom = Nintendo B), else for a plain joystick its first buttons (b = first, a = second); the
 * D-pad from BTN_DPAD_*, else the first hat, else the first stick; the sticks from ABS_X/Y and
 * ABS_RX/RY (ABS_Z/RZ: triggers next to RX, else the right stick). */
static inline void Ctrl_DefaultBody(const CtrlCaps *c, bool sdl, char *out, size_t cap)
{
    static const struct { const char *k; int code; } keys[] = {
        { "a", CTRL_BTN_SOUTH }, { "b", CTRL_BTN_EAST }, { "x", CTRL_BTN_WEST }, { "y", CTRL_BTN_NORTH },
        { "leftshoulder", CTRL_BTN_TL }, { "rightshoulder", CTRL_BTN_TR }, { "lefttrigger", CTRL_BTN_TL2 },
        { "righttrigger", CTRL_BTN_TR2 }, { "back", CTRL_BTN_SELECT }, { "start", CTRL_BTN_START },
        { "guide", CTRL_BTN_MODE }, { "leftstick", CTRL_BTN_THUMBL }, { "rightstick", CTRL_BTN_THUMBR },
        { "dpup", CTRL_BTN_DPAD_UP }, { "dpdown", CTRL_BTN_DPAD_DOWN }, { "dpleft", CTRL_BTN_DPAD_LEFT },
        { "dpright", CTRL_BTN_DPAD_RIGHT },
    };
    static const char *const plain[] = { "b", "a", "y", "x", "leftshoulder", "rightshoulder", "back", "start" };
    char e[16];
    out[0] = '\0';
    if (Ctrl_HasKey(c, CTRL_BTN_SOUTH)) {
        for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
            if (Ctrl_Elem(c, true, keys[i].code, 0, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, keys[i].k, e);
    } else {
        for (int i = 0; i < 8; i++) {
            int code = Ctrl_JsButtonCode(c, i);
            if (code >= 0 && Ctrl_Elem(c, true, code, 0, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, plain[i], e);
        }
    }
    if (!Ctrl_HasKey(c, CTRL_BTN_DPAD_UP)) {
        int hy = Ctrl_HasAbs(c, CTRL_ABS_HAT0Y) ? CTRL_ABS_HAT0Y : CTRL_ABS_Y;
        int hx = Ctrl_HasAbs(c, CTRL_ABS_HAT0X) ? CTRL_ABS_HAT0X : CTRL_ABS_X;
        if (Ctrl_Elem(c, false, hy, -1, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "dpup", e);
        if (Ctrl_Elem(c, false, hy, 1, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "dpdown", e);
        if (Ctrl_Elem(c, false, hx, -1, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "dpleft", e);
        if (Ctrl_Elem(c, false, hx, 1, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "dpright", e);
    }
    if (Ctrl_Elem(c, false, CTRL_ABS_X, 0, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "leftx", e);
    if (Ctrl_Elem(c, false, CTRL_ABS_Y, 0, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "lefty", e);
    if (Ctrl_HasAbs(c, CTRL_ABS_RX)) {
        if (Ctrl_Elem(c, false, CTRL_ABS_RX, 0, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "rightx", e);
        if (Ctrl_Elem(c, false, CTRL_ABS_RY, 0, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "righty", e);
        if (Ctrl_Elem(c, false, CTRL_ABS_Z, 0, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "lefttrigger", e);
        if (Ctrl_Elem(c, false, CTRL_ABS_RZ, 0, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "righttrigger", e);
    } else {
        if (Ctrl_Elem(c, false, CTRL_ABS_Z, 0, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "rightx", e);
        if (Ctrl_Elem(c, false, CTRL_ABS_RZ, 0, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, "righty", e);
    }
}

/* The default body with the taught elements on top ("star" is NSO's own, not a mapping slot). */
static inline void Ctrl_Body(const CtrlCaps *c, const char *taught, bool sdl, char *out, size_t cap)
{
    const char *p = taught;
    Ctrl_DefaultBody(c, sdl, out, cap);
    while (p && *p) {
        const char *end = strchr(p, ','), *colon = strchr(p, ':');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (colon && colon < p + len && (size_t)(colon - p) < 20) {
            char k[20], raw[16], e[16];
            size_t vl = len - (size_t)(colon - p) - 1;
            memcpy(k, p, (size_t)(colon - p));
            k[colon - p] = '\0';
            if (vl < sizeof(raw) && strcmp(k, "star")) {
                memcpy(raw, colon + 1, vl);
                raw[vl] = '\0';
                if (Ctrl_RawElem(c, raw, sdl, e, sizeof(e))) Ctrl_MapPut(out, cap, k, e);
            }
        }
        p = end ? end + 1 : NULL;
    }
}

/* GLFW's (and SDL's, with the name's CRC-16 in bytes 2-3) Linux GUID: bus, vendor, product,
 * version, little-endian. out: 33 bytes. */
static inline void Ctrl_Guid(char *out, unsigned bus, unsigned crc, unsigned vendor, unsigned product, unsigned version)
{
    snprintf(out, 33, "%02x%02x%02x%02x%02x%02x0000%02x%02x0000%02x%02x0000",
             bus & 0xff, (bus >> 8) & 0xff, crc & 0xff, (crc >> 8) & 0xff, vendor & 0xff, (vendor >> 8) & 0xff,
             product & 0xff, (product >> 8) & 0xff, version & 0xff, (version >> 8) & 0xff);
}

/* SDL's CRC-16 of the device name (polynomial 0xA001). */
static inline unsigned Ctrl_Crc16(const char *s)
{
    unsigned c = 0;
    for (; s && *s; s++) {
        c ^= (unsigned char)*s;
        for (int i = 0; i < 8; i++) c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1;
    }
    return c & 0xffff;
}

/* The GLFW mapping line raylib gets for a pad (SetGamepadMappings). */
static inline int Ctrl_GlfwMapping(const CtrlDev *d, const char *taught, char *out, size_t cap)
{
    char guid[33], body[1024];
    Ctrl_Guid(guid, d->bus, 0, d->vendor, d->product, d->version);
    Ctrl_Body(&d->caps, taught, false, body, sizeof(body));
    return snprintf(out, cap, "%s,NSO,%s,platform:Linux,", guid, body);
}

/* SDL_GAMECONTROLLERCONFIG lines for an N64 pad in an SDL port that reads the analog from the
 * right stick (Perfect Dark's SwapSticks=1): the stick on the right stick, the C buttons (taught
 * as y / x / leftstick / rightstick) also as the left stick's halves. Both GUID forms. */
static inline int Ctrl_SdlN64Mapping(const CtrlDev *d, const char *taught, char *out, size_t cap)
{
    static const char *const swap[][2] = { { "y", "-lefty" }, { "x", "+lefty" }, { "leftstick", "-leftx" }, { "rightstick", "+leftx" } };
    char body[1024], v[16], lx[16] = "", ly[16] = "", guid[33];
    int o = 0;
    Ctrl_Body(&d->caps, taught, true, body, sizeof(body));
    Ctrl_MapGet(body, "leftx", lx, sizeof(lx));
    Ctrl_MapGet(body, "lefty", ly, sizeof(ly));
    Ctrl_MapPut(body, sizeof(body), "leftx", "");
    Ctrl_MapPut(body, sizeof(body), "lefty", "");
    Ctrl_MapPut(body, sizeof(body), "rightx", lx);
    Ctrl_MapPut(body, sizeof(body), "righty", ly);
    for (int i = 0; i < 4; i++) {
        char raw[16];
        if (Ctrl_MapGet(taught, swap[i][0], raw, sizeof(raw)) && Ctrl_RawElem(&d->caps, raw, true, v, sizeof(v)))
            Ctrl_MapPut(body, sizeof(body), swap[i][1], v);
    }
    for (int k = 0; k < 2 && o >= 0 && (size_t)o < cap; k++) {
        Ctrl_Guid(guid, d->bus, k ? Ctrl_Crc16(d->name) : 0, d->vendor, d->product, d->version);
        o += snprintf(out + o, cap - (size_t)o, "%s,NSO,%s,platform:Linux,\n", guid, body);
    }
    return o;
}

/* ---- the menus from raw js (a pad raylib cannot read as a gamepad) ---- */

enum { CTRL_NAV_UP = 0, CTRL_NAV_DOWN, CTRL_NAV_LEFT, CTRL_NAV_RIGHT, CTRL_NAV_OK, CTRL_NAV_BACK, CTRL_NAV_START, CTRL_NAV_COUNT };
typedef struct { int kind, idx; } CtrlRaw;   /* jspad.h kinds: 1 button, 2 axis -, 3 axis +; 0 none */

static inline CtrlRaw Ctrl_RawParse(const char *raw)
{
    CtrlRaw r = { 0, -1 };
    if (!raw || !raw[0]) return r;
    if (raw[0] == 'b' && isdigit((unsigned char)raw[1])) return (CtrlRaw){ 1, atoi(raw + 1) };
    if ((raw[0] == '-' || raw[0] == '+') && raw[1] == 'a' && isdigit((unsigned char)raw[2]))
        return (CtrlRaw){ raw[0] == '-' ? 2 : 3, atoi(raw + 2) };
    return r;
}

/* The js elements for menu navigation: what was taught, else D-pad buttons, the first hat or the
 * first stick, and the bottom / right face buttons (else js buttons 1 and 0). */
static inline void Ctrl_RawNav(const CtrlCaps *c, const char *taught, CtrlRaw nav[CTRL_NAV_COUNT])
{
    static const char *const keys[CTRL_NAV_COUNT] = { "dpup", "dpdown", "dpleft", "dpright", "b", "a", "start" };
    static const int dpad[4] = { CTRL_BTN_DPAD_UP, CTRL_BTN_DPAD_DOWN, CTRL_BTN_DPAD_LEFT, CTRL_BTN_DPAD_RIGHT };
    int hy = Ctrl_HasAbs(c, CTRL_ABS_HAT0Y) ? CTRL_ABS_HAT0Y : CTRL_ABS_Y;
    int hx = Ctrl_HasAbs(c, CTRL_ABS_HAT0X) ? CTRL_ABS_HAT0X : CTRL_ABS_X;
    for (int i = 0; i < CTRL_NAV_COUNT; i++) {
        char raw[16];
        nav[i] = (CtrlRaw){ 0, -1 };
        if (Ctrl_MapGet(taught, keys[i], raw, sizeof(raw))) { nav[i] = Ctrl_RawParse(raw); if (nav[i].kind) continue; }
        if (i < 4) {
            int b = Ctrl_JsButtonOf(c, dpad[i]), a = Ctrl_JsAxisOf(c, i < 2 ? hy : hx);
            if (b >= 0) nav[i] = (CtrlRaw){ 1, b };
            else if (a >= 0) nav[i] = (CtrlRaw){ i % 2 ? 3 : 2, a };
        } else if (i == CTRL_NAV_START) {
            int b = Ctrl_JsButtonOf(c, CTRL_BTN_START);
            if (b >= 0) nav[i] = (CtrlRaw){ 1, b };
        } else {
            int b = Ctrl_JsButtonOf(c, i == CTRL_NAV_OK ? CTRL_BTN_EAST : CTRL_BTN_SOUTH);
            if (b < 0 && !Ctrl_HasKey(c, CTRL_BTN_SOUTH)) b = i == CTRL_NAV_OK ? 0 : 1;
            if (b >= 0 && Ctrl_JsButtonCode(c, b) >= 0) nav[i] = (CtrlRaw){ 1, b };
        }
    }
}

/* The js element behind a mapping slot (SDL name: "b", "dpup", "leftshoulder"...): what Map Controller
 * taught, else the pad's own default from its capabilities (the same positions Ctrl_DefaultBody gives
 * raylib: south / east buttons, D-pad buttons or the first hat / stick, shoulders, Start / Select).
 * onlyTaught: no default (a slot with no position on every pad, like the N64 C buttons). kind 0: none. */
static inline CtrlRaw Ctrl_RawOfSdl(const CtrlCaps *c, const char *taught, const char *sdl, bool onlyTaught)
{
    static const struct { const char *k; int code; } btn[] = {
        { "a", CTRL_BTN_SOUTH }, { "b", CTRL_BTN_EAST }, { "x", CTRL_BTN_WEST }, { "y", CTRL_BTN_NORTH },
        { "leftshoulder", CTRL_BTN_TL }, { "rightshoulder", CTRL_BTN_TR }, { "lefttrigger", CTRL_BTN_TL2 },
        { "righttrigger", CTRL_BTN_TR2 }, { "back", CTRL_BTN_SELECT }, { "start", CTRL_BTN_START },
        { "guide", CTRL_BTN_MODE }, { "leftstick", CTRL_BTN_THUMBL }, { "rightstick", CTRL_BTN_THUMBR },
    };
    static const char *const plain[] = { "b", "a", "y", "x", "leftshoulder", "rightshoulder", "back", "start" };
    static const char *const dir[4] = { "dpup", "dpdown", "dpleft", "dpright" };
    static const int dpad[4] = { CTRL_BTN_DPAD_UP, CTRL_BTN_DPAD_DOWN, CTRL_BTN_DPAD_LEFT, CTRL_BTN_DPAD_RIGHT };
    char raw[16];
    CtrlRaw r = { 0, -1 };
    if (!c || !sdl) return r;
    if (Ctrl_MapGet(taught, sdl, raw, sizeof(raw))) { r = Ctrl_RawParse(raw); if (r.kind) return r; }
    if (onlyTaught) return r;
    for (int i = 0; i < 4; i++) {
        if (strcmp(sdl, dir[i])) continue;
        int b = Ctrl_JsButtonOf(c, dpad[i]);
        int a = Ctrl_JsAxisOf(c, i < 2 ? (Ctrl_HasAbs(c, CTRL_ABS_HAT0Y) ? CTRL_ABS_HAT0Y : CTRL_ABS_Y)
                                       : (Ctrl_HasAbs(c, CTRL_ABS_HAT0X) ? CTRL_ABS_HAT0X : CTRL_ABS_X));
        if (b >= 0) r = (CtrlRaw){ 1, b };
        else if (a >= 0) r = (CtrlRaw){ i % 2 ? 3 : 2, a };
        return r;
    }
    for (size_t i = 0; i < sizeof(btn) / sizeof(btn[0]); i++) {
        if (strcmp(sdl, btn[i].k)) continue;
        if (Ctrl_HasKey(c, CTRL_BTN_SOUTH)) {
            int b = Ctrl_JsButtonOf(c, btn[i].code);
            if (b >= 0 && Ctrl_JsButtonCode(c, b) >= 0) r = (CtrlRaw){ 1, b };
        } else {   /* a plain joystick: its first buttons in the order of `plain` */
            for (int j = 0; j < 8; j++)
                if (!strcmp(plain[j], sdl) && Ctrl_JsButtonCode(c, j) >= 0) r = (CtrlRaw){ 1, j };
        }
        return r;
    }
    return r;
}

/* ---- Map Controller: the prompts per type (key = mapping slot; star = NSO's rewind button) ---- */

typedef struct { const char *key, *label; } CtrlStep;

static inline int Ctrl_TeachSteps(int type, const CtrlStep **out)
{
    static const CtrlStep nes[] = { { "dpup", "Up" }, { "dpdown", "Down" }, { "dpleft", "Left" }, { "dpright", "Right" },
        { "b", "A" }, { "a", "B" }, { "back", "Select" }, { "start", "Start" } };
    static const CtrlStep snes[] = { { "dpup", "Up" }, { "dpdown", "Down" }, { "dpleft", "Left" }, { "dpright", "Right" },
        { "b", "A" }, { "a", "B" }, { "y", "X" }, { "x", "Y" }, { "leftshoulder", "L" }, { "rightshoulder", "R" },
        { "back", "Select" }, { "start", "Start" } };
    static const CtrlStep n64[] = { { "dpup", "Up" }, { "dpdown", "Down" }, { "dpleft", "Left" }, { "dpright", "Right" },
        { "b", "A" }, { "a", "B" }, { "lefttrigger", "Z" }, { "leftshoulder", "L" }, { "rightshoulder", "R" },
        { "start", "Start" }, { "y", "C-Up" }, { "x", "C-Down" }, { "leftstick", "C-Left" }, { "rightstick", "C-Right" },
        { "star", "Star" }, { "guide", "Home" } };
    static const CtrlStep gc[] = { { "dpup", "Up" }, { "dpdown", "Down" }, { "dpleft", "Left" }, { "dpright", "Right" },
        { "b", "A" }, { "a", "B" }, { "y", "X" }, { "x", "Y" }, { "rightshoulder", "Z" }, { "lefttrigger", "L" },
        { "righttrigger", "R" }, { "start", "Start" } };
    static const CtrlStep gen[] = { { "dpup", "Up" }, { "dpdown", "Down" }, { "dpleft", "Left" }, { "dpright", "Right" },
        { "b", "A" }, { "a", "B" }, { "y", "X" }, { "x", "Y" }, { "leftshoulder", "L" }, { "rightshoulder", "R" },
        { "lefttrigger", "ZL" }, { "righttrigger", "ZR" }, { "back", "Select" }, { "start", "Start" }, { "guide", "Home" } };
#define CTRL_STEPS(a) (*out = a, (int)(sizeof(a) / sizeof(a[0])))
    switch (type) {
    case CTRL_TYPE_NES: return CTRL_STEPS(nes);
    case CTRL_TYPE_SNES: return CTRL_STEPS(snes);
    case CTRL_TYPE_N64: return CTRL_STEPS(n64);
    case CTRL_TYPE_GC: return CTRL_STEPS(gc);
    default: return CTRL_STEPS(gen);
    }
#undef CTRL_STEPS
}

/* Whether a taught map has the N64 C buttons (NSO builds the right stick from them). */
static inline bool Ctrl_HasCButtons(const char *taught)
{
    char v[16];
    return Ctrl_MapGet(taught, "y", v, sizeof(v)) && Ctrl_MapGet(taught, "x", v, sizeof(v))
        && Ctrl_MapGet(taught, "leftstick", v, sizeof(v)) && Ctrl_MapGet(taught, "rightstick", v, sizeof(v));
}

/* ---- raylib pads <-> devices ---- */

/* raylib's name of a pad (GetGamepadName) is the evdev name, possibly cut short. */
static inline bool Ctrl_NameMatch(const char *sysName, const char *padName)
{
    size_t l;
    if (!sysName || !padName || !padName[0]) return false;
    if (strcmp(sysName, padName) == 0) return true;
    l = strlen(padName);
    return l >= 31 && strncmp(sysName, padName, l) == 0;
}

/* padDev[p] = the device of raylib pad p (-1 none). names[p] = GetGamepadName, NULL when pad p is not
 * connected; learnedJs[p] = the js number seen pressed together with pad p (-1 unknown). Order: a
 * learned link, a name only one device has, then equal names in js order. *guessed is set when two
 * pads share a name and no press told them apart yet. */
static inline void Ctrl_MatchPads(const CtrlDev *devs, int n, const char *const names[], int npads,
                                  const int learnedJs[], int padDev[], bool *guessed)
{
    bool used[CTRL_MAX] = { false };
    if (guessed) *guessed = false;
    for (int p = 0; p < npads; p++) padDev[p] = -1;
    for (int p = 0; p < npads; p++) {
        if (!names[p] || !learnedJs || learnedJs[p] < 0) continue;
        for (int d = 0; d < n && d < CTRL_MAX; d++)
            if (!used[d] && devs[d].js == learnedJs[p] && Ctrl_NameMatch(devs[d].name, names[p])) { padDev[p] = d; used[d] = true; break; }
    }
    for (int p = 0; p < npads; p++) {
        int hit = -1, count = 0;
        if (!names[p] || padDev[p] >= 0) continue;
        for (int d = 0; d < n && d < CTRL_MAX; d++)
            if (!used[d] && Ctrl_NameMatch(devs[d].name, names[p])) { hit = d; count++; }
        if (count == 1) { padDev[p] = hit; used[hit] = true; }
    }
    for (int p = 0; p < npads; p++) {
        if (!names[p] || padDev[p] >= 0) continue;
        for (int d = 0; d < n && d < CTRL_MAX; d++)
            if (!used[d] && Ctrl_NameMatch(devs[d].name, names[p])) {
                padDev[p] = d; used[d] = true;
                if (guessed) *guessed = true;
                break;
            }
    }
}

/* player[i] (1..4, 0 = none) of the connected pads i (raylib index idx[i], ascending), from their
 * saved slots saved[i] (0 = none). */
static inline void Ctrl_AssignPlayers(const int saved[], const int idx[], int n, int player[])
{
    bool any = false;
    for (int i = 0; i < n; i++) if (saved[i] > 0) any = true;
    for (int i = 0; i < n; i++) {
        int rank = 0;
        if (!any) { player[i] = idx[i] + 1 <= CTRL_PLAYERS ? idx[i] + 1 : 0; continue; }
        for (int j = 0; j < n; j++) {
            int kj = saved[j] > 0 ? saved[j] : 100 + j, ki = saved[i] > 0 ? saved[i] : 100 + i;
            if (kj < ki || (kj == ki && j < i)) rank++;
        }
        player[i] = rank < CTRL_PLAYERS ? rank + 1 : 0;
    }
}

/* ---- config ---- */

static inline int Ctrl_TypeParse(const char *s)
{
    for (int t = 0; s && t < CTRL_TYPE_COUNT; t++) if (!strcmp(s, ctrlTypeKey[t])) return t;
    return -1;
}

/* ---- long lists ---- */

/* Rows rowH tall, step apart, with `extra` more before row extraAt on: the first row to draw so that
 * row sel ends within avail (and stays in view); *top is kept between frames. */
static inline float Ctrl_RowOff(int i, float step, float extra, int extraAt) { return (float)i * step + (i >= extraAt ? extra : 0.0f); }

static inline void Ctrl_ListTop(int *top, int sel, int n, float rowH, float step, float extra, int extraAt, float avail) {
    if (*top > sel) *top = sel;
    while (*top < sel && Ctrl_RowOff(sel, step, extra, extraAt) + rowH - Ctrl_RowOff(*top, step, extra, extraAt) > avail) (*top)++;
    if (*top > n - 1) *top = n > 0 ? n - 1 : 0;
    if (*top < 0) *top = 0;
}

/* ---- type from the name ---- */

typedef struct { const char *text; int type; } CtrlWord;   /* a name or alias of a system, and its CTRL_TYPE_* */

static inline int Ctrl_PhraseWords(const char *p)
{
    int n = 0;
    for (; *p; p++) if (isalnum((unsigned char)*p) && (p[1] == '\0' || !isalnum((unsigned char)p[1]))) n++;
    return n;
}

/* The letters and digits matched when `name` holds the first `words` words of `phrase` as whole
 * words (case-insensitive, any run of other characters between words); 0 when it does not. */
static inline int Ctrl_PhraseAt(const char *name, const char *phrase, int words)
{
    int got = 0, len = 0;
    const char *n = name, *p = phrase;
    if (words < 1) return 0;
    while (*p && got < words) {
        if (isalnum((unsigned char)*p)) {
            while (isalnum((unsigned char)*p)) {
                if (tolower((unsigned char)*n) != tolower((unsigned char)*p)) return 0;
                n++; p++; len++;
            }
            got++;
        } else {
            if (isalnum((unsigned char)*n) || !*n) return 0;
            while (*p && !isalnum((unsigned char)*p)) p++;
            while (*n && !isalnum((unsigned char)*n)) n++;
        }
    }
    return got == words && !isalnum((unsigned char)*n) ? len : 0;
}

/* The type a pad's reported name stands for: the longest of the words found in it as whole words
 * (so "SNES" is not "NES"). A phrase of three or more words also counts by its first words, down to
 * two ("Super Nintendo ..."). Nothing found: CTRL_TYPE_GENERIC. */
static inline int Ctrl_TypeOfName(const char *name, const CtrlWord *w, int n)
{
    int best = 0, type = CTRL_TYPE_GENERIC;
    if (!name) return type;
    for (int i = 0; i < n; i++) {
        int nw = w[i].text ? Ctrl_PhraseWords(w[i].text) : 0, min = nw >= 3 ? 2 : nw;
        if (w[i].type <= CTRL_TYPE_GENERIC || w[i].type >= CTRL_TYPE_COUNT) continue;
        for (int k = nw; k >= min && k >= 1; k--)
            for (const char *s = name; *s; s++) {
                int len;
                if (s != name && isalnum((unsigned char)s[-1])) continue;
                len = Ctrl_PhraseAt(s, w[i].text, k);
                if (len > best) { best = len; type = w[i].type; }
            }
    }
    return type;
}

static inline CtrlRec *Ctrl_DbFind(CtrlDb *db, const char *uid, bool create)
{
    if (!db || !uid || !uid[0]) return NULL;
    for (int i = 0; i < db->n; i++) if (!strcmp(db->r[i].uid, uid)) return &db->r[i];
    if (!create || db->n >= CTRL_DB_MAX) return NULL;
    memset(&db->r[db->n], 0, sizeof(db->r[0]));
    Ctrl_Copy(db->r[db->n].uid, sizeof(db->r[0].uid), uid);
    return &db->r[db->n++];
}

/* Every ctrl.<id>.<field>=value line of the config text. */
static inline void Ctrl_DbLoad(CtrlDb *db, const char *text)
{
    const char *p = text;
    db->n = 0;
    while (p && *p) {
        const char *nl = strchr(p, '\n'), *eq, *dot;
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[CTRL_MAP_LEN + 160], uid[96], v[CTRL_MAP_LEN];
        if (len < sizeof(line) && len > 5 && !strncmp(p, "ctrl.", 5)) {
            memcpy(line, p, len);
            line[len] = '\0';
            while (len && (line[len - 1] == '\r' || line[len - 1] == ' ')) line[--len] = '\0';
            eq = strchr(line, '=');
            dot = eq ? memchr(line + 5, '.', (size_t)(eq - line - 5)) : NULL;
            if (eq && dot) {
                const char *field = dot + 1;
                size_t ul = (size_t)(dot - line - 5), fl = (size_t)(eq - field);
                CtrlRec *r;
                if (ul && ul < sizeof(uid)) {
                    memcpy(uid, line + 5, ul);
                    uid[ul] = '\0';
                    Ctrl_Copy(v, sizeof(v), eq + 1);
                    r = Ctrl_DbFind(db, uid, true);
                    if (r && fl == 6 && !strncmp(field, "player", 6)) {
                        int pl = atoi(v);
                        r->player = pl >= 1 && pl <= CTRL_PLAYERS ? pl : 0;
                    } else if (r && fl == 3 && !strncmp(field, "map", 3)) Ctrl_Copy(r->map, sizeof(r->map), v);
                    else if (r && fl == 5 && !strncmp(field, "joyid", 5) && strlen(v) == 32) Ctrl_Copy(r->joyId, sizeof(r->joyId), v);
                }
            }
        }
        p = nl ? nl + 1 : NULL;
    }
}

/* The config text with every ctrl.* line replaced by db (records with nothing set are dropped). */
static inline char *Ctrl_DbApply(const CtrlDb *db, const char *text)
{
    size_t cap = (text ? strlen(text) : 0) + (size_t)db->n * (CTRL_MAP_LEN + 800) + 2, o = 0;
    char *out = malloc(cap);
    const char *p = text ? text : "";
    if (!out) return NULL;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (!(len >= 5 && !strncmp(p, "ctrl.", 5))) {
            memcpy(out + o, p, len);
            o += len;
            out[o++] = '\n';
        }
        p = nl ? nl + 1 : p + len;
    }
    for (int i = 0; i < db->n; i++) {
        const CtrlRec *r = &db->r[i];
        if (!r->player && !r->map[0]) continue;
        if (r->player) o += (size_t)snprintf(out + o, cap - o, "ctrl.%s.player=%d\n", r->uid, r->player);
        if (r->map[0]) o += (size_t)snprintf(out + o, cap - o, "ctrl.%s.map=%s\n", r->uid, r->map);
        if (r->joyId[0]) o += (size_t)snprintf(out + o, cap - o, "ctrl.%s.joyid=%s\n", r->uid, r->joyId);
    }
    out[o] = '\0';
    return out;
}

static inline bool Ctrl_DbSave(const CtrlDb *db, const char *cfgPath)
{
    char *text = Cfg_ReadAll(cfgPath), *out;
    bool ok;
    if (!text) return false;
    out = Ctrl_DbApply(db, text);
    ok = out && Cfg_WriteAll(cfgPath, out);
    free(out);
    free(text);
    return ok;
}

/* ---- bluetoothctl ---- */

typedef struct { char mac[18], name[64]; bool gaming, paired, trusted, connected;
                 bool pad;   /* a gamepad / joystick, from its Class, Appearance or Icon (Bt_Parse) */ } BtDev;

static inline bool Bt_IsMac(const char *s)
{
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2) { if (s[i] != ':') return false; }
        else if (!isxdigit((unsigned char)s[i])) return false;
    }
    return s[17] == '\0' || s[17] == ' ' || s[17] == '\n' || s[17] == '\r';
}

/* Bluetooth Class of Device (bluetoothctl "Class: 0x..."): major Peripheral (5) whose minor says joystick
 * (bits 5-2 = 1) or gamepad (2); keyboards / pointing devices (minor bits 7-6) are not. */
static inline bool Bt_ClassIsPad(unsigned cod)
{
    unsigned major = (cod >> 8) & 0x1f, minor = (cod >> 2) & 0x3f;
    if (major != 0x05 || (minor & 0x30)) return false;
    return (minor & 0x0f) == 0x01 || (minor & 0x0f) == 0x02;
}

/* GAP Appearance (bluetoothctl "Appearance: 0x..." when it prints it): 0x03C3 joystick, 0x03C4 gamepad. */
static inline bool Bt_AppearanceIsPad(unsigned appearance)
{
    return appearance == 0x03c3 || appearance == 0x03c4;
}

/* `bluetoothctl devices` lines ("Device <mac> <name>") and `bluetoothctl info` blocks (Name, Icon,
 * Class, Appearance, Paired, Trusted, Connected). Only gamepads / joysticks are returned: Icon input-gaming,
 * a Peripheral Class with the joystick / gamepad minor, or the joystick / gamepad Appearance; a device with
 * none of these is left out. Returns the count. */
#define BT_PARSE_MAX 128   /* bluetoothctl devices read before the gamepad filter */
static int Bt_ParseAll(const char *text, BtDev *out, int max)
{
    int n = 0, cur = -1;
    const char *p = text;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        char line[256];
        size_t o = 0;
        for (size_t i = 0; i < len && o + 1 < sizeof(line); i++) {   /* drop colour codes and \r */
            if (p[i] == 27) { while (i < len && p[i] != 'm') i++; continue; }
            if (p[i] != '\r') line[o++] = p[i];
        }
        line[o] = '\0';
        const char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (!strncmp(s, "Device ", 7) && Bt_IsMac(s + 7)) {
            char mac[18];
            memcpy(mac, s + 7, 17);
            mac[17] = '\0';
            for (int i = 0; i < 17; i++) mac[i] = (char)toupper((unsigned char)mac[i]);
            cur = -1;
            for (int i = 0; i < n; i++) if (!strcmp(out[i].mac, mac)) cur = i;
            if (cur < 0 && n < max) {
                cur = n++;
                memset(&out[cur], 0, sizeof(out[cur]));
                Ctrl_Copy(out[cur].mac, sizeof(out[cur].mac), mac);
            }
            if (cur >= 0 && s[24] == ' ' && s[25] && s[25] != '(' && !out[cur].name[0])
                Ctrl_Copy(out[cur].name, sizeof(out[cur].name), s + 25);
        } else if (cur >= 0 && s == line + 0 && line[0] != '\t' && line[0] != ' ') {
            cur = -1;   /* an unindented line ends the info block */
        } else if (cur >= 0) {
            BtDev *d = &out[cur];
            if (!strncmp(s, "Name: ", 6)) Ctrl_Copy(d->name, sizeof(d->name), s + 6);
            else if (!strncmp(s, "Alias: ", 7) && !d->name[0]) Ctrl_Copy(d->name, sizeof(d->name), s + 7);
            else if (!strncmp(s, "Icon: ", 6)) { d->gaming = !strncmp(s + 6, "input-gaming", 12); if (d->gaming) d->pad = true; }
            else if (!strncmp(s, "Class: ", 7)) { if (Bt_ClassIsPad((unsigned)strtoul(s + 7, NULL, 0))) d->pad = true; }
            else if (!strncmp(s, "Appearance: ", 12)) { if (Bt_AppearanceIsPad((unsigned)strtoul(s + 12, NULL, 0))) d->pad = true; }
            else if (!strncmp(s, "Paired: ", 8)) d->paired = !strncmp(s + 8, "yes", 3);
            else if (!strncmp(s, "Trusted: ", 9)) d->trusted = !strncmp(s + 9, "yes", 3);
            else if (!strncmp(s, "Connected: ", 11)) d->connected = !strncmp(s + 11, "yes", 3);
        }
        p = nl ? nl + 1 : NULL;
    }
    for (int i = 1; i < n; i++) {   /* stable: game pads first */
        BtDev t = out[i];
        int j = i;
        while (j > 0 && t.gaming && !out[j - 1].gaming) { out[j] = out[j - 1]; j--; }
        out[j] = t;
    }
    for (int i = 0; i < n;) {   /* only gamepads / joysticks: others and devices without such info are left out */
        if (out[i].pad) { i++; continue; }
        memmove(&out[i], &out[i + 1], sizeof(out[0]) * (size_t)(n - i - 1));
        n--;
    }
    return n;
}

/* Bt_ParseAll into a buffer of its own, then the first `max` gamepads go to out: devices that are not
 * gamepads never take a place in the list. */
static inline int Bt_Parse(const char *text, BtDev *out, int max)
{
    BtDev *all;
    int n, m;
    if (max <= 0) return 0;
    all = malloc(sizeof(*all) * BT_PARSE_MAX);
    if (!all) return 0;
    n = Bt_ParseAll(text, all, BT_PARSE_MAX);
    m = n < max ? n : max;
    memcpy(out, all, sizeof(*out) * (size_t)m);
    free(all);
    for (int i = 0; i < m; i++) if (!out[i].name[0]) Ctrl_Copy(out[i].name, sizeof(out[i].name), out[i].mac);
    return m;
}

enum { BT_STEP_NONE = 0, BT_STEP_PAIR, BT_STEP_TRUST, BT_STEP_CONNECT };

/* The pairing script's log (main.c): its last "STEP pair|trust|connect" and its "RESULT ok|fail"
 * (*result 1 / -1, 0 while running). */
static inline void Bt_ParseProgress(const char *text, int *step, int *result)
{
    const char *p = text;
    *step = BT_STEP_NONE;
    *result = 0;
    while (p && *p) {
        if (!strncmp(p, "STEP ", 5)) {
            if (!strncmp(p + 5, "pair", 4)) *step = BT_STEP_PAIR;
            else if (!strncmp(p + 5, "trust", 5)) *step = BT_STEP_TRUST;
            else if (!strncmp(p + 5, "connect", 7)) *step = BT_STEP_CONNECT;
        } else if (!strncmp(p, "RESULT ", 7)) {
            *result = !strncmp(p + 7, "ok", 2) ? 1 : -1;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
}

#endif /* NSO_CTRL_H */
