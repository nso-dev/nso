#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
/* dbus_test.c - dbus.h's wire format (messages out and back, both endians, signatures, variants,
 * arrays skipped by signature, partial reads, a call with other traffic before its reply) and
 * bluez.h's GetManagedObjects parsing (game pads only, battery, adapter) and pairing agent. */
#define LANG_IMPLEMENTATION
#include "bluez.h"

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* {sv} entries */
static void PropStr(DbusW *w, const char *k, const char *t, const char *v)
{
    Dbus_WPad(w, 8); Dbus_WStr(w, k); Dbus_WSig(w, t); Dbus_WStr(w, v);
}
static void PropU32(DbusW *w, const char *k, const char *t, uint32_t v)
{
    Dbus_WPad(w, 8); Dbus_WStr(w, k); Dbus_WSig(w, t); Dbus_WU32(w, v);
}
static void PropU16(DbusW *w, const char *k, uint16_t v)
{
    unsigned char b[2] = { (unsigned char)v, (unsigned char)(v >> 8) };
    Dbus_WPad(w, 8); Dbus_WStr(w, k); Dbus_WSig(w, "q"); Dbus_WPad(w, 2); Dbus_WRaw(w, b, 2);
}
static void PropByte(DbusW *w, const char *k, uint8_t v)
{
    Dbus_WPad(w, 8); Dbus_WStr(w, k); Dbus_WSig(w, "y"); Dbus_WByte(w, v);
}

typedef struct { const char *path, *mac, *name, *icon; uint32_t cls; uint16_t app; bool paired, connected; int battery; } FakeDev;

static void Objects(DbusW *w, const FakeDev *d, int n, bool adapter)
{
    DbusArr top = Dbus_WArrayBegin(w, 8);
    if (adapter) {
        Dbus_WPad(w, 8); Dbus_WStr(w, "/org/bluez/hci0");
        DbusArr ifs = Dbus_WArrayBegin(w, 8);
        Dbus_WPad(w, 8); Dbus_WStr(w, "org.freedesktop.DBus.Introspectable");
        DbusArr none = Dbus_WArrayBegin(w, 8); Dbus_WArrayEnd(w, none);
        Dbus_WPad(w, 8); Dbus_WStr(w, "org.bluez.Adapter1");
        DbusArr p = Dbus_WArrayBegin(w, 8);
        PropStr(w, "Address", "s", "C0:3C:59:30:F4:FC");
        PropU32(w, "Powered", "b", 1);
        {   /* UUIDs: an array inside a variant, skipped */
            Dbus_WPad(w, 8); Dbus_WStr(w, "UUIDs"); Dbus_WSig(w, "as");
            DbusArr a = Dbus_WArrayBegin(w, 4); Dbus_WStr(w, "0000110e-0000"); Dbus_WStr(w, "00001200-0000"); Dbus_WArrayEnd(w, a);
        }
        Dbus_WArrayEnd(w, p);
        Dbus_WArrayEnd(w, ifs);
    }
    for (int i = 0; i < n; i++) {
        Dbus_WPad(w, 8); Dbus_WStr(w, d[i].path);
        DbusArr ifs = Dbus_WArrayBegin(w, 8);
        if (d[i].battery >= 0) {   /* before Device1: the order does not matter */
            Dbus_WPad(w, 8); Dbus_WStr(w, "org.bluez.Battery1");
            DbusArr p = Dbus_WArrayBegin(w, 8); PropByte(w, "Percentage", (uint8_t)d[i].battery); Dbus_WArrayEnd(w, p);
        }
        Dbus_WPad(w, 8); Dbus_WStr(w, "org.bluez.Device1");
        DbusArr p = Dbus_WArrayBegin(w, 8);
        PropStr(w, "Address", "s", d[i].mac);
        if (d[i].name) PropStr(w, "Name", "s", d[i].name);
        PropStr(w, "Alias", "s", d[i].name ? d[i].name : "alias");
        if (d[i].icon) PropStr(w, "Icon", "s", d[i].icon);
        if (d[i].cls) PropU32(w, "Class", "u", d[i].cls);
        if (d[i].app) PropU16(w, "Appearance", d[i].app);
        PropU32(w, "Paired", "b", d[i].paired);
        PropU32(w, "Trusted", "b", d[i].paired);
        PropU32(w, "Connected", "b", d[i].connected);
        PropStr(w, "Adapter", "o", "/org/bluez/hci0");
        {
            Dbus_WPad(w, 8); Dbus_WStr(w, "ServiceData"); Dbus_WSig(w, "a{sv}");
            DbusArr a = Dbus_WArrayBegin(w, 8); PropU32(w, "x", "u", 7); Dbus_WArrayEnd(w, a);
        }
        Dbus_WArrayEnd(w, p);
        Dbus_WArrayEnd(w, ifs);
    }
    Dbus_WArrayEnd(w, top);
}

