/* bluez.h - Bluetooth for the Controllers screen through BlueZ on the system bus (dbus.h): the
 * device list (ObjectManager.GetManagedObjects: Device1 and Battery1), discovery (Adapter1
 * StartDiscovery / StopDiscovery), pairing (Device1 Pair, Trusted = true, Connect, with NSO as a
 * NoInputNoOutput agent) and removal (Device1 Disconnect, Adapter1 RemoveDevice).
 * One worker thread owns the connection, so the screen never waits on the bus: Bz_Start / Bz_Stop
 * with the screen, requests (Bz_Scan, Bz_Pair, Bz_Remove) are taken by the worker, results are copied
 * out under a lock (Bz_Devices, Bz_Op, Bz_Battery). A device is a game pad when BlueZ says so (Icon
 * input-gaming, a joystick / gamepad Class of Device or Appearance: ctrl.h Bt_ClassIsPad /
 * Bt_AppearanceIsPad). Saved devices (BlueZ has them, no RSSI, not connected) are listed after the ones
 * in range. A failed Pair / Connect / Remove ends with BlueZ's error (Bz_OpError, and stderr).
 * Bz_ParseObjects is pure (dbus_test.c); the worker runs against a fake BlueZ in bluez_test.c. */
#ifndef NSO_BLUEZ_H
#define NSO_BLUEZ_H

#include <dirent.h>
#include <pthread.h>
#include <strings.h>
#include "ctrl.h"
#include "dbus.h"

#define BZ_MAX 64                 /* BlueZ devices kept (game pads or not) */
#define BZ_AGENT "/nso/agent"
enum { BZ_OP_NONE = 0, BZ_OP_PAIR, BZ_OP_REMOVE };

/* GetManagedObjects' body (a{oa{sa{sv}}}) into out (every Device1, its Battery1 percentage or -1);
 * the first adapter's path and Powered. Returns the device count, -1 when the body is malformed. */
static inline int Bz_ParseObjects(DbusR *r, const char *sig, BtDev *out, int max, char *adapter, size_t an, bool *powered)
{
    size_t end1;
    int n = 0;
    if (adapter && an) adapter[0] = '\0';
    if (powered) *powered = false;
    if (!sig || strcmp(sig, "a{oa{sa{sv}}}") != 0) return -1;
    Dbus_RArray(r, 8, &end1);
    while (!r->err && r->pos < end1) {
        BtDev d = { 0 };
        bool isDev = false, isAdapter = false, adPowered = false;
        char icon[32] = "", alias[64] = "";
        unsigned cls = 0, app = 0;
        size_t end2;
        d.battery = -1;
        Dbus_RPad(r, 8);
        Ctrl_Copy(d.path, sizeof(d.path), Dbus_RStr(r));
        Dbus_RArray(r, 8, &end2);
        while (!r->err && r->pos < end2) {
            const char *iface;
            size_t end3;
            Dbus_RPad(r, 8);
            iface = Dbus_RStr(r);
            bool dev = !strcmp(iface, "org.bluez.Device1"), bat = !strcmp(iface, "org.bluez.Battery1");
            bool ad = !strcmp(iface, "org.bluez.Adapter1");
            if (dev) isDev = true;
            if (ad) isAdapter = true;
            Dbus_RArray(r, 8, &end3);
            while (!r->err && r->pos < end3) {
                const char *key;
                DbusVal v;
                Dbus_RPad(r, 8);
                key = Dbus_RStr(r);
                Dbus_RVariant(r, &v);
                if (r->err) break;
                if (dev) {
                    if (!strcmp(key, "Address") && v.s) Ctrl_Copy(d.mac, sizeof(d.mac), v.s);
                    else if (!strcmp(key, "Name") && v.s) Ctrl_Copy(d.name, sizeof(d.name), v.s);
                    else if (!strcmp(key, "Alias") && v.s) Ctrl_Copy(alias, sizeof(alias), v.s);
                    else if (!strcmp(key, "Icon") && v.s) Ctrl_Copy(icon, sizeof(icon), v.s);
                    else if (!strcmp(key, "Adapter") && v.s) Ctrl_Copy(d.adapter, sizeof(d.adapter), v.s);
                    else if (!strcmp(key, "Class") && v.t == 'u') cls = (unsigned)v.u;
                    else if (!strcmp(key, "Appearance") && v.t == 'q') app = (unsigned)v.u;
                    else if (!strcmp(key, "Paired") && v.t == 'b') d.paired = v.u != 0;
                    else if (!strcmp(key, "Bonded") && v.t == 'b') d.bonded = v.u != 0;
                    else if (!strcmp(key, "RSSI")) d.seen = true;   /* only there while discovery sees it */
                    else if (!strcmp(key, "Trusted") && v.t == 'b') d.trusted = v.u != 0;
                    else if (!strcmp(key, "Connected") && v.t == 'b') d.connected = v.u != 0;
                } else if (bat) {
                    if (!strcmp(key, "Percentage") && v.t == 'y' && v.u <= 100) d.battery = (int)v.u;
                } else if (ad) {
                    if (!strcmp(key, "Powered") && v.t == 'b') adPowered = v.u != 0;
                }
            }
        }
        if (r->err) break;
        if (isAdapter && adapter && an && !adapter[0]) {
            Ctrl_Copy(adapter, an, d.path);
            if (powered) *powered = adPowered;
        }
        if (!isDev || !Bt_IsMac(d.mac) || n >= max) continue;
        if (!d.name[0]) Ctrl_Copy(d.name, sizeof(d.name), alias[0] ? alias : d.mac);
        d.gaming = !strcmp(icon, "input-gaming");
        d.pad = d.gaming || Bt_ClassIsPad(cls) || Bt_AppearanceIsPad(app);
        out[n++] = d;
    }
    return r->err ? -1 : n;
}

