/* n64pad.c - the device side of n64pad.h: evdev FF_RUMBLE. No raylib.h here
 * (<linux/input.h> KEY_* clash). */
#define _POSIX_C_SOURCE 200809L
#define N64PAD_NO_RAYLIB
#include "n64pad.h"

#if defined(__linux__)
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define N64PAD_MAX 8

static struct {
    bool enabled;
    int fd;                 /* evdev node with FF_RUMBLE, -1 = none */
    int effect;             /* uploaded effect id, -1 = none */
    unsigned magnitude;     /* of the uploaded effect */
    double lastPlay, nextScan;
    struct timespec devTime;   /* /dev/input's mtime at the last scan */
    double settleUntil;
    bool playing;
    int preferJs;           /* js number of the pad to rumble first, -1 none */
} pad = { .enabled = true, .fd = -1, .effect = -1, .preferJs = -1 };

/* Players 2-4's motors (nsomod_rumble_pad): the other FF_RUMBLE pads, in evdev order. Player 1
 * stays the pad above, so a one-player game rumbles exactly as before. */
typedef struct { int fd, effect; unsigned magnitude; double lastPlay; bool playing; char path[300]; } Motor;
static Motor extra[N64PAD_MAX_RUMBLE - 1] = { { .fd = -1, .effect = -1 }, { .fd = -1, .effect = -1 }, { .fd = -1, .effect = -1 } };
static char padPath[300];   /* pad.fd's node */

static double Now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static bool ReadSys(const char *dev, const char *file, char *out, size_t cap)
{
    char path[600];
    snprintf(path, sizeof(path), "/sys/class/input/%s/device/%s", dev, file);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    size_t n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    char *nl = strchr(out, '\n');
    if (nl) *nl = '\0';
    return n > 0;
}

static void CloseDevice(void)
{
    if (pad.fd >= 0) close(pad.fd);
    pad.fd = -1;
    pad.effect = -1;
    pad.playing = false;
}