static void ReplyOf(DbusW *m, const DbusW *body, const char *sig, uint32_t serial, uint32_t replyTo)
{
    CHECK(Dbus_Build(m, DBUS_RETURN, 0, serial, NULL, NULL, NULL, NULL, replyTo, ":1.5", sig, body));
}

static int signals;
static void OnMsg(DbusConn *c, const DbusMsg *m, void *ctx)
{
    (void)c; (void)ctx;
    if (m->type == DBUS_SIGNAL && Dbus_Is(m->member, "PropertiesChanged")) signals++;
}

int main(void)
{
    /* signatures */
    {
        const char *s = "a{oa{sa{sv}}}u";
        CHECK(Dbus_SigNext(s) == s + 13 && Dbus_SigNext("u") && *Dbus_SigNext("u") == 0);
        CHECK(Dbus_SigNext("(sa(ii))x") && !strcmp(Dbus_SigNext("(sa(ii))x"), "x"));
        CHECK(!Dbus_SigNext("a") && !Dbus_SigNext("(s") && !Dbus_SigNext(")") && !Dbus_SigNext(""));
        CHECK(Dbus_Align('t') == 8 && Dbus_Align('{') == 8 && Dbus_Align('s') == 4 && Dbus_Align('g') == 1);
    }

    /* a call out and parsed back */
    {
        DbusW body = { 0 }, m = { 0 };
        DbusMsg p;
        Dbus_WStr(&body, "/nso/agent");
        Dbus_WStr(&body, "NoInputNoOutput");
        Dbus_WSig(&body, "b");
        Dbus_WBool(&body, true);
        CHECK(Dbus_Build(&m, DBUS_CALL, 0, 7, "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent", NULL, 0,
                         "org.bluez", "osv", &body));
        CHECK(m.n % 8 == (body.n % 8) && Dbus_MsgLen(m.b, m.n) == m.n);
        CHECK(Dbus_MsgLen(m.b, 15) == 0);
        CHECK(Dbus_Parse(m.b, m.n, &p));
        CHECK(p.type == DBUS_CALL && p.serial == 7 && p.reply == 0);
        CHECK(Dbus_Is(p.path, "/org/bluez") && Dbus_Is(p.iface, "org.bluez.AgentManager1"));
        CHECK(Dbus_Is(p.member, "RegisterAgent") && Dbus_Is(p.dest, "org.bluez") && Dbus_Is(p.sig, "osv"));
        {
            const char *s = p.sig;
            DbusVal a, b, c;
            Dbus_RValue(&p.body, &s, &a, 0);
            Dbus_RValue(&p.body, &s, &b, 0);
            Dbus_RValue(&p.body, &s, &c, 0);
            CHECK(!p.body.err && *s == 0 && p.body.pos == p.body.n);
            CHECK(a.t == 'o' && !strcmp(a.s, "/nso/agent") && b.t == 's' && !strcmp(b.s, "NoInputNoOutput"));
            CHECK(c.t == 'b' && c.u == 1);
        }
        CHECK(!Dbus_Parse(m.b, m.n - 1, &p));   /* cut short */
        m.b[3] = 2;
        CHECK(!Dbus_Parse(m.b, m.n, &p));       /* not protocol version 1 */
        m.b[0] = 'x';
        CHECK(Dbus_MsgLen(m.b, m.n) == SIZE_MAX);
        Dbus_WFree(&body);
        Dbus_WFree(&m);
    }

    /* big endian in: an error reply, written by hand */
    {
        static const unsigned char msg[] = {
            'B', 3, 1, 1, 0, 0, 0, 8, 0, 0, 0, 9, 0, 0, 0, 0x28,
            4, 1, 's', 0, 0, 0, 0, 0x11, 'o','r','g','.','b','l','u','e','z','.','E','r','r','o','r','.','X', 0,
            0, 0, 0, 0, 0, 0,
            5, 1, 'u', 0, 0, 0, 0, 3,
            0, 0, 0, 3, 'b','a','d', 0,
        };
        DbusMsg p;
        CHECK(Dbus_MsgLen(msg, sizeof(msg)) == sizeof(msg));
        CHECK(Dbus_Parse(msg, sizeof(msg), &p));
        CHECK(p.type == DBUS_ERROR && p.serial == 9 && p.reply == 3 && Dbus_Is(p.error, "org.bluez.Error.X"));
        CHECK(p.flags == DBUS_NO_REPLY && !strcmp(p.sig, ""));
    }

    /* reader bounds */
    {
        static const unsigned char b[] = { 5, 0, 0, 0, 'a', 'b' };
        DbusR r = { b, sizeof(b), 0, false, false };
        CHECK(!strcmp(Dbus_RStr(&r), "") && r.err);   /* length past the end */
        DbusR v = { (const unsigned char *)"\x01" "z\0", 3, 0, false, false };
        DbusVal x;
        Dbus_RVariant(&v, &x);
        CHECK(v.err && x.t == 0);                      /* unknown type */
    }

    /* BlueZ objects: game pads only, battery, adapter */
    {
        static const FakeDev devs[] = {
            { "/org/bluez/hci0/dev_C8_91_43_5E_CC_EB", "C8:91:43:5E:CC:EB", "SNES Controller", "input-gaming", 0x508, 0, true, true, 70 },
            { "/org/bluez/hci0/dev_E4_17_D8_9D_E2_06", "E4:17:D8:9D:E2:06", "N64 Controller", NULL, 0x2508, 0, true, false, -1 },
            { "/org/bluez/hci0/dev_C0_B2_2F_82_DF_DA", "C0:B2:2F:82:DF:DA", "AirPods", "audio-headphones", 0x240418, 0, true, false, 90 },
            { "/org/bluez/hci0/dev_AA_00_00_00_00_02", "AA:00:00:00:00:02", "LE Pad", NULL, 0, 0x03c4, false, false, -1 },
            { "/org/bluez/hci0/dev_AA_00_00_00_00_03", "AA:00:00:00:00:03", "Keyboard", "input-keyboard", 0x540, 0, false, false, -1 },
            { "/org/bluez/hci0/dev_AA_00_00_00_00_04", "AA:00:00:00:00:04", NULL, "input-gaming", 0, 0, false, false, -1 },
        };
        DbusW body = { 0 }, m = { 0 };
        DbusMsg p;
        BtDev out[8];
        char adapter[64];
        bool powered;
        Objects(&body, devs, 6, true);
        ReplyOf(&m, &body, "a{oa{sa{sv}}}", 2, 1);
        CHECK(Dbus_Parse(m.b, m.n, &p));
        int n = Bz_ParseObjects(&p.body, p.sig, out, 8, adapter, sizeof(adapter), &powered);
        CHECK(n == 6 && !strcmp(adapter, "/org/bluez/hci0") && powered);
        CHECK(!strcmp(out[0].name, "SNES Controller") && out[0].pad && out[0].gaming && out[0].paired && out[0].connected);
        CHECK(out[0].battery == 70 && !strcmp(out[0].adapter, "/org/bluez/hci0") && !strcmp(out[0].path, devs[0].path));
        CHECK(out[1].pad && !out[1].gaming && out[1].paired && !out[1].connected && out[1].battery == -1);   /* by Class */
        CHECK(!out[2].pad && out[2].battery == 90);   /* headphones */
        CHECK(out[3].pad && !strcmp(out[3].mac, "AA:00:00:00:00:02"));   /* by Appearance */
        CHECK(!out[4].pad);
        CHECK(out[5].pad && !strcmp(out[5].name, "alias"));   /* no Name: the Alias */
        CHECK(Bz_ParseObjects(&p.body, "a{sv}", out, 8, adapter, sizeof(adapter), &powered) == -1);

        /* only two kept; the list in the worker; pads only out */
        CHECK(Dbus_Parse(m.b, m.n, &p));
        CHECK(Bz_ParseObjects(&p.body, p.sig, out, 2, adapter, sizeof(adapter), &powered) == 2);
        CHECK(Dbus_Parse(m.b, m.n, &p));
        n = Bz_ParseObjects(&p.body, p.sig, bz.dev, BZ_MAX, adapter, sizeof(adapter), &powered);
        bz.n = n;
        {
            BtDev pads[8];
            bool missing = true;
            CHECK(Bz_Devices(pads, 8, &missing) == 4 && !missing);
            CHECK(!strcmp(pads[0].name, "SNES Controller") && !strcmp(pads[1].name, "N64 Controller"));
            CHECK(Bz_Battery("c8:91:43:5e:cc:eb") == 70 && Bz_Battery("e4:17:d8:9d:e2:06") == -1 && Bz_Battery("") == -1);
        }
        bz.n = 0;

        /* truncated: malformed, nothing used */
        CHECK(Dbus_Parse(m.b, m.n, &p));
        p.body.n -= 9;
        CHECK(Bz_ParseObjects(&p.body, p.sig, out, 8, adapter, sizeof(adapter), &powered) == -1);

        /* no adapter */
        Dbus_WFree(&body);
        Objects(&body, devs, 1, false);
        ReplyOf(&m, &body, "a{oa{sa{sv}}}", 3, 1);
        CHECK(Dbus_Parse(m.b, m.n, &p));
        CHECK(Bz_ParseObjects(&p.body, p.sig, out, 8, adapter, sizeof(adapter), &powered) == 1 && adapter[0] == 0 && !powered);
        Dbus_WFree(&body);
        Dbus_WFree(&m);
    }

    /* a connection: partial reads, a call answered after a signal, the agent's replies */
    {
        int sv[2];
        DbusConn c = { .fd = -1 };
        CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
        c.fd = sv[0];
        DbusW m = { 0 }, body = { 0 };
        size_t len;
        unsigned char *b;

        CHECK(Dbus_Build(&m, DBUS_SIGNAL, 0, 40, "/org/bluez/hci0", "org.freedesktop.DBus.Properties", "PropertiesChanged",
                         NULL, 0, NULL, NULL, NULL));
        CHECK(write(sv[1], m.b, 10) == 10);
        b = Dbus_Recv(&c, 20, &len);
        CHECK(!b && len == 0);   /* not whole yet */
        CHECK(write(sv[1], m.b + 10, m.n - 10) == (ssize_t)(m.n - 10));
        b = Dbus_Recv(&c, 200, &len);
        CHECK(b && len == m.n);
        free(b);

        /* Dbus_Call: serial 1 goes out; a signal, then its reply come back */
        CHECK(write(sv[1], m.b, m.n) == (ssize_t)m.n);
        Dbus_WStr(&body, "ok");
        ReplyOf(&m, &body, "s", 41, 1);
        CHECK(write(sv[1], m.b, m.n) == (ssize_t)m.n);
        {
            DbusMsg r;
            signals = 0;
            b = Dbus_Call(&c, "org.bluez", "/org/bluez/hci0", "org.bluez.Adapter1", "StartDiscovery", NULL, NULL, 1000,
                          NULL, OnMsg, NULL, &r);
            CHECK(b && r.type == DBUS_RETURN && r.reply == 1 && signals == 1);
            free(b);
        }
        {   /* what we sent: the call */
            unsigned char in[512];
            DbusMsg q;
            ssize_t k = read(sv[1], in, sizeof(in));
            CHECK(k > 0 && Dbus_Parse(in, (size_t)k, &q) && q.type == DBUS_CALL && q.serial == 1);
            CHECK(Dbus_Is(q.member, "StartDiscovery") && Dbus_Is(q.dest, "org.bluez"));
        }

        /* the agent: a confirmation accepted, a PIN answered 0000, someone else's method unknown */
        {
            static const char *const members[3] = { "RequestConfirmation", "RequestPinCode", "Introspect" };
            for (int i = 0; i < 3; i++) {
                DbusMsg call, q;
                unsigned char in[512];
                const char *path = i < 2 ? BZ_AGENT : "/";
                const char *iface = i < 2 ? "org.bluez.Agent1" : "org.freedesktop.DBus.Introspectable";
                CHECK(Dbus_Build(&m, DBUS_CALL, 0, 50 + (uint32_t)i, path, iface, members[i], NULL, 0, NULL, NULL, NULL));
                CHECK(Dbus_Parse(m.b, m.n, &call));
                call.sender = ":1.2";
                Bz_OnMsg(&c, &call, NULL);
                ssize_t k = read(sv[1], in, sizeof(in));
                CHECK(k > 0 && Dbus_Parse(in, (size_t)k, &q) && q.reply == 50 + (uint32_t)i && Dbus_Is(q.dest, ":1.2"));
                if (i == 0) CHECK(q.type == DBUS_RETURN);
                if (i == 1) CHECK(q.type == DBUS_RETURN && q.sig && !strcmp(q.sig, "s") && !strcmp(Dbus_RStr(&q.body), "0000"));
                if (i == 2) CHECK(q.type == DBUS_ERROR && Dbus_Is(q.error, "org.freedesktop.DBus.Error.UnknownMethod"));
            }
        }

        /* a closed peer: the connection fails, no wait */
        close(sv[1]);
        b = Dbus_Recv(&c, 1000, &len);
        CHECK(!b && len == SIZE_MAX);
        Dbus_Close(&c);
        Dbus_WFree(&m);
        Dbus_WFree(&body);
    }

    {   /* no bus there */
        DbusConn c;
        CHECK(!Dbus_Open(&c, "/nonexistent/nso-bus-socket") && c.fd == -1);
    }

    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    puts("dbus_test: ok");
    return 0;
}