/* ---- the worker ---- */

static struct {
    pthread_t th;
    pthread_mutex_t mu;
    bool running;
    volatile bool stop;
    /* requests (mu) */
    bool wantScan;
    char pairMac[18], removeMac[18];
    /* results (mu) */
    BtDev dev[BZ_MAX];
    int n;
    bool missing, listed;
    int op, opResult;          /* BZ_OP_*, 0 running / 1 ok / -1 failed */
    int opStep;                /* BT_STEP_* while pairing */
    unsigned opSeq;            /* +1 when an operation ends */
    char opName[64];
    char opErr[128];           /* why the last operation failed (BlueZ's message, else its error name) */
    char lastName[96], lastMsg[128];   /* the last BlueZ error reply (worker only) */
} bz = { .mu = PTHREAD_MUTEX_INITIALIZER };

/* The agent: pairing needs no PIN or passkey on a NoInputNoOutput agent; confirmations and
 * authorizations are accepted (the player chose the device), legacy PIN / passkey requests get 0000. */
static inline void Bz_OnMsg(DbusConn *c, const DbusMsg *m, void *ctx)
{
    (void)ctx;
    if (m->type != DBUS_CALL) return;
    if (Dbus_Is(m->path, BZ_AGENT) && Dbus_Is(m->iface, "org.bluez.Agent1")) {
        /* Legacy PIN pairing (some pads, e.g. when they reconnect and ask again): answer the Bluetooth
         * default PIN "0000" / passkey 0 instead of refusing, so pairing is not aborted. */
        if (Dbus_Is(m->member, "RequestPinCode")) {
            DbusW w = { 0 };
            Dbus_WStr(&w, "0000");
            Dbus_Reply(c, m, NULL, "s", &w);
            Dbus_WFree(&w);
        } else if (Dbus_Is(m->member, "RequestPasskey")) {
            DbusW w = { 0 };
            Dbus_WU32(&w, 0);
            Dbus_Reply(c, m, NULL, "u", &w);
            Dbus_WFree(&w);
        } else
            Dbus_Reply(c, m, NULL, NULL, NULL);
        return;
    }
    Dbus_Reply(c, m, "org.freedesktop.DBus.Error.UnknownMethod", NULL, NULL);
}

