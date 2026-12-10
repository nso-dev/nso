#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
/* bluez_test.c - bluez.h's worker against a fake BlueZ on a private bus socket (DBUS_SYSTEM_BUS_ADDRESS):
 * a tiny D-Bus peer that answers Hello, GetManagedObjects, RegisterAgent, Start/StopDiscovery, Pair, Connect,
 * Disconnect, Properties.Set and Adapter1.RemoveDevice over a device table, and logs every call.
 * Tests: the list (in range first, saved after), Remove on an unpaired saved device (RemoveDevice on the
 * device's own adapter, no Pair), Connect without Pair for a paired / bonded device, and the BlueZ error
 * of a failed Pair / Remove reaching the operation's result.
 * `bluez_test --serve <socket>` only runs the fake with a demo list, for trying the Controllers screen
 * (DBUS_SYSTEM_BUS_ADDRESS=unix:path=<socket>) without touching any real device. */
#define LANG_IMPLEMENTATION
#include <sys/stat.h>
#include <sys/un.h>
#include "bluez.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* ---- the fake BlueZ ---- */

typedef struct {
    char path[96], mac[18], name[64], icon[24], adapter[32];
    bool paired, bonded, trusted, connected, rssi;
    char pairErr[48], connectErr[48], removeErr[48];   /* a BlueZ error name to answer with */
} FDev;

static struct {
    pthread_mutex_t mu;
    pthread_t th;
    FDev d[16];
    int n;
    char log[64][220];
    int logN;
    char sock[108];
    int lfd;
    volatile bool stop;
} fk = { .mu = PTHREAD_MUTEX_INITIALIZER, .lfd = -1 };

static void FkAdd(const char *name, const char *mac, const char *icon, const char *adapter,
                  bool paired, bool bonded, bool trusted, bool connected, bool rssi)
{
    FDev *d = &fk.d[fk.n++];
    *d = (FDev){ .paired = paired, .bonded = bonded, .trusted = trusted, .connected = connected, .rssi = rssi };
    snprintf(d->name, sizeof(d->name), "%s", name);
    snprintf(d->mac, sizeof(d->mac), "%s", mac);
    snprintf(d->icon, sizeof(d->icon), "%s", icon);
    snprintf(d->adapter, sizeof(d->adapter), "%s", adapter);
    snprintf(d->path, sizeof(d->path), "/org/bluez/hci0/dev_%.2s_%.2s_%.2s_%.2s_%.2s_%.2s", mac, mac + 3, mac + 6, mac + 9, mac + 12, mac + 15);
}

static FDev *FkByPath(const char *path)
{
    for (int i = 0; i < fk.n; i++) if (path && !strcmp(fk.d[i].path, path)) return &fk.d[i];
    return NULL;
}

static void FkLog(const char *member, const char *path, const char *arg)
{
    if (fk.logN < 64) snprintf(fk.log[fk.logN++], sizeof(fk.log[0]), "%s %s %s", member, path ? path : "", arg ? arg : "");
}

/* index of the first log line starting with this text, -1 none */
static int LogFind(const char *start)
{
    int at = -1;
    pthread_mutex_lock(&fk.mu);
    for (int i = 0; i < fk.logN && at < 0; i++) if (!strncmp(fk.log[i], start, strlen(start))) at = i;
    pthread_mutex_unlock(&fk.mu);
    return at;
}

static void PropStr(DbusW *w, const char *k, const char *t, const char *v)
{
    Dbus_WPad(w, 8); Dbus_WStr(w, k); Dbus_WSig(w, t); Dbus_WStr(w, v);
}
static void PropBool(DbusW *w, const char *k, bool v)
{
    Dbus_WPad(w, 8); Dbus_WStr(w, k); Dbus_WSig(w, "b"); Dbus_WBool(w, v);
}
static void PropI16(DbusW *w, const char *k, int16_t v)
{
    unsigned char b[2] = { (unsigned char)v, (unsigned char)((uint16_t)v >> 8) };
    Dbus_WPad(w, 8); Dbus_WStr(w, k); Dbus_WSig(w, "n"); Dbus_WPad(w, 2); Dbus_WRaw(w, b, 2);
}

