/* lang_test.c - string table completeness + config fallback. */
#define _DEFAULT_SOURCE
#define LANG_IMPLEMENTATION
#include "lang.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int count(const char *s, const char *sub) {
    int n = 0;
    const char *p;
    for (p = strstr(s, sub); p; p = strstr(p + 1, sub)) n++;
    return n;
}

/* Fake config layout for the layout block: nes.game.* -> game file, other nes.* -> system
 * file; everything else global. */
static char llSys[256], llGame[256];
static const char *LL_Owner(const char *key, char *out, size_t n)
{
    if (strncmp(key, "nes.", 4) != 0) return NULL;
    if (strncmp(key + 4, "game.", 5) == 0) { snprintf(out, n, "%s", llGame); return out; }
    snprintf(out, n, "%s", llSys);
    return out;
}
static void LL_Files(Cfg_FileEach each, void *u) { each(llSys, u); each(llGame, u); }

int main(void)
{
    for (int l = 0; l < LANG_COUNT; l++) {
        for (int i = 0; i < S_COUNT; i++) {
            const char *s = nso_strings[l][i];
            if (!s || !s[0]) { fprintf(stderr, "lang %d id %d empty\n", l, i); fails++; continue; }
            /* Same printf arguments in every language (Msg_Format relies on it). */
            const char *en = nso_strings[LANG_EN][i];
            CHECK(count(s, "%") == count(en, "%"));
            CHECK(count(s, "%d") == count(en, "%d") && count(s, "%s") == count(en, "%s"));
        }
    }

    CHECK(Lang_Parse(NULL) == LANG_EN);
    CHECK(Lang_Parse("") == LANG_EN);
    CHECK(Lang_Parse("garbage") == LANG_EN);
    CHECK(Lang_Parse("language=fr\n") == LANG_EN);
    CHECK(Lang_Parse("language=ptx") == LANG_EN);
    CHECK(Lang_Parse("language=pt") == LANG_PT);
    CHECK(Lang_Parse("# nso\r\nlanguage=pt-BR\r\n") == LANG_PT);
    CHECK(Lang_Load("/nonexistent/nso.cfg") == LANG_EN);

    char dir[] = "/tmp/nso-lang-test-XXXXXX";
    char path[256];
    CHECK(mkdtemp(dir) != NULL);
    snprintf(path, sizeof(path), "%s/nso.cfg", dir);
    CHECK(Lang_Save(path, LANG_PT) && Lang_Load(path) == LANG_PT);
    CHECK(Lang_Save(path, LANG_EN) && Lang_Load(path) == LANG_EN);
    FILE *f = fopen(path, "w");
    if (f) { fputs("language=\n", f); fclose(f); }
    CHECK(Lang_Load(path) == LANG_EN);
    /* Other keys survive a language save and vice versa. */
    CHECK(Cfg_SaveKey(path, "n64.rumble", "0"));
    CHECK(Lang_Save(path, LANG_PT) && Lang_Load(path) == LANG_PT);
    CHECK(Cfg_SaveKey(path, "n64.versions", "na_eu"));
    {
        char buf[512], v[32];
        size_t n = 0;
        FILE *g = fopen(path, "r");
        if (g) { n = fread(buf, 1, sizeof(buf) - 1, g); fclose(g); }
        buf[n] = '\0';
        CHECK(Cfg_Get(buf, "n64.rumble", v, sizeof(v)) && strcmp(v, "0") == 0);
        CHECK(Cfg_Get(buf, "n64.versions", v, sizeof(v)) && strcmp(v, "na_eu") == 0);
        CHECK(Lang_Parse(buf) == LANG_PT);
    }
    unlink(path);
    CHECK(rmdir(dir) == 0);

    {
        char out[128], v[32];
        CHECK(!Cfg_Get(NULL, "a", v, sizeof(v)));
        CHECK(!Cfg_Get("ab=1\n", "a", v, sizeof(v)));          /* prefix is not a match */
        CHECK(Cfg_Get("x=1\r\na=hello \n", "a", v, sizeof(v)) && strcmp(v, "hello") == 0);
        CHECK(Cfg_Put("", "a", "1", out, sizeof(out)) && strcmp(out, "a=1\n") == 0);
        CHECK(Cfg_Put("# c\na=1\nb=2", "a", "9", out, sizeof(out))
              && strcmp(out, "# c\na=9\nb=2\n") == 0);
        CHECK(Cfg_Put("a=1\na=2\n", "a", "3", out, sizeof(out)) && strcmp(out, "a=3\n") == 0);
        CHECK(Cfg_Put("b=2\n", "a", "1", out, sizeof(out)) && strcmp(out, "b=2\na=1\n") == 0);
        CHECK(!Cfg_Put("b=2\n", "a", "1", out, 6));                 /* too small */
        CHECK(Cfg_Remove("a=1\nb=2\n", "a", out, sizeof(out)) && strcmp(out, "b=2\n") == 0);
        CHECK(Cfg_Remove("b=2\n", "a", out, sizeof(out)) && strcmp(out, "b=2\n") == 0);
        CHECK(Cfg_Remove("a=1\na=2\nb=3", "a", out, sizeof(out)) && strcmp(out, "b=3\n") == 0);
    }

    {
        char out[4200], v[32];
        bool pixel = false, scan = false;
        /* No marker: ignore leftover .screen and any ba98df1 toggle keys; force ON+ON. */
        CHECK(Cfg_RetroScreenLoad("nes.screen=crt\nnes.pixel=0\nnes.scanlines=0\n", "nes", &pixel, &scan));
        CHECK(pixel && scan);
        CHECK(Cfg_RetroScreenStamp("nes.screen=crt\nnes.pixel=0\nn64.screen=pixel\n", "nes", out, sizeof(out)));
        CHECK(Cfg_Get(out, "nes.pixel", v, sizeof(v)) && strcmp(v, "1") == 0);
        CHECK(Cfg_Get(out, "nes.scanlines", v, sizeof(v)) && strcmp(v, "1") == 0);
        CHECK(Cfg_Get(out, "nes.screen_ver", v, sizeof(v)) && strcmp(v, NSO_RETRO_SCREEN_VER) == 0);
        CHECK(!Cfg_Get(out, "nes.screen", v, sizeof(v)));
        CHECK(Cfg_Get(out, "n64.screen", v, sizeof(v)) && strcmp(v, "pixel") == 0);
        /* Marker present: keep the user's later choices, including off. */
        CHECK(!Cfg_RetroScreenLoad("nes.screen_ver=2\nnes.pixel=0\nnes.scanlines=1\n", "nes", &pixel, &scan));
        CHECK(!pixel && scan);
        pixel = false; scan = false;
        CHECK(!Cfg_RetroScreenLoad("snes.screen_ver=2\n", "snes", &pixel, &scan));
        CHECK(pixel && scan);   /* missing keys stay at the ON+ON default */
    }

    NsoMsg m;
    char out[256];
    Msg_Clear(&m); Msg_Format(&m, out, sizeof(out)); CHECK(out[0] == '\0');
    Lang_Set(LANG_EN);
    Msg_Set(&m, S_EMB_SLOT, 3, NULL); Msg_Format(&m, out, sizeof(out));
    CHECK(strcmp(out, "Save slot 3") == 0);
    Msg_Set(&m, S_REPO_ROM_NEEDED, 0, "sm.smc"); Msg_Format(&m, out, sizeof(out));
    CHECK(strcmp(out, "ROM needed: sm.smc") == 0);
    Lang_Set(LANG_PT);
    Msg_Format(&m, out, sizeof(out));
    CHECK(strcmp(out, "Precisa da ROM: sm.smc") == 0);   /* same msg re-renders */
    Msg_Set(&m, S_RAW, 0, "Super Metroid  1/3"); Msg_Format(&m, out, sizeof(out));
    CHECK(strcmp(out, "Super Metroid  1/3") == 0);
    Lang_Set((NsoLang)7);
    CHECK(Lang_Get() == LANG_EN);

    /* on / off config switch: default off, only "1" is on */
    CHECK(strcmp(Cfg_FlagValue(true), "1") == 0 && strcmp(Cfg_FlagValue(false), "0") == 0);
    CHECK(Cfg_FlagParse("1") && !Cfg_FlagParse("0") && !Cfg_FlagParse("") && !Cfg_FlagParse(NULL));

    {   /* config layout: the split, the merged read and the per-key routing */
        char dir[] = "/tmp/nso-layout-XXXXXX";
        char gpath[256], buf[512], v[32];
        size_t n;
        FILE *g;
        char *text, *merged;
        CHECK(mkdtemp(dir) != NULL);
        snprintf(llSys, sizeof(llSys), "%s/sys.cfg", dir);
        snprintf(llGame, sizeof(llGame), "%s/game.cfg", dir);
        snprintf(gpath, sizeof(gpath), "%s/global.cfg", dir);
        g = fopen(gpath, "w");
        CHECK(g != NULL);
        if (g) { fputs("language=en\nctrl.x=1\nnes.pixel=1\nnes.game.smb.map.up=W\nmegadrive.rumble=1\n", g); fclose(g); }
        Cfg_SetLayout(gpath, LL_Owner, LL_Files);
        text = Cfg_ReadAll(gpath);
        CHECK(text && Cfg_SplitWrite(text));
        free(text);
        merged = Cfg_ReadAll(gpath);
        CHECK(merged && Cfg_Get(merged, "nes.pixel", v, sizeof(v)) && strcmp(v, "1") == 0);
        CHECK(merged && Cfg_Get(merged, "nes.game.smb.map.up", v, sizeof(v)) && strcmp(v, "W") == 0);
        CHECK(merged && Cfg_Get(merged, "language", v, sizeof(v)) && strcmp(v, "en") == 0);
        free(merged);
        CHECK(Cfg_SaveKey(gpath, "nes.pixel", "0"));   /* routed to the system file */
        CHECK(Cfg_SaveKey(gpath, "language", "pt"));   /* stays global */
        g = fopen(llSys, "r");
        CHECK(g != NULL);
        if (g) { n = fread(buf, 1, sizeof(buf) - 1, g); buf[n] = '\0'; fclose(g); }
        CHECK(strstr(buf, "nes.pixel=0") != NULL);
        CHECK(strstr(buf, "language") == NULL);
        g = fopen(llGame, "r");
        CHECK(g != NULL);
        if (g) { n = fread(buf, 1, sizeof(buf) - 1, g); buf[n] = '\0'; fclose(g); }
        CHECK(strstr(buf, "nes.game.smb.map.up=W") != NULL);
        g = fopen(gpath, "r");
        CHECK(g != NULL);
        if (g) { n = fread(buf, 1, sizeof(buf) - 1, g); buf[n] = '\0'; fclose(g); }
        CHECK(strstr(buf, "language=pt") != NULL);
        CHECK(strstr(buf, "nes.pixel") == NULL);
        CHECK(strstr(buf, "ctrl.x=1") != NULL);
        CHECK(strstr(buf, "megadrive.rumble=1") != NULL);   /* a gone system's key stays global */
        Cfg_SetLayout(NULL, NULL, NULL);
        unlink(gpath); unlink(llSys); unlink(llGame);
        CHECK(rmdir(dir) == 0);
    }

    if (fails) return 1;
    puts("lang_test: ok");
    return 0;
}