/* A BlueZ method call: true on a normal reply. err (optional) gets the error name. */
static inline bool Bz_Call(DbusConn *c, const char *path, const char *iface, const char *member, const char *sig,
                    const DbusW *body, int ms, char *err, size_t en)
{
    DbusMsg r;
    unsigned char *b = Dbus_Call(c, "org.bluez", path, iface, member, sig, body, ms, &bz.stop, Bz_OnMsg, NULL, &r);
    bool ok = b && r.type == DBUS_RETURN;
    bz.lastName[0] = bz.lastMsg[0] = '\0';
    if (b && !ok) {   /* an error reply: its name, and the text it carries */
        Ctrl_Copy(bz.lastName, sizeof(bz.lastName), r.error ? r.error : "");
        if (r.sig && r.sig[0] == 's') Ctrl_Copy(bz.lastMsg, sizeof(bz.lastMsg), Dbus_RStr(&r.body));
    } else if (!b) {
        Ctrl_Copy(bz.lastName, sizeof(bz.lastName), "timeout");
    }
    if (err && en) Ctrl_Copy(err, en, b && r.error ? r.error : b ? "" : "timeout");
    free(b);
    return ok;
}

static inline bool Bz_SetBool(DbusConn *c, const char *path, const char *iface, const char *prop, bool v)
{
    DbusW w = { 0 };
    bool ok;
    Dbus_WStr(&w, iface);
    Dbus_WStr(&w, prop);
    Dbus_WSig(&w, "b");
    Dbus_WBool(&w, v);
    ok = !w.err && Bz_Call(c, path, "org.freedesktop.DBus.Properties", "Set", "ssv", &w, 5000, NULL, 0);
    Dbus_WFree(&w);
    return ok;
}

static inline bool Bz_CallPath(DbusConn *c, const char *path, const char *iface, const char *member, const char *arg, int ms)
{
    DbusW w = { 0 };
    bool ok;
    Dbus_WStr(&w, arg);
    ok = !w.err && Bz_Call(c, path, iface, member, "o", &w, ms, NULL, 0);
    Dbus_WFree(&w);
    return ok;
}

/* The device list into bz (and the adapter). */
static inline bool Bz_Refresh(DbusConn *c, char *adapter, size_t an, bool *powered)
{
    DbusMsg r;
    BtDev *tmp = malloc(sizeof(BtDev) * BZ_MAX);
    unsigned char *b;
    int n = -1;
    if (!tmp) return false;
    b = Dbus_Call(c, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL, NULL,
                  5000, &bz.stop, Bz_OnMsg, NULL, &r);
    if (b && r.type == DBUS_RETURN) n = Bz_ParseObjects(&r.body, r.sig, tmp, BZ_MAX, adapter, an, powered);
    free(b);
    pthread_mutex_lock(&bz.mu);
    if (n >= 0) {
        memcpy(bz.dev, tmp, sizeof(BtDev) * (size_t)n);
        bz.n = n;
        bz.listed = true;
        bz.missing = !adapter[0];   /* BlueZ runs, no adapter */
    } else if (b) {
        bz.missing = true;          /* no BlueZ on the bus */
    }
    pthread_mutex_unlock(&bz.mu);
    free(tmp);
    return n >= 0;
}

static inline bool Bz_Find(const char *mac, BtDev *d)
{
    bool found = false;
    pthread_mutex_lock(&bz.mu);
    for (int i = 0; i < bz.n && !found; i++) if (!strcasecmp(bz.dev[i].mac, mac)) { *d = bz.dev[i]; found = true; }
    pthread_mutex_unlock(&bz.mu);
    return found;
}

/* An operation ended. On failure what failed (what, e.g. "Pair") and BlueZ's last error go to stderr and
 * to the screen's message (opErr: BlueZ's text, else its error name without the namespace). */
static inline void Bz_OpEnd(int result, const char *what, const char *mac)
{
    char shown[128] = "";
    if (result < 0) {
        const char *dot = strrchr(bz.lastName, '.');
        Ctrl_Copy(shown, sizeof(shown), bz.lastMsg[0] ? bz.lastMsg : dot ? dot + 1 : bz.lastName);
        fprintf(stderr, "NSO: bluetooth %s %s failed: %s%s%s\n", what ? what : "?", mac ? mac : "",
                bz.lastName[0] ? bz.lastName : "no error from BlueZ", bz.lastMsg[0] ? ": " : "", bz.lastMsg);
    }
    pthread_mutex_lock(&bz.mu);
    Ctrl_Copy(bz.opErr, sizeof(bz.opErr), shown);
    bz.opResult = result;
    bz.opSeq++;
    pthread_mutex_unlock(&bz.mu);
}

static inline void Bz_Step(int step)
{
    pthread_mutex_lock(&bz.mu);
    bz.opStep = step;
    pthread_mutex_unlock(&bz.mu);
}