static void FkObjects(DbusW *w)
{
    DbusArr top = Dbus_WArrayBegin(w, 8);
    Dbus_WPad(w, 8); Dbus_WStr(w, "/org/bluez/hci0");
    DbusArr ifs = Dbus_WArrayBegin(w, 8);
    Dbus_WPad(w, 8); Dbus_WStr(w, "org.bluez.Adapter1");
    DbusArr ap = Dbus_WArrayBegin(w, 8);
    PropStr(w, "Address", "s", "00:11:22:33:44:55");
    PropBool(w, "Powered", true);
    Dbus_WArrayEnd(w, ap);
    Dbus_WArrayEnd(w, ifs);
    for (int i = 0; i < fk.n; i++) {
        const FDev *d = &fk.d[i];
        Dbus_WPad(w, 8); Dbus_WStr(w, d->path);
        DbusArr di = Dbus_WArrayBegin(w, 8);
        Dbus_WPad(w, 8); Dbus_WStr(w, "org.bluez.Device1");
        DbusArr p = Dbus_WArrayBegin(w, 8);
        PropStr(w, "Address", "s", d->mac);
        PropStr(w, "Name", "s", d->name);
        PropStr(w, "Alias", "s", d->name);
        if (d->icon[0]) PropStr(w, "Icon", "s", d->icon);
        PropBool(w, "Paired", d->paired);
        PropBool(w, "Bonded", d->bonded);
        PropBool(w, "Trusted", d->trusted);
        PropBool(w, "Connected", d->connected);
        PropStr(w, "Adapter", "o", d->adapter);
        if (d->rssi) PropI16(w, "RSSI", -60);   /* only while discovery sees the device */
        Dbus_WArrayEnd(w, p);
        Dbus_WArrayEnd(w, di);
    }
    Dbus_WArrayEnd(w, top);
}

static void FkErr(DbusConn *c, const DbusMsg *m, const char *err, const char *member)
{
    DbusW w = { 0 };
    char text[96];
    snprintf(text, sizeof(text), "fake %s refused", member);
    Dbus_WStr(&w, text);
    Dbus_Reply(c, m, err, "s", &w);
    Dbus_WFree(&w);
}

static void FkHandle(DbusConn *c, const DbusMsg *m)
{
    pthread_mutex_lock(&fk.mu);
    if (Dbus_Is(m->member, "Hello")) {
        DbusW w = { 0 };
        Dbus_WStr(&w, ":1.77");
        Dbus_Reply(c, m, NULL, "s", &w);
        Dbus_WFree(&w);
    } else if (Dbus_Is(m->member, "GetManagedObjects")) {
        DbusW w = { 0 };
        FkObjects(&w);
        Dbus_Reply(c, m, NULL, "a{oa{sa{sv}}}", &w);
        Dbus_WFree(&w);
    } else if (Dbus_Is(m->member, "RemoveDevice")) {
        DbusR r = m->body;
        const char *arg = Dbus_RStr(&r);
        FDev *d = FkByPath(arg);
        FkLog("RemoveDevice", m->path, arg);
        if (!d) FkErr(c, m, "org.bluez.Error.DoesNotExist", "RemoveDevice");
        else if (d->removeErr[0]) FkErr(c, m, d->removeErr, "RemoveDevice");
        else {
            *d = fk.d[--fk.n];   /* gone; the last device takes its place (the tests look devices up by name) */
            Dbus_Reply(c, m, NULL, NULL, NULL);
        }
    } else if (Dbus_Is(m->member, "Pair") || Dbus_Is(m->member, "Connect") || Dbus_Is(m->member, "Disconnect")) {
        FDev *d = FkByPath(m->path);
        FkLog(m->member, m->path, "");
        if (!d) FkErr(c, m, "org.bluez.Error.DoesNotExist", m->member);
        else if (Dbus_Is(m->member, "Pair") && d->pairErr[0]) FkErr(c, m, d->pairErr, "Pair");
        else if (Dbus_Is(m->member, "Connect") && d->connectErr[0]) FkErr(c, m, d->connectErr, "Connect");
        else {
            if (Dbus_Is(m->member, "Pair")) d->paired = d->bonded = true;
            if (Dbus_Is(m->member, "Connect")) d->connected = true;
            if (Dbus_Is(m->member, "Disconnect")) d->connected = false;
            Dbus_Reply(c, m, NULL, NULL, NULL);
        }
    } else if (Dbus_Is(m->member, "Set") && Dbus_Is(m->iface, "org.freedesktop.DBus.Properties")) {
        DbusR r = m->body;
        DbusVal v;
        const char *iface = Dbus_RStr(&r), *prop = Dbus_RStr(&r);
        FDev *d = FkByPath(m->path);
        (void)iface;
        Dbus_RVariant(&r, &v);
        FkLog("Set", m->path, prop);
        if (d && prop && !strcmp(prop, "Trusted")) d->trusted = v.u != 0;
        Dbus_Reply(c, m, d ? NULL : "org.bluez.Error.DoesNotExist", NULL, NULL);
    } else {   /* RegisterAgent, StartDiscovery, StopDiscovery, ... */
        FkLog(m->member ? m->member : "?", m->path, "");
        Dbus_Reply(c, m, NULL, NULL, NULL);
    }
    pthread_mutex_unlock(&fk.mu);
}

