/* jspad.c - the device side of jspad.h. No raylib.h here (<linux/input.h> KEY_* clash). */
#define _POSIX_C_SOURCE 200809L
#include "jspad.h"

#if defined(__linux__)
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/joystick.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define JSP_MAX 8
#define JS_BTN 64
#define JS_AXES 24
#define JS_FAR 24000     /* an axis counts as pressed this far from its rest */
#define JS_NEAR 12000
#define JS_REST 3000     /* a first report this close to 0 is a centred stick */

typedef struct {
    int fd, js;   /* js: the N of /dev/input/jsN */
    char id[40];
    int buttons, axes;
    unsigned char btn[JS_BTN];
    int rest[JS_AXES], val[JS_AXES];
    bool engaged[JS_AXES];
    bool moved[JS_AXES];   /* an event after the open's initial state */
    bool waitRest;      /* a press was registered: no new one until the pad is all at rest */
    unsigned presses;   /* button presses since opened (Controllers: which device was pressed) */
    unsigned seq;       /* presses of buttons and axes; last: the latest one */
    int lastKind, lastIdx;
} JsDev;

static JsDev devs[JSP_MAX];
static int devCount = 0;
static bool havePress = false;
static int pressKind, pressIdx, pressDev;

static unsigned SysHex(int js, const char *file)
{
    char path[128], v[32];
    FILE *f;
    snprintf(path, sizeof(path), "/sys/class/input/js%d/device/id/%s", js, file);
    f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(v, sizeof(v), f)) v[0] = '\0';
    fclose(f);
    return (unsigned)strtoul(v, NULL, 16);
}

/* Mednafen's Joystick_Linux id: bus, vendor, product, version, axes, buttons (16 bits
 * each, big-endian), then 32 zero bits. */
static bool DevId(int fd, int js, char *out, size_t n, int *axes, int *buttons)
{
    unsigned char a = 0, b = 0;
    if (ioctl(fd, JSIOCGAXES, &a) < 0 || ioctl(fd, JSIOCGBUTTONS, &b) < 0) return false;
    snprintf(out, n, "%04x%04x%04x%04x%04x%04x00000000", SysHex(js, "bustype") & 0xffff, SysHex(js, "vendor") & 0xffff,
             SysHex(js, "product") & 0xffff, SysHex(js, "version") & 0xffff, (unsigned)a, (unsigned)b);
    if (axes) *axes = a;
    if (buttons) *buttons = b;
    return true;
}

void JsPad_Close(void)
{
    for (int i = 0; i < devCount; i++) if (devs[i].fd >= 0) close(devs[i].fd);
    devCount = 0;
    havePress = false;
}

/* Opens the pads not open yet; the open ones stay open (closing a Bluetooth pad's node can take
 * tens of milliseconds, and the caller asks every 2 seconds); a pad that went away is dropped by
 * JsPad_Update. */
bool JsPad_Open(void)
{
    for (int js = 0; js < 32 && devCount < JSP_MAX; js++) {
        char path[64];
        JsDev *d = &devs[devCount];
        int fd;
        bool open_ = false;
        for (int i = 0; i < devCount && !open_; i++) open_ = devs[i].js == js;
        if (open_) continue;
        snprintf(path, sizeof(path), "/dev/input/js%d", js);
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        memset(d, 0, sizeof(*d));
        d->fd = fd;
        d->js = js;
        if (!DevId(fd, js, d->id, sizeof(d->id), &d->axes, &d->buttons)) { close(fd); continue; }
        devCount++;
    }
    return devCount > 0;
}

/* Everything of the pad is back at rest: no button down, no axis away from its rest. */
static bool AtRest(const JsDev *d)
{
    for (int b = 0; b < JS_BTN; b++) if (d->btn[b]) return false;
    for (int a = 0; a < JS_AXES; a++) if (d->engaged[a]) return false;
    return true;
}

/* One press counts for the capture (JsPad_LastPress / JsPad_TakePress) and then the pad is
 * ignored until all of it is back at rest: the release of an axis (back to centre, or to the
 * minimum of a trigger) and the second half of a button+axis report are not new presses. */
static void Registered(JsDev *d, int i, int kind, int idx)
{
    d->seq++;
    d->lastKind = kind;
    d->lastIdx = idx;
    d->waitRest = true;
    if (!havePress) { havePress = true; pressKind = kind; pressIdx = idx; pressDev = i; }
}

static void Feed(JsDev *d, int i, int type, int number, int value, bool init)
{
    if (type == JS_EVENT_BUTTON && number < JS_BTN) {
        d->btn[number] = value ? 1 : 0;
        if (!init && value) {
            d->presses++;
            if (!d->waitRest) Registered(d, i, 1, number);
        }
    } else if (type == JS_EVENT_AXIS && number < JS_AXES) {
        int dv, k = number;
        d->val[k] = value;
        if (init) { d->rest[k] = value; return; }
        /* A pad opened before its first report shows every axis at its minimum; a stick's first
         * real report is its centre: that is its rest, not a press. (A trigger at its minimum
         * moves up from there, it does not jump to the middle.) */
        if (!d->moved[k] && (d->rest[k] < -JS_FAR || d->rest[k] > JS_FAR) && value > -JS_REST && value < JS_REST)
            d->rest[k] = 0;
        d->moved[k] = true;
        dv = value - d->rest[k];
        if (!d->engaged[k] && (dv > JS_FAR || dv < -JS_FAR)) {
            d->engaged[k] = true;   /* a clear press away from the rest point */
            if (!d->waitRest) Registered(d, i, dv > 0 ? 3 : 2, k);
        } else if (d->engaged[k] && dv < JS_NEAR && dv > -JS_NEAR) {
            d->engaged[k] = false;
        }
    }
    if (d->waitRest && AtRest(d)) d->waitRest = false;
}