/* Pair (unless paired or bonded), trust (unless trusted), connect (unless connected): the same steps as
 * before, on the bus. Any BlueZ error ends it with that error. */
static inline void Bz_DoPair(DbusConn *c, const char *mac, char *adapter, size_t an, bool *powered)
{
    BtDev d;
    char err[96];
    bool ok = true;
    const char *what = "Pair";
    if (!Bz_Find(mac, &d)) {
        bz.lastName[0] = bz.lastMsg[0] = '\0';
        Ctrl_Copy(bz.lastName, sizeof(bz.lastName), "org.bluez.Error.DoesNotExist");
        Bz_OpEnd(-1, "Connect", mac);
        return;
    }
    if (!d.paired && !d.bonded) {
        Bz_Step(BT_STEP_PAIR);
        ok = Bz_Call(c, d.path, "org.bluez.Device1", "Pair", NULL, NULL, 60000, err, sizeof(err))
             || !strcmp(err, "org.bluez.Error.AlreadyExists");
    }
    if (ok && !d.trusted) {
        Bz_Step(BT_STEP_TRUST);
        what = "Trust";
        ok = Bz_SetBool(c, d.path, "org.bluez.Device1", "Trusted", true);
    }
    if (ok && !d.connected) {
        Bz_Step(BT_STEP_CONNECT);
        what = "Connect";
        ok = Bz_Call(c, d.path, "org.bluez.Device1", "Connect", NULL, NULL, 30000, err, sizeof(err))
             || !strcmp(err, "org.bluez.Error.AlreadyConnected");
    }
    Bz_Refresh(c, adapter, an, powered);
    if (ok && Bz_Find(mac, &d) && !d.connected) {   /* BlueZ said yes but the pad is not connected */
        ok = false;
        bz.lastName[0] = bz.lastMsg[0] = '\0';
        Ctrl_Copy(bz.lastName, sizeof(bz.lastName), "not connected");
    }
    Bz_OpEnd(ok ? 1 : -1, what, mac);
}

/* Disconnect (when connected), then the adapter that has the device forgets it, paired or not (unpaired,
 * gone from the list). */
static inline void Bz_DoRemove(DbusConn *c, const char *mac, char *adapter, size_t an, bool *powered)
{
    BtDev d;
    bool ok;
    if (!Bz_Find(mac, &d)) {
        bz.lastName[0] = bz.lastMsg[0] = '\0';
        Ctrl_Copy(bz.lastName, sizeof(bz.lastName), "org.bluez.Error.DoesNotExist");
        Bz_OpEnd(-1, "Remove", mac);
        return;
    }
    if (d.connected) Bz_Call(c, d.path, "org.bluez.Device1", "Disconnect", NULL, NULL, 10000, NULL, 0);
    ok = Bz_CallPath(c, d.adapter[0] ? d.adapter : adapter, "org.bluez.Adapter1", "RemoveDevice", d.path, 10000);
    Bz_Refresh(c, adapter, an, powered);
    if (ok && Bz_Find(mac, &d)) {   /* BlueZ said yes but it is still listed */
        ok = false;
        bz.lastName[0] = bz.lastMsg[0] = '\0';
        Ctrl_Copy(bz.lastName, sizeof(bz.lastName), "still listed");
    }
    Bz_OpEnd(ok ? 1 : -1, "Remove", mac);
}

/* ---- connected in BlueZ, but no input node (the HID driver gave up setting the pad up) ---- */

