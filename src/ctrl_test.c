#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
/* ctrl_test.c - Controllers screen data: ids, Mednafen duplicates, sysfs scan and battery, pad
 * matching, player order, ctrl.* config, mappings from capabilities, bluetoothctl output. Fake sysfs trees under mkdtemp. */
#define LANG_IMPLEMENTATION
#include "ctrl.h"
#include "padmap.h"
#include <sys/stat.h>
#include <unistd.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void Put(const char *root, const char *rel, const char *text)
{
    char path[1024], dir[1024];
    snprintf(path, sizeof(path), "%s/%s", root, rel);
    for (char *s = strchr(path + strlen(root) + 1, '/'); s; s = strchr(s + 1, '/')) {
        memcpy(dir, path, (size_t)(s - path));
        dir[s - path] = '\0';
        mkdir(dir, 0700);
    }
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) { fputs(text, f); fclose(f); }
}

static void RmTree(const char *path)
{
    DIR *d = opendir(path);
    struct dirent *e;
    if (!d) { remove(path); return; }
    while ((e = readdir(d)) != NULL) {
        char sub[1024];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name);
        RmTree(sub);
    }
    closedir(d);
    rmdir(path);
}

typedef struct { const CtrlCaps *caps; const char *taught; } RawCtx;

static bool RawOf(void *ctx, const char *sdl, bool onlyTaught, int *kind, int *idx)
{
    const RawCtx *c = ctx;
    CtrlRaw r = Ctrl_RawOfSdl(c->caps, c->taught, sdl, onlyTaught);
    *kind = r.kind;
    *idx = r.idx;
    return r.kind != 0;
}