static bool FkAuth(int fd)
{
    char seen[64] = "";
    size_t n = 0;
    bool ok = false;
    for (;;) {   /* "\0AUTH EXTERNAL <hex>\r\n", then after our OK "BEGIN\r\n": byte by byte, nothing after it */
        char ch;
        if (recv(fd, &ch, 1, 0) <= 0) return false;
        if (n + 1 < sizeof(seen)) { seen[n++] = ch; seen[n] = '\0'; }
        if (!ok && ch == '\n') {
            static const char okLine[] = "OK 00112233445566778899aabbccddeeff\r\n";
            if (send(fd, okLine, sizeof(okLine) - 1, MSG_NOSIGNAL) < 0) return false;
            ok = true;
            n = 0;
            seen[0] = '\0';
        } else if (ok && ch == '\n') {
            return strstr(seen, "BEGIN") != NULL;
        }
    }
}

static void *FkMain(void *arg)
{
    (void)arg;
    while (!fk.stop) {
        struct pollfd pf = { fk.lfd, POLLIN, 0 };
        int fd;
        DbusConn c = { .fd = -1 };
        if (poll(&pf, 1, 100) <= 0) continue;
        fd = accept(fk.lfd, NULL, NULL);
        if (fd < 0) continue;
        if (FkAuth(fd)) {
            c.fd = fd;
            while (!fk.stop) {
                size_t len;
                unsigned char *b = Dbus_Recv(&c, 100, &len);
                DbusMsg m;
                if (!b) { if (len == SIZE_MAX) break; continue; }
                if (Dbus_Parse(b, len, &m) && m.type == DBUS_CALL) FkHandle(&c, &m);
                free(b);
            }
        }
        Dbus_Close(&c);
        if (c.fd < 0 && fd >= 0) close(fd);
    }
    return NULL;
}

static bool FkStart(const char *sock)
{
    struct sockaddr_un sa = { .sun_family = AF_UNIX };
    char addr[160];
    snprintf(fk.sock, sizeof(fk.sock), "%s", sock);
    snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", sock);
    unlink(sock);
    fk.lfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fk.lfd < 0 || bind(fk.lfd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(fk.lfd, 4) != 0) return false;
    snprintf(addr, sizeof(addr), "unix:path=%s", sock);
    setenv("DBUS_SYSTEM_BUS_ADDRESS", addr, 1);   /* NSO's bluez.h opens this, never the real system bus */
    return pthread_create(&fk.th, NULL, FkMain, NULL) == 0;
}

static void FkStop(void)
{
    fk.stop = true;
    pthread_join(fk.th, NULL);
    close(fk.lfd);
    unlink(fk.sock);
}

/* ---- the tests ---- */

static bool Wait(bool (*cond)(void), double sec)
{
    double until = Dbus_Now() + sec;
    while (Dbus_Now() < until) { if (cond()) return true; nanosleep(&(struct timespec){ 0, 20000000 }, NULL); }
    return cond();
}

static int listN(BtDev *out, int max) { bool missing; return Bz_Devices(out, max, &missing); }
static int wantN;
static bool Listed(void) { BtDev t[16]; return listN(t, 16) == wantN; }

static unsigned opSeq0;
static bool OpDone(void) { unsigned seq; int result; Bz_Op(NULL, &result, &seq, NULL, 0); return seq != opSeq0 && result != 0; }

/* runs one operation (BZ_OP_PAIR = connect, BZ_OP_REMOVE) on the device called name; its result 1 / -1 */
static int RunOp(int op, const char *name, char *err, size_t en)
{
    BtDev l[16];
    int n = listN(l, 16), found = -1, result = 0;
    for (int i = 0; i < n; i++) if (!strcmp(l[i].name, name)) found = i;
    CHECK(found >= 0);
    if (found < 0) return 0;
    Bz_Op(NULL, NULL, &opSeq0, NULL, 0);
    if (op == BZ_OP_PAIR) Bz_Pair(&l[found]); else Bz_Remove(&l[found]);
    CHECK(Wait(OpDone, 5.0));
    Bz_Op(NULL, &result, NULL, NULL, 0);
    if (err) Bz_OpError(err, en);
    return result;
}