void JsPad_Update(void)
{
    for (int i = 0; i < devCount; i++) {
        JsDev *d = &devs[i];
        struct js_event e;
        ssize_t got;
        while ((got = read(d->fd, &e, sizeof(e))) == (ssize_t)sizeof(e))
            Feed(d, i, e.type & ~JS_EVENT_INIT, e.number, e.value, (e.type & JS_EVENT_INIT) != 0);
        if (got < 0 && errno != EAGAIN && errno != EINTR) {   /* unplugged: drop it */
            close(d->fd);
            if (havePress && pressDev == i) havePress = false;
            else if (havePress && pressDev > i) pressDev--;
            memmove(&devs[i], &devs[i + 1], (size_t)(devCount - i - 1) * sizeof(devs[0]));
            devCount--;
            i--;
        }
    }
}

bool JsPad_AnyDown(void)
{
    for (int i = 0; i < devCount; i++) {
        const JsDev *d = &devs[i];
        for (int b = 0; b < JS_BTN; b++) if (d->btn[b]) return true;
        for (int a = 0; a < JS_AXES; a++) if (d->engaged[a]) return true;
    }
    return false;
}

bool JsPad_Down(int kind, int idx)
{
    for (int i = 0; i < devCount; i++) {
        const JsDev *d = &devs[i];
        if (idx < 0) continue;
        if (kind == 1 && idx < JS_BTN && d->btn[idx]) return true;
        if ((kind == 2 || kind == 3) && idx < JS_AXES) {
            int dv = d->val[idx] - d->rest[idx];
            if (kind == 3 ? dv > JS_FAR : dv < -JS_FAR) return true;
        }
    }
    return false;
}

bool JsPad_TakePress(int *kind, int *idx, char *devId, size_t n)
{
    if (!havePress) return false;
    havePress = false;
    *kind = pressKind;
    *idx = pressIdx;
    if (devId && n) snprintf(devId, n, "%s", devs[pressDev].id);
    return true;
}

bool JsPad_FirstId(char *out, size_t n)
{
    for (int js = 0; js < 32; js++) {
        char path[64];
        int fd;
        bool ok;
        snprintf(path, sizeof(path), "/dev/input/js%d", js);
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        ok = DevId(fd, js, out, n, NULL, NULL);
        close(fd);
        if (ok) return true;
    }
    return false;
}

int JsPad_ListIds(char ids[][40], int max)
{
    int n = 0;
    for (int js = 0; js < 32 && n < max; js++) {
        char path[64];
        int fd;
        snprintf(path, sizeof(path), "/dev/input/js%d", js);
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        if (DevId(fd, js, ids[n], 40, NULL, NULL)) n++;
        close(fd);
    }
    return n;
}

int JsPad_ListDevs(int js[], char ids[][40], int max)
{
    int n = 0;
    for (int j = 0; j < 32 && n < max; j++) {
        char path[64];
        int fd;
        snprintf(path, sizeof(path), "/dev/input/js%d", j);
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        if (DevId(fd, j, ids[n], 40, NULL, NULL)) js[n++] = j;
        close(fd);
    }
    return n;
}

bool JsPad_DownOn(int js, int kind, int idx)
{
    for (int i = 0; i < devCount; i++) {
        const JsDev *d = &devs[i];
        if (d->js != js || idx < 0) continue;
        if (kind == 1) return idx < JS_BTN && d->btn[idx];
        if ((kind == 2 || kind == 3) && idx < JS_AXES) {
            int dv = d->val[idx] - d->rest[idx];
            return kind == 3 ? dv > JS_FAR : dv < -JS_FAR;
        }
    }
    return false;
}

unsigned JsPad_LastPress(int js, int *kind, int *idx)
{
    for (int i = 0; i < devCount; i++)
        if (devs[i].js == js) { *kind = devs[i].lastKind; *idx = devs[i].lastIdx; return devs[i].seq; }
    return 0;
}

unsigned JsPad_Presses(int js)
{
    for (int i = 0; i < devCount; i++) if (devs[i].js == js) return devs[i].presses;
    return 0;
}

#else /* not Linux: no raw joystick */

bool JsPad_Open(void) { return false; }
void JsPad_Close(void) {}
void JsPad_Update(void) {}
bool JsPad_AnyDown(void) { return false; }
bool JsPad_Down(int kind, int idx) { (void)kind; (void)idx; return false; }
bool JsPad_TakePress(int *kind, int *idx, char *devId, size_t n) { (void)kind; (void)idx; (void)devId; (void)n; return false; }
bool JsPad_FirstId(char *out, size_t n) { (void)out; (void)n; return false; }
int JsPad_ListIds(char ids[][40], int max) { (void)ids; (void)max; return 0; }
int JsPad_ListDevs(int js[], char ids[][40], int max) { (void)js; (void)ids; (void)max; return 0; }
unsigned JsPad_Presses(int js) { (void)js; return 0; }
bool JsPad_DownOn(int js, int kind, int idx) { (void)js; (void)kind; (void)idx; return false; }
unsigned JsPad_LastPress(int js, int *kind, int *idx) { (void)js; (void)kind; (void)idx; return 0; }

#endif
