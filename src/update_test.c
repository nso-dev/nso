#include <stdio.h>
#include "update.h"
#include "screenanim.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "update_test: FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void)
{
    char tag[64], url[1024], dig[80];
    static const char json[] =
        "{\n \"tag_name\": \"v0.2.2\",\n \"assets\": [\n"
        "  {\"name\": \"nso-0.2.2-src.tar.gz\", \"digest\": \"sha256:"
        "1111111111111111111111111111111111111111111111111111111111111111\","
        "   \"browser_download_url\": \"https://github.com/nso-dev/nso/releases/download/v0.2.2/nso-0.2.2-src.tar.gz\"},\n"
        "  {\"name\": \"nso-0.2.2-linux-x86_64.tar.gz\", \"digest\": \"sha256:"
        "abcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcd\","
        "   \"browser_download_url\": \"https://github.com/nso-dev/nso/releases/download/v0.2.2/nso-0.2.2-linux-x86_64.tar.gz\"}\n"
        " ]\n}";

    CHECK(Update_VersionNewer("v0.2.2", "0.2.1"));
    CHECK(Update_VersionNewer("0.10.0", "0.9.9"));
    CHECK(Update_VersionNewer("v1.0", "0.9.9"));
    CHECK(!Update_VersionNewer("v0.2.1", "0.2.1"));
    CHECK(!Update_VersionNewer("v0.2.0", "0.2.1"));
    CHECK(!Update_VersionNewer("nightly", "0.2.1"));
    CHECK(!Update_VersionNewer("", "0.2.1"));

    CHECK(Update_ParseRelease(json, tag, sizeof tag, url, sizeof url, dig, sizeof dig, 0));
    CHECK(strcmp(tag, "v0.2.2") == 0);
    CHECK(strstr(url, "linux-x86_64.tar.gz") != NULL);
    CHECK(strcmp(dig, "abcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcdefabcd") == 0);

    /* foreign host is refused unless the test override is on */
    {
        static const char evil[] =
            "{\"tag_name\":\"v9.9.9\",\"assets\":[{\"browser_download_url\":"
            "\"https://evil.example/nso-9.9.9-linux-x86_64.tar.gz\"}]}";
        CHECK(!Update_ParseRelease(evil, tag, sizeof tag, url, sizeof url, dig, sizeof dig, 0));
        CHECK(Update_ParseRelease(evil, tag, sizeof tag, url, sizeof url, dig, sizeof dig, 1));
        CHECK(dig[0] == '\0');
    }
    /* no linux asset, bad tag */
    CHECK(!Update_ParseRelease("{\"tag_name\":\"v1.0.0\",\"assets\":[]}", tag, sizeof tag, url, sizeof url, dig, sizeof dig, 0));
    CHECK(!Update_ParseRelease("{\"tag_name\":\"v1;rm\",\"assets\":[]}", tag, sizeof tag, url, sizeof url, dig, sizeof dig, 1));
    CHECK(!Update_ParseRelease("not json", tag, sizeof tag, url, sizeof url, dig, sizeof dig, 1));

    /* release info: name, unescaped notes, package size, restart */
    {
        static const char rel[] =
            "{\"url\":\"x\",\"author\":{\"login\":\"Vulto\"},\"tag_name\":\"v0.3.0\",\"target_commitish\":\"main\","
            "\"name\":\"NSO 0.3.0 \\u2014 updates\",\"assets\":[{\"name\":\"nso-0.3.0-src.tar.gz\",\"size\":11,"
            "\"browser_download_url\":\"https://github.com/nso-dev/nso/releases/download/v0.3.0/nso-0.3.0-src.tar.gz\"},"
            "{\"name\":\"nso-0.3.0-linux-x86_64.tar.gz\",\"size\": 39867492,\"digest\":null,"
            "\"browser_download_url\":\"https://github.com/nso-dev/nso/releases/download/v0.3.0/nso-0.3.0-linux-x86_64.tar.gz\"}],"
            "\"body\":\"## Changes\\r\\n\\r\\n- **Updates menu.** The Downloads button opens it.\\n"
            "- Fix: \\\"quoted\\\" `code` and [a link](https://x.y) \\ud83c\\udfae\\n\"}";
        UpdateInfo u;
        CHECK(Update_ParseInfo(rel, &u, 0));
        CHECK(strcmp(u.tag, "v0.3.0") == 0);
        CHECK(strcmp(u.name, "NSO 0.3.0 \xe2\x80\x94 updates") == 0);
        CHECK(u.size == 39867492LL);
        CHECK(u.restart == 1);
        CHECK(strstr(u.body, "- **Updates menu.**") != NULL);
        CHECK(strstr(u.body, "\"quoted\"") != NULL);
        CHECK(strstr(u.body, "\xf0\x9f\x8e\xae") != NULL);   /* surrogate pair -> one UTF-8 emoji */
        CHECK(Update_VersionNewer(u.tag, "0.2.2"));          /* update available */
        CHECK(!Update_VersionNewer(u.tag, "0.3.0"));         /* up to date */
        CHECK(!Update_ParseInfo("not json", &u, 1));
    }
    /* summary: bullets, bold titles, first sentences, markdown stripped, the rest counted */
    {
        char out[2048];
        int more = -1, n;
        static const char notes[] =
            "NSO 0.3.0 \xe2\x80\x94 intro paragraph that is not a bullet.\n\n"
            "## Changes\n\n"
            "- **Mupen64Plus removed.** NSO no longer builds, ships or launches it.\n"
            "- **#1** \xe2\x80\x94 Games launch. Mednafen is bundled next to `nso`.\n"
            "- **Any pad drives the menus at once.** When another\n  connected pad took the menus...\n"
            "  - nested detail, left out\n"
            "- Plain change with a [link](https://example.com) and `code`. Second sentence.\n"
            "```\n- not a bullet in code\n```\n"
            "- Fifth\n- Sixth\n- Seventh\n\n"
            "**Full Changelog**: https://github.com/nso-dev/nso/compare/v0.2.2...v0.3.0\n";
        n = Update_Summary(notes, out, sizeof out, 6, &more);
        CHECK(n == 6);
        CHECK(more == 1);
        CHECK(strncmp(out, "Mupen64Plus removed.\n", 21) == 0);
        CHECK(strstr(out, "\n#1 \xe2\x80\x94 Games launch.\n") != NULL);
        CHECK(strstr(out, "\nAny pad drives the menus at once.\n") != NULL);
        CHECK(strstr(out, "\nPlain change with a link and code.\n") != NULL);
        CHECK(strstr(out, "nested") == NULL && strstr(out, "intro") == NULL && strstr(out, "not a bullet") == NULL);
        CHECK(strstr(out, "Full Changelog") == NULL && strstr(out, "**") == NULL && strstr(out, "`") == NULL);
        /* no bullets: the paragraphs, each shortened to its first sentence */
        n = Update_Summary("# Title\n\nFirst release. Details follow here.\n\nSecond paragraph\nwraps here.", out, sizeof out, 6, &more);
        CHECK(n == 2 && more == 0);
        CHECK(strcmp(out, "First release.\nSecond paragraph wraps here.") == 0);
        /* a long change is cut at a word with "..." */
        n = Update_Summary("- aaaa bbbb cccc dddd eeee ffff gggg hhhh iiii jjjj kkkk llll mmmm nnnn oooo pppp qqqq rrrr ssss tttt uuuu vvvv wwww xxxx yyyy zzzz", out, sizeof out, 6, &more);
        CHECK(n == 1 && strlen(out) <= 110 && strcmp(out + strlen(out) - 3, "...") == 0);
        CHECK(Update_Summary("", out, sizeof out, 6, &more) == 0 && out[0] == '\0');
        CHECK(Update_Summary(NULL, out, sizeof out, 6, &more) == 0);
    }

    /* pacing: "Checking..." stays up 0.8 s for a check started on the screen, not for an old one */
    CHECK(Update_ShowChecking(1, 0.0, 0.0, 99.0, UPDATE_CHECK_MIN_SEC));
    CHECK(Update_ShowChecking(0, 10.0, 10.0, 10.3, UPDATE_CHECK_MIN_SEC));
    CHECK(!Update_ShowChecking(0, 10.0, 10.0, 10.9, UPDATE_CHECK_MIN_SEC));
    CHECK(!Update_ShowChecking(0, 2.0, 10.0, 10.1, UPDATE_CHECK_MIN_SEC));   /* checked before it opened */
    /* the Update button: only with an update, somewhere to install it, and nothing running */
    CHECK(Update_ButtonEnabled(1, 1, 0));
    CHECK(!Update_ButtonEnabled(0, 1, 0));   /* up to date / checking / offline */
    CHECK(!Update_ButtonEnabled(1, 0, 0));   /* dev build */
    CHECK(!Update_ButtonEnabled(1, 1, 1));   /* installing */
    /* screen motion: eased, snappy (done within its duration), both ways */
    {
        ScreenAnim a = { 0.0f, true };
        int frames = 0;
        CHECK(Anim_EaseOutCubic(0.0f) == 0.0f && Anim_EaseOutCubic(1.0f) == 1.0f);
        CHECK(Anim_EaseOutCubic(0.5f) > 0.8f);   /* most of the way in the first half: feels quick */
        while (a.t < 1.0f && frames < 100) { ScreenAnim_Step(&a, 1.0f / 60.0f, SCREEN_ANIM_OPEN_SEC); frames++; }
        CHECK(frames <= 9 && ScreenAnim_Visible(&a) == 1.0f);   /* 0.14 s at 60 fps */
        a.open = false;
        ScreenAnim_Step(&a, 1.0f / 60.0f, SCREEN_ANIM_OPEN_SEC);
        CHECK(ScreenAnim_Visible(&a) < 0.75f && ScreenAnim_Drawn(&a));   /* a close moves at once */
        for (int i = 0; i < 20; i++) ScreenAnim_Step(&a, 1.0f / 60.0f, SCREEN_ANIM_OPEN_SEC);
        CHECK(!ScreenAnim_Drawn(&a));
    }

    /* numbered items ("**#1** — ...", "1. ...") and characters the font lacks */
    {
        char sum[1024], x[256];
        int more = 0, n;
        n = Update_Summary("- **#1** \xe2\x80\x94 Games launch.\n- **#2** \xe2\x80\x94 config/ is created.\n", sum, sizeof sum, 6, &more);
        CHECK(n == 2 && !strcmp(sum, "#1 \xe2\x80\x94 Games launch.\n#2 \xe2\x80\x94 config/ is created."));
        n = Update_Summary("1. First change\n2) Second change\n3. Third\n", sum, sizeof sum, 6, &more);
        CHECK(n == 3 && !strcmp(sum, "First change\nSecond change\nThird"));
        snprintf(x, sizeof x, "#3 / #11 \xe2\x88\x92 5 \xe2\x80\xa6 \xe2\x80\x9cquoted\xe2\x80\x9d it\xe2\x80\x99s a\xe2\x86\x92" "b \xe2\x80\xa2 c \xf0\x9f\x8e\xae d; e=f <g> | h");
        Update_FontSafe(x);
        CHECK(!strcmp(x, "#3 / #11 - 5 ... \"quoted\" it's a->b - c d; e=f <g> | h"));
        /* every character left is one the font has */
        {
            int okAll = 1;
            for (size_t i = 0; x[i]; ) {
                size_t l;
                Update_Utf8Decode(x + i, strlen(x + i), &l);
                if (!Update_FontHas(x + i, l)) okAll = 0;
                i += l;
            }
            CHECK(okAll);
        }
        snprintf(x, sizeof x, "a\xc2\xa0\xc2\xa0 b \xe2\x80\x8b c");
        Update_FontSafe(x);
        CHECK(!strcmp(x, "a b c"));
    }

    if (!fails) puts("update_test: ok");
    return fails ? 1 : 0;
}