#define BZ_INPUT_WAIT   15.0  /* seconds after BlueZ says connected before the input node must exist
                                 (a HID driver's setup can take several seconds of retries) */
#define BZ_INPUT_FAILED 8.0   /* seconds when the pad's HID device is there with no driver: its driver's
                                 setup failed (a failing setup gives up after ~5 s; a good one binds in ~1 s) */
#define BZ_INPUT_TRIES  1     /* reconnects tried for one connection with no HID device at all. One whose
                                 driver setup failed is not reconnected: the pad has stopped answering
                                 and powers down (BlueZ: "Host is down"), so a reconnect only drops it */

typedef struct { char mac[18]; double since; int tries; bool reported; } BzWatch;

/* True when some <root>/{event,js}* (root: /sys/class/input) has this Bluetooth address as its uniq.
 * A uniq is "aa:bb:cc:dd:ee:ff" (17 characters): read it whole, or no pad would ever match. */
static inline bool Bz_HasInputNodeIn(const char *root, const char *mac)
{
    char want[13], have[64], got[13], path[320];
    DIR *dir;
    struct dirent *e;
    bool found = false;
    if (!Ctrl_MacHex(mac, want)) return false;
    dir = opendir(root);
    if (!dir) return true;   /* nothing to look at: never treat the pad as missing */
    while (!found && (e = readdir(dir))) {
        if (strncmp(e->d_name, "event", 5) && strncmp(e->d_name, "js", 2)) continue;
        snprintf(path, sizeof(path), "%s/%s/device/uniq", root, e->d_name);
        if (Ctrl_ReadLine(path, have, sizeof(have)) && Ctrl_MacHex(have, got) && !strcmp(got, want)) found = true;
    }
    closedir(dir);
    return found;
}

static inline bool Bz_HasInputNode(const char *mac) { return Bz_HasInputNodeIn("/sys/class/input", mac); }

/* True when some <root>/<hid device> (root: /sys/bus/hid/devices) has this address as HID_UNIQ in its
 * uevent and no driver bound: the kernel made the HID device, but its driver's setup failed. */
static inline bool Bz_HidUnboundIn(const char *root, const char *mac)
{
    char want[13], got[13], path[320], line[128];
    DIR *dir;
    struct dirent *e;
    bool found = false;
    if (!Ctrl_MacHex(mac, want)) return false;
    dir = opendir(root);
    if (!dir) return false;
    while (!found && (e = readdir(dir))) {
        FILE *f;
        bool match = false;
        if (e->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%s/uevent", root, e->d_name);
        if (!(f = fopen(path, "r"))) continue;
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = '\0';
            if (!strncmp(line, "HID_UNIQ=", 9) && Ctrl_MacHex(line + 9, got) && !strcmp(got, want)) match = true;
        }
        fclose(f);
        snprintf(path, sizeof(path), "%s/%s/driver", root, e->d_name);
        if (match && access(path, F_OK) != 0) found = true;
    }
    closedir(dir);
    return found;
}

static inline BzWatch *Bz_WatchFor(BzWatch *w, int *n, const char *mac)
{
    for (int i = 0; i < *n; i++) if (!strcasecmp(w[i].mac, mac)) return &w[i];
    if (*n >= BZ_MAX) return NULL;
    w[*n] = (BzWatch){ 0 };
    Ctrl_Copy(w[*n].mac, sizeof(w[*n].mac), mac);
    w[*n].since = Dbus_Now();
    return &w[(*n)++];
}

static inline void Bz_WatchDrop(BzWatch *w, int *n, int i)
{
    w[i] = w[--*n];
}

/* Report to the Controllers screen (same path as a failed connect) and stderr. */
static inline void Bz_ReportNoInput(const BtDev *d, const char *why)
{
    fprintf(stderr, "NSO: bluetooth input %s failed: %s\n", d->mac, why);
    pthread_mutex_lock(&bz.mu);
    Ctrl_Copy(bz.opErr, sizeof(bz.opErr), why);
    Ctrl_Copy(bz.opName, sizeof(bz.opName), d->name);
    bz.op = BZ_OP_PAIR;
    bz.opResult = -1;
    bz.opSeq++;
    pthread_mutex_unlock(&bz.mu);
}

/* Every paired pad BlueZ reports connected must get an input node within BZ_INPUT_WAIT; otherwise
 * disconnect and connect again (up to BZ_INPUT_TRIES), then tell the player. Generic: any pad.
 * Conservative: a pad with an input node is never touched, and the wait starts again at every
 * connection (a pad that is not connected is forgotten). */
static inline void Bz_CheckInputs(DbusConn *c, BzWatch *w, int *wn)
{
    BtDev devs[BZ_MAX];
    int n;
    bool busy;
    double now = Dbus_Now();
    pthread_mutex_lock(&bz.mu);
    n = bz.n;
    memcpy(devs, bz.dev, sizeof(BtDev) * (size_t)n);
    busy = bz.op != BZ_OP_NONE && bz.opResult == 0;
    pthread_mutex_unlock(&bz.mu);
    if (busy) return;
    for (int i = 0; i < *wn; ) {   /* forget pads BlueZ no longer knows or that are not connected (kept a
                                      minute after our own reconnect, so it is tried only once) */
        bool still = false;
        for (int k = 0; k < n; k++)
            if (!strcasecmp(devs[k].mac, w[i].mac)
                && (devs[k].connected || (w[i].tries > 0 && now - w[i].since < 60.0))) still = true;
        if (still) i++; else Bz_WatchDrop(w, wn, i);
    }
    for (int k = 0; k < n; k++) {
        BtDev *d = &devs[k];
        BzWatch *e;
        if (!d->pad || !d->connected || !(d->paired || d->bonded)) continue;
        if (Bz_HasInputNode(d->mac)) {
            for (int i = 0; i < *wn; i++) if (!strcasecmp(w[i].mac, d->mac)) { Bz_WatchDrop(w, wn, i); break; }
            continue;
        }
        e = Bz_WatchFor(w, wn, d->mac);
        bool unbound = Bz_HidUnboundIn("/sys/bus/hid/devices", d->mac);
        if (!e || now - e->since < (unbound ? BZ_INPUT_FAILED : BZ_INPUT_WAIT)) continue;
        if (unbound) {   /* left connected; the player is told what helps */
            if (!e->reported) {
                e->reported = true;
                Bz_ReportNoInput(d, "connected, but the system could not set the controller up: "
                                    "turn it off and on, or remove it and pair it again");
            }
            continue;
        }
        if (e->tries < BZ_INPUT_TRIES) {
            e->tries++;
            e->since = now;
            fprintf(stderr, "NSO: bluetooth input %s: connected but no input node, reconnecting (%d/%d)\n",
                    d->mac, e->tries, BZ_INPUT_TRIES);
            Bz_Call(c, d->path, "org.bluez.Device1", "Disconnect", NULL, NULL, 10000, NULL, 0);
            Bz_Call(c, d->path, "org.bluez.Device1", "Connect", NULL, NULL, 30000, NULL, 0);
        } else if (!e->reported) {
            e->reported = true;
            Bz_ReportNoInput(d, "connected, but no controller input appeared");
        }
    }
}

static inline void *Bz_Main(void *arg)
{
    DbusConn c;
    char path[256], adapter[64] = "";
    bool scanning = false, powered = false;
    double next = 0.0, nextInput = 0.0;
    BzWatch watch[BZ_MAX];
    int nwatch = 0;
    (void)arg;
    Dbus_SystemPath(path, sizeof(path));
    if (!Dbus_Open(&c, path)) {
        pthread_mutex_lock(&bz.mu);
        bz.missing = true;
        pthread_mutex_unlock(&bz.mu);
        return NULL;
    }
    {   /* the pairing agent of this connection (gone with it) */
        DbusW w = { 0 };
        Dbus_WStr(&w, BZ_AGENT);
        Dbus_WStr(&w, "NoInputNoOutput");
        Bz_Call(&c, "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent", "os", &w, 5000, NULL, 0);
        Dbus_WFree(&w);
    }
    while (!bz.stop) {
        bool want;
        char pair[18], rem[18];
        pthread_mutex_lock(&bz.mu);
        want = bz.wantScan;
        Ctrl_Copy(pair, sizeof(pair), bz.pairMac);
        Ctrl_Copy(rem, sizeof(rem), bz.removeMac);
        bz.pairMac[0] = bz.removeMac[0] = '\0';
        pthread_mutex_unlock(&bz.mu);
        if (Dbus_Now() >= next) {
            Bz_Refresh(&c, adapter, sizeof(adapter), &powered);
            next = Dbus_Now() + (scanning ? 1.0 : 3.0);
        }
        if (adapter[0] && want != scanning) {
            if (want && !powered) powered = Bz_SetBool(&c, adapter, "org.bluez.Adapter1", "Powered", true);
            if (Bz_Call(&c, adapter, "org.bluez.Adapter1", want ? "StartDiscovery" : "StopDiscovery", NULL, NULL,
                        5000, NULL, 0) || !want)
                scanning = want;
            else
                want = scanning;   /* retried on the next turn */
            next = 0.0;
        }
        if (pair[0]) Bz_DoPair(&c, pair, adapter, sizeof(adapter), &powered);
        if (rem[0]) Bz_DoRemove(&c, rem, adapter, sizeof(adapter), &powered);
        if (Dbus_Now() >= nextInput) {
            Bz_CheckInputs(&c, watch, &nwatch);
            nextInput = Dbus_Now() + 1.0;
        }
        {   /* agent calls between requests */
            size_t len;
            unsigned char *b = Dbus_Recv(&c, 100, &len);
            DbusMsg m;
            if (!b && len == SIZE_MAX) break;
            if (b && Dbus_Parse(b, len, &m)) Bz_OnMsg(&c, &m, NULL);
            free(b);
        }
    }
    Dbus_Close(&c);   /* BlueZ ends our discovery and drops the agent with the connection */
    return NULL;
}

static inline void Bz_Start(void)
{
    if (bz.running) return;
    pthread_mutex_lock(&bz.mu);
    bz.stop = false;
    bz.wantScan = false;
    bz.pairMac[0] = bz.removeMac[0] = '\0';
    bz.missing = bz.listed = false;
    bz.op = BZ_OP_NONE;
    pthread_mutex_unlock(&bz.mu);
    bz.running = pthread_create(&bz.th, NULL, Bz_Main, NULL) == 0;
    if (!bz.running) bz.missing = true;
}

static inline void Bz_Stop(void)
{
    if (!bz.running) return;
    bz.stop = true;
    pthread_join(bz.th, NULL);
    bz.running = false;
}

static inline void Bz_Scan(bool on)
{
    pthread_mutex_lock(&bz.mu);
    bz.wantScan = on;
    pthread_mutex_unlock(&bz.mu);
}

static inline void Bz_Request(int op, const BtDev *d)
{
    pthread_mutex_lock(&bz.mu);
    Ctrl_Copy(op == BZ_OP_PAIR ? bz.pairMac : bz.removeMac, sizeof(bz.pairMac), d->mac);
    Ctrl_Copy(bz.opName, sizeof(bz.opName), d->name);
    bz.op = op;
    bz.opResult = 0;
    bz.opStep = op == BZ_OP_PAIR ? BT_STEP_PAIR : BT_STEP_NONE;
    pthread_mutex_unlock(&bz.mu);
}
static inline void Bz_Pair(const BtDev *d) { Bz_Request(BZ_OP_PAIR, d); }
static inline void Bz_Remove(const BtDev *d) { Bz_Request(BZ_OP_REMOVE, d); }

/* The game pads BlueZ knows (Search for Controllers); *missing: no bus, BlueZ or adapter. */
static inline int Bz_Devices(BtDev *out, int max, bool *missing)
{
    int n = 0;
    pthread_mutex_lock(&bz.mu);
    for (int pass = 0; pass < 2; pass++)   /* in range (connected, or discovery sees it) first, then the saved ones */
        for (int i = 0; i < bz.n && n < max; i++)
            if (bz.dev[i].pad && (bz.dev[i].connected || bz.dev[i].seen) == (pass == 0)) out[n++] = bz.dev[i];
    if (missing) *missing = bz.missing;
    pthread_mutex_unlock(&bz.mu);
    return n;
}

/* The current / last operation: BZ_OP_*, its step, result (0 running) and a count of ended ones. */
static inline int Bz_Op(int *step, int *result, unsigned *seq, char *name, size_t nn)
{
    int op;
    pthread_mutex_lock(&bz.mu);
    op = bz.op;
    if (step) *step = bz.opStep;
    if (result) *result = bz.opResult;
    if (seq) *seq = bz.opSeq;
    if (name && nn) Ctrl_Copy(name, nn, bz.opName);
    pthread_mutex_unlock(&bz.mu);
    return op;
}

/* Why the last operation failed (empty when it did not). */
static inline void Bz_OpError(char *out, size_t n)
{
    pthread_mutex_lock(&bz.mu);
    Ctrl_Copy(out, n, bz.opErr);
    pthread_mutex_unlock(&bz.mu);
}

/* BlueZ's battery level (Battery1) of the device with this address (sysfs uniq), -1 unknown. */
static inline int Bz_Battery(const char *uniq)
{
    char want[13], have[13];
    int pct = -1;
    if (!Ctrl_MacHex(uniq, want)) return -1;
    pthread_mutex_lock(&bz.mu);
    for (int i = 0; i < bz.n && pct < 0; i++)
        if (Ctrl_MacHex(bz.dev[i].mac, have) && !strcmp(have, want)) pct = bz.dev[i].battery;
    pthread_mutex_unlock(&bz.mu);
    return pct;
}

#endif /* NSO_BLUEZ_H */