static bool Play(int value)
{
    struct input_event ev = { .type = EV_FF, .code = (unsigned short)pad.effect, .value = value };
    if (write(pad.fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) return true;
    CloseDevice();   /* unplugged: the next scan finds it again */
    return false;
}

static int EventOrder(const struct dirent **a, const struct dirent **b)   /* event2 before event10 */
{
    long x = strncmp((*a)->d_name, "event", 5) ? -1 : strtol((*a)->d_name + 5, NULL, 10);
    long y = strncmp((*b)->d_name, "event", 5) ? -1 : strtol((*b)->d_name + 5, NULL, 10);
    return (x > y) - (x < y);
}

void N64Pad_Poll(void)
{
    double now = Now();
    if (now < pad.nextScan) return;
    pad.nextScan = now + 1.0;
    /* The sysfs scan below costs milliseconds on the game's thread (a hitch every second in game);
     * it runs only when /dev/input changed (a pad plugged or unplugged), seen with one stat, and for
     * a few seconds after (udev sets a new node's permissions a moment later). */
    struct stat st;
    if (stat("/dev/input", &st) == 0) {
        if (st.st_mtim.tv_sec != pad.devTime.tv_sec || st.st_mtim.tv_nsec != pad.devTime.tv_nsec) {
            pad.devTime = st.st_mtim;
            pad.settleUntil = now + 3.0;
        } else if (now > pad.settleUntil) return;
    }
    DIR *d = opendir("/sys/class/input");
    if (!d) return;
    char best[300] = { 0 }, prefer[32] = "";
    bool bestPreferred = false;
    struct dirent *e;
    if (pad.preferJs >= 0) snprintf(prefer, sizeof(prefer), "js%d", pad.preferJs);
    while ((e = readdir(d))) {
        if (strncmp(e->d_name, "event", 5) != 0) continue;
        char ff[256] = { 0 }, key[1024] = { 0 }, js[600];
        ReadSys(e->d_name, "capabilities/key", key, sizeof(key));
        if (!N64Pad_CapBit(key, BTN_A) && !N64Pad_CapBit(key, BTN_TRIGGER)) continue;   /* not a pad */
        if (pad.fd < 0 && ReadSys(e->d_name, "capabilities/ff", ff, sizeof(ff)) && N64Pad_CapBit(ff, FF_RUMBLE)) {
            bool preferred = false;
            if (prefer[0]) {
                snprintf(js, sizeof(js), "/sys/class/input/%s/device/%s", e->d_name, prefer);
                preferred = access(js, F_OK) == 0;
            }
            if (!best[0] || (preferred && !bestPreferred)) {
                snprintf(best, sizeof(best), "/dev/input/%s", e->d_name);
                bestPreferred = preferred;
            }
        }
    }
    closedir(d);
    if (pad.fd < 0 && best[0]) {
        pad.fd = open(best, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (pad.fd >= 0) snprintf(padPath, sizeof(padPath), "%s", best);
    }
    /* Players 2-4: every other rumble pad, in evdev order (sorted names). */
    struct dirent **list = NULL;
    int nl = scandir("/sys/class/input", &list, NULL, EventOrder);
    int m = 0;
    for (int k = 0; k < nl; k++) {
        const char *dn = list[k]->d_name;
        char path[300], ff[256] = { 0 }, key[1024] = { 0 };
        snprintf(path, sizeof(path), "/dev/input/%s", dn);
        bool want = strncmp(dn, "event", 5) == 0 && strcmp(path, padPath) != 0
            && ReadSys(dn, "capabilities/key", key, sizeof(key))
            && (N64Pad_CapBit(key, BTN_A) || N64Pad_CapBit(key, BTN_TRIGGER))
            && ReadSys(dn, "capabilities/ff", ff, sizeof(ff)) && N64Pad_CapBit(ff, FF_RUMBLE);
        if (want && m < N64PAD_MAX_RUMBLE - 1) {
            Motor *x = &extra[m++];
            if (x->fd < 0 || strcmp(x->path, path) != 0) {
                if (x->fd >= 0) close(x->fd);
                *x = (Motor){ .fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC), .effect = -1 };
                snprintf(x->path, sizeof(x->path), "%s", path);
            }
        }
        free(list[k]);
    }
    free(list);
    for (; m < N64PAD_MAX_RUMBLE - 1; m++)
        if (extra[m].fd >= 0) { close(extra[m].fd); extra[m] = (Motor){ .fd = -1, .effect = -1 }; }
}

static void MotorSet(Motor *x, float level)
{
    if (x->fd < 0) return;
    struct input_event ev = { .type = EV_FF };
    if (!pad.enabled || !(level > 0.0f)) {
        if (x->playing) {
            ev.code = (unsigned short)x->effect;
            ev.value = 0;
            (void)!write(x->fd, &ev, sizeof(ev));
            x->playing = false;
        }
        return;
    }
    unsigned mag = (unsigned)(fminf(level, 1.0f) * 0xffff);
    if (x->effect < 0 || mag != x->magnitude) {
        struct ff_effect fx = { .type = FF_RUMBLE, .id = (short)x->effect };
        fx.u.rumble.strong_magnitude = (unsigned short)mag;
        fx.u.rumble.weak_magnitude = (unsigned short)mag;
        fx.replay.length = N64PAD_HOLD_MS;
        if (ioctl(x->fd, EVIOCSFF, &fx) < 0) { close(x->fd); *x = (Motor){ .fd = -1, .effect = -1 }; return; }
        x->effect = fx.id;
        x->magnitude = mag;
        x->playing = false;
    }
    double now = Now();
    if (!x->playing || now - x->lastPlay > N64PAD_HOLD_MS / 2000.0) {
        ev.code = (unsigned short)x->effect;
        ev.value = 1;
        if (write(x->fd, &ev, sizeof(ev)) != (ssize_t)sizeof(ev)) { close(x->fd); *x = (Motor){ .fd = -1, .effect = -1 }; return; }
        x->lastPlay = now;
        x->playing = true;
    }
}

void N64Pad_RumblePad(int player, float level)
{
    if (player == 0) N64Pad_Rumble(level);
    else if (player > 0 && player < N64PAD_MAX_RUMBLE) MotorSet(&extra[player - 1], level);
}

void N64Pad_PreferJs(int js)
{
    if (js == pad.preferJs) return;
    pad.preferJs = js;
    CloseDevice();   /* the next scan picks the device again */
    pad.nextScan = 0.0;
    pad.settleUntil = Now() + 1.0;
}

void N64Pad_SetEnabled(bool on)
{
    pad.enabled = on;
    if (!on) N64Pad_Rumble(0.0f);
}

void N64Pad_Rumble(float level)
{
    if (pad.fd < 0) return;
    if (!pad.enabled || !(level > 0.0f)) {
        if (pad.playing && Play(0)) pad.playing = false;
        return;
    }
    unsigned mag = (unsigned)(fminf(level, 1.0f) * 0xffff);
    if (pad.effect < 0 || mag != pad.magnitude) {
        struct ff_effect fx = { .type = FF_RUMBLE, .id = (short)pad.effect };
        fx.u.rumble.strong_magnitude = (unsigned short)mag;
        fx.u.rumble.weak_magnitude = (unsigned short)mag;
        fx.replay.length = N64PAD_HOLD_MS;
        if (ioctl(pad.fd, EVIOCSFF, &fx) < 0) { CloseDevice(); return; }
        pad.effect = fx.id;
        pad.magnitude = mag;
        pad.playing = false;
    }
    /* Re-trigger before the hold runs out, not every frame. */
    double now = Now();
    if (!pad.playing || now - pad.lastPlay > N64PAD_HOLD_MS / 2000.0) {
        if (!Play(1)) return;
        pad.lastPlay = now;
        pad.playing = true;
    }
}
#else
void N64Pad_Poll(void) {}
void N64Pad_PreferJs(int js) { (void)js; }
void N64Pad_SetEnabled(bool on) { (void)on; }
void N64Pad_Rumble(float level) { (void)level; }
void N64Pad_RumblePad(int player, float level) { (void)player; (void)level; }
#endif