int main(void)
{
    char mac[13], uid[96];

    /* ids */
    CHECK(Ctrl_MacHex("AA:BB:CC:00:11:22", mac) && !strcmp(mac, "aabbcc001122"));
    CHECK(!Ctrl_MacHex("", mac) && !Ctrl_MacHex("00:00:00:00:00:00", mac) && !Ctrl_MacHex("usb-1", mac));
    CHECK(!Ctrl_MacHex(NULL, mac) && !Ctrl_MacHex("AA:BB:CC:00:11:22:07", mac));
    Ctrl_Uid("aa:bb:cc:00:11:22", "", "00051234abcd00010004000d00000000", uid, sizeof(uid));
    CHECK(!strcmp(uid, "aabbcc001122"));
    Ctrl_Uid("", "usb-0000:05:00.3-2/input0", "00035678ef0101140008000b00000000", uid, sizeof(uid));
    CHECK(!strcmp(uid, "usb-0000-05-00-3-2-input0-5678ef01"));
    Ctrl_Uid("", "", "00035678ef0101140008000b00000000", uid, sizeof(uid));
    CHECK(!strcmp(uid, "id-00035678ef0101140008000b"));
    CHECK(Ctrl_IdField("00051234abcd00010004000d00000000", 1) == 0x1234 && Ctrl_IdField("short", 1) == 0);

    /* Mednafen numbers equal ids in order: +1, +2 in the low 64 bits */
    {
        char ids[3][40] = { "00051234abcd00010004000d00000000", "00051234abcd00010004000d00000000",
                            "00051234abcd00010004000d00000000" };
        Ctrl_MednafenDupes(ids, 3);
        CHECK(!strcmp(ids[0], "00051234abcd00010004000d00000000"));
        CHECK(!strcmp(ids[1], "00051234abcd00010004000d00000001"));
        CHECK(!strcmp(ids[2], "00051234abcd00010004000d00000002"));
    }

    /* capacity text */
    CHECK(Ctrl_ParseCapacity("87\n") == 87 && Ctrl_ParseCapacity("0") == 0 && Ctrl_ParseCapacity("100") == 100);
    CHECK(Ctrl_ParseCapacity("") == -1 && Ctrl_ParseCapacity("101") == -1 && Ctrl_ParseCapacity("-3") == -1);
    CHECK(Ctrl_ParseCapacity("Full") == -1 && Ctrl_ParseCapacity(NULL) == -1 && Ctrl_ParseCapacity("5x") == -1);

    /* sysfs: two equal Bluetooth pads (one with a battery under its HID device, one named by MAC in
     * class/power_supply) and a USB pad without a battery */
    {
        char root[] = "/tmp/nso-ctrl-test-XXXXXX";
        CHECK(mkdtemp(root) != NULL);
        Put(root, "class/input/js0/device/name", "Pad One\n");
        Put(root, "class/input/js0/device/uniq", "aa:bb:cc:00:11:22\n");
        Put(root, "class/input/js0/device/phys", "aa:bb:cc:99:99:99\n");
        Put(root, "class/input/js0/device/device/power_supply/pad_battery_0/capacity", "75\n");
        Put(root, "class/input/js0/device/id/bustype", "0005\n");
        Put(root, "class/input/js0/device/id/vendor", "1234\n");
        Put(root, "class/input/js0/device/id/product", "abcd\n");
        Put(root, "class/input/js0/device/id/version", "0001\n");
        Put(root, "class/input/js0/device/capabilities/key", "fdb000000000000 0 0 0 0\n");
        Put(root, "class/input/js0/device/capabilities/abs", "30000\n");
        Put(root, "class/input/js1/device/name", "Pad One\n");
        Put(root, "class/input/js1/device/uniq", "aa:bb:cc:00:33:44\n");
        Put(root, "class/power_supply/BAT0/capacity", "50\n");
        Put(root, "class/power_supply/hid-aa:bb:cc:00:33:44-battery/capacity", "30\n");
        Put(root, "class/input/js3/device/name", "Pad Two\n");
        Put(root, "class/input/js3/device/uniq", "\n");
        Put(root, "class/input/js3/device/phys", "usb-0000:05:00.3-2/input0\n");
        Put(root, "class/power_supply/ps-controller-battery-aa:bb:cc:dd:ee:ff/capacity", "90\n");
        int js[3] = { 0, 1, 3 };
        char ids[3][40] = { "00051234abcd00010004000d00000000", "00051234abcd00010004000d00000000",
                            "00035678ef0101140008000b00000000" };
        CtrlDev devs[CTRL_MAX];
        int n = Ctrl_Scan(root, js, ids, 3, devs);
        CHECK(n == 3);
        CHECK(!strcmp(devs[0].name, "Pad One") && !strcmp(devs[0].uid, "aabbcc001122") && devs[0].battery == 75);
        CHECK(!strcmp(devs[1].uid, "aabbcc003344") && devs[1].battery == 30);
        CHECK(!strcmp(devs[1].joyId, "00051234abcd00010004000d00000001"));   /* Mednafen's second one */
        CHECK(!strcmp(devs[0].joyId, "00051234abcd00010004000d00000000"));
        CHECK(devs[2].js == 3 && devs[2].battery == -1 && !strcmp(devs[2].uid, "usb-0000-05-00-3-2-input0-5678ef01"));
        CHECK(devs[0].bus == 5 && devs[0].vendor == 0x1234 && devs[0].product == 0xabcd && devs[0].version == 1);
        CHECK(Ctrl_HasKey(&devs[0].caps, CTRL_BTN_SOUTH) && !Ctrl_HasKey(&devs[0].caps, 0x132) && Ctrl_HasAbs(&devs[0].caps, CTRL_ABS_HAT0Y));
        CHECK(!Ctrl_HasAbs(&devs[1].caps, CTRL_ABS_X) && devs[1].vendor == 0);
        CHECK(Ctrl_BatteryRead(root, 9, "") == -1);
        CHECK(Ctrl_BatteryRead(root, 9, "aa:bb:cc:dd:ee:ff") == 90);

        /* raylib pads -> devices: a unique name; two equal names in js order (a guess) unless a press told */
        {
            const char *names[4] = { "Pad One", "Pad Two", "Pad One", NULL };
            int noLearn[4] = { -1, -1, -1, -1 }, padDev[4];
            bool guessed;
            Ctrl_MatchPads(devs, n, names, 4, noLearn, padDev, &guessed);
            CHECK(padDev[0] == 0 && padDev[1] == 2 && padDev[2] == 1 && padDev[3] == -1 && guessed);
            int learned[4] = { 1, -1, -1, -1 };   /* pad 0 was seen pressed with js1 */
            Ctrl_MatchPads(devs, n, names, 4, learned, padDev, &guessed);
            CHECK(padDev[0] == 1 && padDev[2] == 0 && padDev[1] == 2);
            const char *one[2] = { "Pad Two", "Unknown" };
            Ctrl_MatchPads(devs, n, one, 2, NULL, padDev, &guessed);
            CHECK(padDev[0] == 2 && padDev[1] == -1 && !guessed);
            CHECK(Ctrl_NameMatch("Some Vendor Long Game Pad Name X (long name)", "Some Vendor Long Game Pad Name X"));
            CHECK(!Ctrl_NameMatch("Pad One 2", "Pad One") && !Ctrl_NameMatch("x", ""));
        }
        RmTree(root);
    }

    /* mappings from capabilities: a pad with the Linux gamepad codes (face buttons, shoulders,
     * triggers, select, start; a hat) */
    {
        CtrlDev d;
        char line[1200], body[1024];
        CtrlRaw nav[CTRL_NAV_COUNT];
        memset(&d, 0, sizeof(d));
        d.bus = 5; d.vendor = 0x1234; d.product = 0xabcd; d.version = 0x8001;
        Ctrl_CapsParse("fdb000000000000 0 0 0 0\n", d.caps.key, 12);
        Ctrl_CapsParse("30000", &d.caps.abs, 1);
        CHECK(Ctrl_JsButtonCode(&d.caps, 0) == CTRL_BTN_SOUTH && Ctrl_JsButtonCode(&d.caps, 2) == CTRL_BTN_NORTH);
        CHECK(Ctrl_JsButtonCode(&d.caps, 10) == -1 && Ctrl_JsButtonOf(&d.caps, CTRL_BTN_START) == 9);
        CHECK(Ctrl_JsAxisCode(&d.caps, 1) == CTRL_ABS_HAT0Y && Ctrl_HatIndex(&d.caps, CTRL_ABS_HAT0Y) == 0);
        Ctrl_GlfwMapping(&d, "", line, sizeof(line));
        CHECK(!strcmp(line, "0500000034120000cdab000001800000,NSO,a:b0,b:b1,x:b3,y:b2,leftshoulder:b4,rightshoulder:b5,"
                            "lefttrigger:b6,righttrigger:b7,back:b8,start:b9,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,"
                            "platform:Linux,"));
        Ctrl_RawNav(&d.caps, "", nav);
        CHECK(nav[CTRL_NAV_UP].kind == 2 && nav[CTRL_NAV_UP].idx == 1 && nav[CTRL_NAV_RIGHT].kind == 3 && nav[CTRL_NAV_RIGHT].idx == 0);
        CHECK(nav[CTRL_NAV_OK].kind == 1 && nav[CTRL_NAV_OK].idx == 1 && nav[CTRL_NAV_BACK].idx == 0 && nav[CTRL_NAV_START].idx == 9);
        /* taught: A / B swapped, Up on the hat; star is not a mapping slot */
        Ctrl_Body(&d.caps, "b:b0,a:b1,dpup:-a1,star:b5", false, body, sizeof(body));
        {
            char v[16];
            CHECK(Ctrl_MapGet(body, "a", v, sizeof(v)) && !strcmp(v, "b1") && Ctrl_MapGet(body, "b", v, sizeof(v)) && !strcmp(v, "b0"));
            CHECK(Ctrl_MapGet(body, "dpup", v, sizeof(v)) && !strcmp(v, "h0.1") && !strstr(body, "star:"));
        }
        Ctrl_RawNav(&d.caps, "b:b0,a:b1", nav);
        CHECK(nav[CTRL_NAV_OK].idx == 0 && nav[CTRL_NAV_BACK].idx == 1);
        CHECK(Ctrl_RawParse("+a3").kind == 3 && Ctrl_RawParse("+a3").idx == 3 && Ctrl_RawParse("b12").idx == 12);
        CHECK(Ctrl_RawParse("x").kind == 0 && Ctrl_RawParse("").kind == 0 && Ctrl_RawParse(NULL).kind == 0);
    }
    /* one mapping for every system: the menus' A / B and every system's A / B are the same js buttons, taught or
     * default, so no page of NSO reads the pad differently (a system's map once made the menus read A and B
     * swapped on another pad) */
    {
        CtrlCaps c;
        CtrlRaw nav[CTRL_NAV_COUNT];
        static const struct { const PadSys *sys; } systems[] = { { &PADSYS_NES }, { &PADSYS_SNES }, { &PADSYS_N64 }, { &PADSYS_GC } };
        static const char *const taught[] = { "", "b:b0,a:b1,dpup:-a1,y:b2,x:b3,leftstick:b6,rightstick:b7" };
        memset(&c, 0, sizeof(c));
        Ctrl_CapsParse("fdb000000000000 0 0 0 0\n", c.key, 12);
        Ctrl_CapsParse("30000", &c.abs, 1);
        for (int t = 0; t < 2; t++) {
            RawCtx ctx = { &c, taught[t] };
            Ctrl_RawNav(&c, taught[t], nav);
            CHECK(nav[CTRL_NAV_OK].idx == (t ? 0 : 1) && nav[CTRL_NAV_BACK].idx == (t ? 1 : 0));
            for (size_t i = 0; i < sizeof(systems) / sizeof(systems[0]); i++) {
                const PadSys *sys = systems[i].sys;
                PadSysMap m;
                PadMap_Defaults(sys, &m);
                PadMap_DeriveJs(sys, &m, RawOf, &ctx);
                CHECK(m.b[sys->btnA].jsKind == 1 && m.b[sys->btnA].jsIdx == nav[CTRL_NAV_OK].idx);
                CHECK(m.b[sys->btnB].jsKind == 1 && m.b[sys->btnB].jsIdx == nav[CTRL_NAV_BACK].idx);
                CHECK(m.b[sys->btnA].pad == GAMEPAD_BUTTON_RIGHT_FACE_RIGHT && m.b[sys->btnB].pad == GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
                CHECK(m.b[PadMap_NameIndex(sys, "start")].jsIdx == 9 && m.b[PadMap_NameIndex(sys, "up")].jsKind == 2);
                CHECK(m.b[PadMap_NameIndex(sys, "up")].key == sys->def[PadMap_NameIndex(sys, "up")].key);   /* keys stay */
            }
        }
        {   /* the N64 C buttons: only what was taught */
            RawCtx none = { &c, "" }, with = { &c, taught[1] };
            PadSysMap m;
            int ci = PadMap_NameIndex(&PADSYS_N64, "cup"), cl = PadMap_NameIndex(&PADSYS_N64, "cleft");
            PadMap_Defaults(&PADSYS_N64, &m);
            PadMap_DeriveJs(&PADSYS_N64, &m, RawOf, &none);
            CHECK(m.b[ci].jsKind == 0 && m.b[cl].jsKind == 0);
            PadMap_DeriveJs(&PADSYS_N64, &m, RawOf, &with);
            CHECK(m.b[ci].jsKind == 1 && m.b[ci].jsIdx == 2 && m.b[cl].jsKind == 1 && m.b[cl].jsIdx == 6);
            CHECK(!strcmp(PadMap_CButtonSdl("cright"), "rightstick") && !strcmp(PadMap_CButtonSdl("a"), ""));
        }
        CHECK(Ctrl_RawOfSdl(&c, "", "nothing", false).kind == 0 && Ctrl_RawOfSdl(NULL, "", "a", false).kind == 0);
    }
    /* a plain joystick (BTN_TRIGGER.., two axes): first button = A, second = B, the stick = D-pad */
    {
        CtrlCaps c;
        char body[1024];
        CtrlRaw nav[CTRL_NAV_COUNT];
        memset(&c, 0, sizeof(c));
        Ctrl_CapsParse("f00000000 0 0 0 0", c.key, 12);
        Ctrl_CapsParse("3", &c.abs, 1);
        Ctrl_DefaultBody(&c, false, body, sizeof(body));
        CHECK(!strcmp(body, "b:b0,a:b1,y:b2,x:b3,dpup:-a1,dpdown:+a1,dpleft:-a0,dpright:+a0,leftx:a0,lefty:a1"));
        Ctrl_RawNav(&c, NULL, nav);
        CHECK(nav[CTRL_NAV_OK].kind == 1 && nav[CTRL_NAV_OK].idx == 0 && nav[CTRL_NAV_BACK].idx == 1);
        CHECK(nav[CTRL_NAV_DOWN].kind == 3 && nav[CTRL_NAV_DOWN].idx == 1 && nav[CTRL_NAV_START].kind == 0);
    }
    /* js order vs GLFW / SDL order: BTN_0 (below BTN_JOYSTICK) is js button 1 but GLFW b0; hats */
    {
        CtrlCaps c;
        char e[16];
        memset(&c, 0, sizeof(c));
        c.key[4] = 1ULL << 48;   /* BTN_SOUTH */
        c.key[4] |= 1ULL;        /* BTN_0 */
        c.abs = (1ULL << CTRL_ABS_X) | (1ULL << CTRL_ABS_HAT0X) | (1ULL << CTRL_ABS_HAT0Y) | (1ULL << 0x12) | (1ULL << 0x13) | (1ULL << CTRL_ABS_RZ);
        CHECK(Ctrl_JsButtonCode(&c, 0) == CTRL_BTN_SOUTH && Ctrl_JsButtonCode(&c, 1) == 0x100);
        CHECK(Ctrl_RawElem(&c, "b0", false, e, sizeof(e)) && !strcmp(e, "b1"));
        CHECK(Ctrl_RawElem(&c, "b0", true, e, sizeof(e)) && !strcmp(e, "b0"));
        CHECK(Ctrl_RawElem(&c, "b1", true, e, sizeof(e)) && !strcmp(e, "b1"));
        CHECK(Ctrl_RawElem(&c, "+a1", false, e, sizeof(e)) && !strcmp(e, "+a1"));   /* ABS_RZ: GLFW axis 1 */
        CHECK(Ctrl_RawElem(&c, "-a4", false, e, sizeof(e)) && !strcmp(e, "h1.8"));  /* HAT1X */
        CHECK(Ctrl_RawElem(&c, "+a3", false, e, sizeof(e)) && !strcmp(e, "h0.4"));  /* HAT0Y */
        CHECK(!Ctrl_RawElem(&c, "a1", false, e, sizeof(e)) && !Ctrl_RawElem(&c, "b9", false, e, sizeof(e)));
        CHECK(!Ctrl_RawElem(&c, "-b1", false, e, sizeof(e)) && !Ctrl_RawElem(&c, "", false, e, sizeof(e)));
    }
    /* an N64 pad with C buttons on an axis pair, for an SDL port that swaps the sticks */
    {
        CtrlDev d;
        char out[3000], g[33];
        memset(&d, 0, sizeof(d));
        snprintf(d.name, sizeof(d.name), "Pad One");
        d.bus = 3; d.vendor = 0x1234; d.product = 0xabcd; d.version = 0x0111;
        Ctrl_CapsParse("3ff000000000000 0 0 0 0", d.caps.key, 12);
        d.caps.abs = (1ULL << CTRL_ABS_X) | (1ULL << CTRL_ABS_Y) | (1ULL << CTRL_ABS_Z) | (1ULL << CTRL_ABS_RZ)
                   | (1ULL << CTRL_ABS_HAT0X) | (1ULL << CTRL_ABS_HAT0Y);
        const char *taught = "y:-a3,x:+a3,leftstick:-a2,rightstick:+a2,star:b9";
        CHECK(Ctrl_HasCButtons(taught) && !Ctrl_HasCButtons("y:b1"));
        CHECK(Ctrl_SdlN64Mapping(&d, taught, out, sizeof(out)) > 0);
        Ctrl_Guid(g, 3, Ctrl_Crc16("Pad One"), 0x1234, 0xabcd, 0x0111);
        CHECK(strstr(out, "0300000034120000cdab000011010000,NSO,") == out && strstr(out, g) != NULL);
        CHECK(strstr(out, "rightx:a0,righty:a1") && !strstr(out, ",leftx:a0") && strstr(out, "-lefty:-a3,+lefty:+a3,-leftx:-a2,+leftx:+a2"));
        CHECK(Ctrl_Crc16("123456789") == 0xbb3d && Ctrl_Crc16("") == 0);
    }
    /* map text helpers, teach prompts per type */
    {
        char m[64] = "a:b1,b:b0", v[16];
        Ctrl_MapPut(m, sizeof(m), "a", "b5");
        CHECK(!strcmp(m, "b:b0,a:b5") && Ctrl_MapGet(m, "a", v, sizeof(v)) && !strcmp(v, "b5"));
        Ctrl_MapPut(m, sizeof(m), "b", "");
        CHECK(!strcmp(m, "a:b5") && !Ctrl_MapGet(m, "b", v, sizeof(v)) && !Ctrl_MapGet(NULL, "a", v, sizeof(v)));
        const CtrlStep *st;
        CHECK(Ctrl_TeachSteps(CTRL_TYPE_NES, &st) == 8 && !strcmp(st[4].key, "b") && !strcmp(st[4].label, "A"));
        CHECK(Ctrl_TeachSteps(CTRL_TYPE_N64, &st) == 16 && !strcmp(st[10].label, "C-Up") && !strcmp(st[14].key, "star"));
        CHECK(Ctrl_TeachSteps(-1, &st) == 15 && Ctrl_TeachSteps(CTRL_TYPE_SNES, &st) == 12 && Ctrl_TeachSteps(CTRL_TYPE_GC, &st) == 12);
    }

    /* players: no slot saved = raylib index + 1; slots first, then the rest in raylib order */
    {
        int none[3] = { 0, 0, 0 }, idx[3] = { 0, 1, 2 }, pl[3];
        Ctrl_AssignPlayers(none, idx, 3, pl);
        CHECK(pl[0] == 1 && pl[1] == 2 && pl[2] == 3);
        int gap[2] = { 1, 3 }, pl2[2];
        Ctrl_AssignPlayers(none, gap, 2, pl2);
        CHECK(pl2[0] == 2 && pl2[1] == 4);
        int saved[3] = { 2, 1, 0 };
        Ctrl_AssignPlayers(saved, idx, 3, pl);
        CHECK(pl[0] == 2 && pl[1] == 1 && pl[2] == 3);
        int lone[1] = { 2 }, li[1] = { 1 }, lp[1];
        Ctrl_AssignPlayers(lone, li, 1, lp);   /* the other pad is off: this one plays first */
        CHECK(lp[0] == 1);
        int five[5] = { 0, 0, 0, 0, 1 }, fi[5] = { 0, 1, 2, 3, 4 }, fp[5];
        Ctrl_AssignPlayers(five, fi, 5, fp);
        CHECK(fp[4] == 1 && fp[0] == 2 && fp[3] == 0);
    }

    /* config: ctrl.* lines in, out; other lines stay */
    {
        CtrlDb db;
        const char *text = "language=pt-BR\nctrl.aabbcc001122.player=2\nnes.map.a.key=X\n"
                           "ctrl.aabbcc001122.type=n64\nctrl.aabbcc001122.map=b:b0,a:b1,dpup:-a1\nctrl.aabbcc001122.joyid=00051234abcd00010004000d00000000\n"
                           "ctrl.usb-1-5678ef01.player=9\nctrl.bad\nctrl..player=1\n";
        Ctrl_DbLoad(&db, text);
        CHECK(db.n == 2);
        CtrlRec *r = Ctrl_DbFind(&db, "aabbcc001122", false);
        CHECK(r && r->player == 2 && !strcmp(r->map, "b:b0,a:b1,dpup:-a1") && !strcmp(r->joyId, "00051234abcd00010004000d00000000"));
        r = Ctrl_DbFind(&db, "usb-1-5678ef01", false);
        CHECK(r && r->player == 0 && !r->map[0]);
        CHECK(Ctrl_DbFind(&db, "nope", false) == NULL);
        r = Ctrl_DbFind(&db, "aabbcc003344", true);
        CHECK(r && db.n == 3);
        r->player = 1;
        char *out = Ctrl_DbApply(&db, text);
        CHECK(out != NULL);
        if (out) {
            CtrlDb back;
            CHECK(strstr(out, "language=pt-BR\n") && strstr(out, "nes.map.a.key=X\n"));
            CHECK(!strstr(out, "ctrl.bad") && !strstr(out, "usb-1-5678ef01"));
            CHECK(strstr(out, "ctrl.aabbcc003344.player=1\n") != NULL && !strstr(out, ".type="));   /* old type lines go */
            Ctrl_DbLoad(&back, out);
            CHECK(back.n == 2 && Ctrl_DbFind(&back, "aabbcc001122", false)->player == 2);
            CHECK(strstr(out, "ctrl.aabbcc001122.player=2\nctrl.aabbcc001122.map=b:b0,a:b1,dpup:-a1\n") != NULL);
            free(out);
        }
        {   /* type from the reported name: words as NSO's system list gives them (id, name, playlist name) */
            static const CtrlWord w[] = {
                { "nes", CTRL_TYPE_NES }, { "NES", CTRL_TYPE_NES }, { "Nintendo Entertainment System", CTRL_TYPE_NES },
                { "snes", CTRL_TYPE_SNES }, { "SNES", CTRL_TYPE_SNES }, { "Super Nintendo Entertainment System", CTRL_TYPE_SNES },
                { "n64", CTRL_TYPE_N64 }, { "Nintendo 64", CTRL_TYPE_N64 },
                { "gamecube", CTRL_TYPE_GC }, { "GameCube", CTRL_TYPE_GC },
            };
            const int n = (int)(sizeof(w) / sizeof(w[0]));
            CHECK(Ctrl_TypeOfName("SNES Controller", w, n) == CTRL_TYPE_SNES);
            CHECK(Ctrl_TypeOfName("NES Controller", w, n) == CTRL_TYPE_NES);
            CHECK(Ctrl_TypeOfName("N64 Controller", w, n) == CTRL_TYPE_N64);
            CHECK(Ctrl_TypeOfName("Nintendo 64", w, n) == CTRL_TYPE_N64);
            CHECK(Ctrl_TypeOfName("nintendo-64 controller", w, n) == CTRL_TYPE_N64);
            CHECK(Ctrl_TypeOfName("GameCube Controller", w, n) == CTRL_TYPE_GC);
            CHECK(Ctrl_TypeOfName("Super Nintendo Controller", w, n) == CTRL_TYPE_SNES);
            CHECK(Ctrl_TypeOfName("Super Nintendo Entertainment System pad", w, n) == CTRL_TYPE_SNES);
            CHECK(Ctrl_TypeOfName("Nintendo Entertainment System Controller", w, n) == CTRL_TYPE_NES);
            CHECK(Ctrl_TypeOfName("Pad (SNES)", w, n) == CTRL_TYPE_SNES && Ctrl_TypeOfName("usb snes-pad", w, n) == CTRL_TYPE_SNES);
            CHECK(Ctrl_TypeOfName("Xbox Wireless Controller", w, n) == CTRL_TYPE_GENERIC);
            CHECK(Ctrl_TypeOfName("8BitDo SN30 Pro", w, n) == CTRL_TYPE_GENERIC);
            CHECK(Ctrl_TypeOfName("Nintendo Co., Ltd. Pro Controller", w, n) == CTRL_TYPE_GENERIC);
            CHECK(Ctrl_TypeOfName("NES30 Pro", w, n) == CTRL_TYPE_GENERIC && Ctrl_TypeOfName("MyNES Pad", w, n) == CTRL_TYPE_GENERIC);
            CHECK(Ctrl_TypeOfName("", w, n) == CTRL_TYPE_GENERIC && Ctrl_TypeOfName(NULL, w, n) == CTRL_TYPE_GENERIC);
            CHECK(Ctrl_TypeOfName("SNES Controller", w, 0) == CTRL_TYPE_GENERIC);
        }
        {   /* long lists: the first row drawn keeps the selection in view */
            int top = 0;
            Ctrl_ListTop(&top, 0, 9, 90.0f, 100.0f, 0.0f, 99, 500.0f);   /* 5 rows of 90 + gaps fit in 500 */
            CHECK(top == 0);
            Ctrl_ListTop(&top, 4, 9, 90.0f, 100.0f, 0.0f, 99, 500.0f);
            CHECK(top == 0);
            Ctrl_ListTop(&top, 5, 9, 90.0f, 100.0f, 0.0f, 99, 500.0f);
            CHECK(top == 1);
            Ctrl_ListTop(&top, 8, 9, 90.0f, 100.0f, 0.0f, 99, 500.0f);
            CHECK(top == 4);
            Ctrl_ListTop(&top, 2, 9, 90.0f, 100.0f, 0.0f, 99, 500.0f);
            CHECK(top == 2);
            top = 7;
            Ctrl_ListTop(&top, 1, 3, 90.0f, 100.0f, 0.0f, 99, 500.0f);   /* the list shrank */
            CHECK(top == 1);
            top = 0;
            Ctrl_ListTop(&top, 5, 9, 90.0f, 100.0f, 30.0f, 3, 500.0f);   /* a bigger gap from row 3 on */
            CHECK(top == 2 && Ctrl_RowOff(5, 100.0f, 30.0f, 3) == 530.0f);
        }
        CHECK(Ctrl_TypeParse("gamecube") == CTRL_TYPE_GC && Ctrl_TypeParse("x") == -1 && Ctrl_TypeParse(NULL) == -1);

        /* on disk, past the old 4 KB limit of Cfg_SaveKey */
        char dir[] = "/tmp/nso-ctrl-cfg-XXXXXX", path[256];
        CHECK(mkdtemp(dir) != NULL);
        snprintf(path, sizeof(path), "%s/nso.cfg", dir);
        {
            FILE *f = fopen(path, "w");
            CHECK(f != NULL);
            if (f) { for (int i = 0; i < 300; i++) fprintf(f, "nes.filler.%03d=0123456789\n", i); fclose(f); }
        }
        CHECK(Ctrl_DbSave(&db, path));
        CHECK(Cfg_SaveKey(path, "language", "en"));
        {
            char *all = Cfg_ReadAll(path), v[32];
            CHECK(all && strlen(all) > 7000);
            CHECK(all && Cfg_Get(all, "nes.filler.299", v, sizeof(v)) && !strcmp(v, "0123456789"));
            CHECK(all && Cfg_Get(all, "ctrl.aabbcc003344.player", v, sizeof(v)) && !strcmp(v, "1"));
            CHECK(all && Cfg_Get(all, "language", v, sizeof(v)) && !strcmp(v, "en"));
            free(all);
        }
        remove(path);
        CHECK(rmdir(dir) == 0);
    }

    /* bluetoothctl: devices list + info blocks; game pads first */
    {
        BtDev bt[8];
        const char *text =
            "Device AA:BB:CC:77:88:99 AirPods\n"
            "Device AA:BB:CC:00:11:22 Pad One\n"
            "Device AA:BB:CC:77:88:99 (public)\n"
            "\tName: AirPods\n\tIcon: audio-headset\n\tPaired: yes\n\tConnected: no\n"
            "Device AA:BB:CC:00:11:22 (public)\n"
            "\tName: Pad One\n\tAlias: Pad One\n\tClass: 0x00000000 (0)\n\tIcon: input-gaming\n"
            "\tPaired: yes\n\tBonded: yes\n\tTrusted: yes\n\tConnected: no\n"
            "\x1b[0;94m[bluetooth]\x1b[0m# Device aa:bb:cc:dd:ee:ff\n"
            "Device 11:22:33:44:55:66 (random)\n\tIcon: input-gaming\n";
        int n = Bt_Parse(text, bt, 8);
        CHECK(n == 2);   /* the headset is not a gamepad: left out */
        CHECK(!strcmp(bt[0].mac, "AA:BB:CC:00:11:22") && bt[0].gaming && bt[0].paired && bt[0].trusted && !bt[0].connected);
        CHECK(!strcmp(bt[0].name, "Pad One"));
        CHECK(!strcmp(bt[1].mac, "11:22:33:44:55:66") && bt[1].gaming && !strcmp(bt[1].name, "11:22:33:44:55:66"));
        CHECK(Bt_Parse("", bt, 8) == 0 && Bt_Parse("Device zz\n", bt, 8) == 0);
        CHECK(Bt_Parse(text, bt, 1) == 1);

        int step, result;
        Bt_ParseProgress("STEP pair\nAttempting to pair\nPairing successful\nSTEP trust\n", &step, &result);
        CHECK(step == BT_STEP_TRUST && result == 0);
        Bt_ParseProgress("STEP pair\nSTEP trust\nSTEP connect\nConnection successful\nRESULT ok\n", &step, &result);
        CHECK(step == BT_STEP_CONNECT && result == 1);
        Bt_ParseProgress("STEP pair\nFailed to pair: org.bluez.Error.AuthenticationFailed\nRESULT fail\n", &step, &result);
        CHECK(step == BT_STEP_PAIR && result == -1);
        Bt_ParseProgress("", &step, &result);
        CHECK(step == BT_STEP_NONE && result == 0);
    }

    /* Search for Controllers: only gamepads / joysticks, from Class, Appearance or Icon */
    {
        BtDev bt[8];
        const char *text =
            "Device C8:91:43:5E:CC:EB (public)\n\tName: SNES Controller\n\tClass: 0x00000508 (1288)\n\tIcon: input-gaming\n"
            "Device E4:17:D8:9D:E2:06 (public)\n\tName: N64 Controller\n\tClass: 0x00002508 (9480)\n"
            "Device AA:00:00:00:00:01 (public)\n\tName: Joystick\n\tClass: 0x00000504 (1284)\n"
            "Device AA:00:00:00:00:02 (public)\n\tName: LE Pad\n\tAppearance: 0x03c4 (964)\n"
            "Device AA:00:00:00:00:03 (public)\n\tName: Keyboard\n\tClass: 0x00000540 (1344)\n\tIcon: input-keyboard\n"
            "Device AA:00:00:00:00:04 (public)\n\tName: Mouse\n\tClass: 0x00000580 (1408)\n\tIcon: input-mouse\n"
            "Device C0:B2:2F:82:DF:DA (public)\n\tName: AirPods\n\tClass: 0x00240418 (2360344)\n\tIcon: audio-headphones\n"
            "Device AA:00:00:00:00:05 (public)\n\tName: Phone\n\tClass: 0x005a020c (5898764)\n\tIcon: phone\n"
            "Device D7:CB:80:91:E4:77\n\tPaired: no\n"
            "Device AA:00:00:00:00:06 (public)\n\tName: HID thing\n\tUUID: Human Interface Device (00001124-0000-1000-8000-00805f9b34fb)\n";
        int n = Bt_Parse(text, bt, 8);
        CHECK(n == 4);
        CHECK(!strcmp(bt[0].name, "SNES Controller") && !strcmp(bt[1].name, "N64 Controller"));
        CHECK(!strcmp(bt[2].name, "Joystick") && !strcmp(bt[3].name, "LE Pad"));
        CHECK(Bt_ClassIsPad(0x508) && Bt_ClassIsPad(0x2508) && Bt_ClassIsPad(0x504));
        CHECK(!Bt_ClassIsPad(0x540) && !Bt_ClassIsPad(0x580) && !Bt_ClassIsPad(0x240418) && !Bt_ClassIsPad(0));
        CHECK(Bt_AppearanceIsPad(0x03c3) && Bt_AppearanceIsPad(0x03c4) && !Bt_AppearanceIsPad(0x03c1) && !Bt_AppearanceIsPad(0));
    }

    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    puts("ctrl_test: ok");
    return 0;
}