static bool Has(const char *name)
{
    BtDev l[16];
    int n = listN(l, 16);
    for (int i = 0; i < n; i++) if (!strcmp(l[i].name, name)) return true;
    return false;
}

static void Demo(void)
{
    FkAdd("Gamepad nearby", "AA:BB:CC:00:00:01", "input-gaming", "/org/bluez/hci0", false, false, false, false, true);
    FkAdd("Gamepad connected", "AA:BB:CC:00:00:02", "input-gaming", "/org/bluez/hci0", true, true, true, true, false);
    FkAdd("Gamepad saved", "AA:BB:CC:00:00:03", "input-gaming", "/org/bluez/hci0", false, false, true, false, false);
    FkAdd("Gamepad paired, away", "AA:BB:CC:00:00:04", "input-gaming", "/org/bluez/hci0", true, true, true, false, false);
}

/* The input-node check reads a whole uniq ("aa:bb:cc:dd:ee:ff", 17 characters): with a short buffer
 * no pad ever matched and every connected pad was disconnected and connected again. */
static void TestInputNode(void)
{
    char root[64], path[160];
    FILE *f;
    snprintf(root, sizeof(root), "/tmp/nso-bz-input-%d", (int)getpid());
    snprintf(path, sizeof(path), "%s", root); mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/event25", root); mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/event25/device", root); mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/event25/device/uniq", root);
    f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) { fputs("C8:91:43:5E:CC:EB\n", f); fclose(f); }
    CHECK(Bz_HasInputNodeIn(root, "C8:91:43:5E:CC:EB"));
    CHECK(Bz_HasInputNodeIn(root, "c8:91:43:5e:cc:eb"));
    CHECK(!Bz_HasInputNodeIn(root, "E4:17:D8:9D:E2:06"));
    unlink(path);
    /* a HID device with that address and no driver: its driver's setup failed */
    snprintf(path, sizeof(path), "%s/event25/device/uevent", root);
    f = fopen(path, "w");
    if (f) { fputs("HID_ID=0005:0000057E:00002019\nHID_NAME=Pad\nHID_UNIQ=e4:17:d8:9d:e2:06\n", f); fclose(f); }
    snprintf(path, sizeof(path), "%s/event25", root);
    CHECK(Bz_HidUnboundIn(path, "E4:17:D8:9D:E2:06"));
    CHECK(!Bz_HidUnboundIn(path, "C8:91:43:5E:CC:EB"));
    snprintf(path, sizeof(path), "%s/event25/device/driver", root); mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/event25", root);
    CHECK(!Bz_HidUnboundIn(path, "E4:17:D8:9D:E2:06"));   /* bound: left alone */
    snprintf(path, sizeof(path), "%s/event25/device/driver", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/event25/device/uevent", root); unlink(path);
    snprintf(path, sizeof(path), "%s/event25/device", root); rmdir(path);
    snprintf(path, sizeof(path), "%s/event25", root); rmdir(path);
    rmdir(root);
}

int main(int argc, char **argv)
{
    char sock[108];
    BtDev l[16];
    char err[128];

    if (argc > 2 && !strcmp(argv[1], "--serve")) {
        Demo();
        if (!FkStart(argv[2])) { perror("fake bluez"); return 1; }
        printf("fake BlueZ on %s\n", argv[2]);
        fflush(stdout);
        pause();
        return 0;
    }

    TestInputNode();
    snprintf(sock, sizeof(sock), "/tmp/nso-bluez-test-%d.sock", (int)getpid());
    FkAdd("Near", "AA:BB:CC:00:00:01", "input-gaming", "/org/bluez/hci0", false, false, false, false, true);
    FkAdd("Saved", "AA:BB:CC:00:00:02", "input-gaming", "/org/bluez/hci1", false, false, true, false, false);
    FkAdd("PairedAway", "AA:BB:CC:00:00:03", "input-gaming", "/org/bluez/hci0", true, true, true, false, false);
    FkAdd("Here", "AA:BB:CC:00:00:04", "input-gaming", "/org/bluez/hci0", true, true, true, true, false);
    FkAdd("BondedOnly", "AA:BB:CC:00:00:05", "input-gaming", "/org/bluez/hci0", false, true, true, false, true);
    FkAdd("Headset", "AA:BB:CC:00:00:06", "audio-headset", "/org/bluez/hci0", true, true, true, false, true);
    FkAdd("BadPair", "AA:BB:CC:00:00:07", "input-gaming", "/org/bluez/hci0", false, false, false, false, true);
    snprintf(fk.d[6].pairErr, sizeof(fk.d[6].pairErr), "org.bluez.Error.AuthenticationFailed");
    FkAdd("Stuck", "AA:BB:CC:00:00:08", "input-gaming", "/org/bluez/hci0", false, false, true, false, false);
    snprintf(fk.d[7].removeErr, sizeof(fk.d[7].removeErr), "org.bluez.Error.Failed");
    CHECK(FkStart(sock));

    Bz_Start();
    wantN = 7;   /* every pad (not the headset) */
    CHECK(Wait(Listed, 5.0));

    {   /* in range first (Near, Here, BondedOnly, BadPair), then the saved ones (Saved, PairedAway, Stuck) */
        static const char *const order[] = { "Near", "Here", "BondedOnly", "BadPair", "Saved", "PairedAway", "Stuck" };
        int n = listN(l, 16);
        CHECK(n == 7);
        for (int i = 0; i < n && i < 7; i++) CHECK(!strcmp(l[i].name, order[i]));
        for (int i = 0; i < n; i++) {
            bool near = !strcmp(l[i].name, "Near") || !strcmp(l[i].name, "BondedOnly") || !strcmp(l[i].name, "BadPair");
            if (near) CHECK(l[i].seen);
            if (!strcmp(l[i].name, "Saved") || !strcmp(l[i].name, "PairedAway") || !strcmp(l[i].name, "Stuck")) CHECK(!l[i].seen && !l[i].connected);
            if (!strcmp(l[i].name, "BondedOnly")) CHECK(l[i].bonded && !l[i].paired);
        }
        CHECK(!Has("Headset"));
    }

    /* Remove on an unpaired saved device: RemoveDevice on the adapter the device says, its own path, no Pair */
    CHECK(RunOp(BZ_OP_REMOVE, "Saved", err, sizeof(err)) == 1);
    CHECK(LogFind("RemoveDevice /org/bluez/hci1 /org/bluez/hci0/dev_AA_BB_CC_00_00_02") >= 0);
    CHECK(LogFind("Pair") < 0 && LogFind("Disconnect") < 0);
    CHECK(!Has("Saved"));

    /* Connect on a paired device, and on a bonded-only one: Connect, no Pair, no Trusted write */
    CHECK(RunOp(BZ_OP_PAIR, "PairedAway", err, sizeof(err)) == 1);
    CHECK(LogFind("Connect /org/bluez/hci0/dev_AA_BB_CC_00_00_03") >= 0);
    CHECK(RunOp(BZ_OP_PAIR, "BondedOnly", err, sizeof(err)) == 1);
    CHECK(LogFind("Connect /org/bluez/hci0/dev_AA_BB_CC_00_00_05") >= 0);
    CHECK(LogFind("Pair") < 0 && LogFind("Set") < 0);

    /* an unpaired, untrusted device: Pair, then Trusted, then Connect */
    CHECK(RunOp(BZ_OP_PAIR, "Near", err, sizeof(err)) == 1);
    {
        int p = LogFind("Pair /org/bluez/hci0/dev_AA_BB_CC_00_00_01"), s = LogFind("Set /org/bluez/hci0/dev_AA_BB_CC_00_00_01 Trusted");
        int k = LogFind("Connect /org/bluez/hci0/dev_AA_BB_CC_00_00_01");
        CHECK(p >= 0 && s > p && k > s);
    }

    /* a connected device: Disconnect first, then RemoveDevice */
    CHECK(RunOp(BZ_OP_REMOVE, "Here", err, sizeof(err)) == 1);
    {
        int d = LogFind("Disconnect /org/bluez/hci0/dev_AA_BB_CC_00_00_04"), r = LogFind("RemoveDevice /org/bluez/hci0 /org/bluez/hci0/dev_AA_BB_CC_00_00_04");
        CHECK(d >= 0 && r > d);
    }

    /* BlueZ's errors come back as the result, with its text */
    CHECK(RunOp(BZ_OP_PAIR, "BadPair", err, sizeof(err)) == -1);
    CHECK(strstr(err, "fake Pair refused") != NULL);
    CHECK(LogFind("Connect /org/bluez/hci0/dev_AA_BB_CC_00_00_07") < 0);   /* it stopped at Pair */
    CHECK(RunOp(BZ_OP_REMOVE, "Stuck", err, sizeof(err)) == -1);
    CHECK(strstr(err, "fake RemoveDevice refused") != NULL);
    CHECK(Has("Stuck"));

    Bz_Stop();
    FkStop();
    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    puts("bluez_test: ok");
    return 0;
}
