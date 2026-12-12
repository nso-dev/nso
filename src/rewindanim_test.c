/* rewindanim_test.c - the rewind screen's timeline against the reference measurements. */
#include <stdio.h>
#include "rewindanim.h"

static int fails = 0;
static void near(const char *what, float got, float want, float tol)
{
    if (fabsf(got - want) > tol) { fprintf(stderr, "FAIL %s: %.4f, want %.4f\n", what, (double)got, (double)want); fails++; }
}

int main(void)
{
    /* the table: reference frames, interpolated */
    near("scale 86", RewindAnim_LookAt(86).scale, 1.0f, 0.0001f);
    near("scale 89", RewindAnim_LookAt(89).scale, 767.0f / 875.0f, 0.001f);
    near("scale 92", RewindAnim_LookAt(92).scale, 655.0f / 875.0f, 0.001f);
    near("scale 100", RewindAnim_LookAt(100).scale, 657.0f / 875.0f, 0.001f);
    near("scale 106", RewindAnim_LookAt(106).scale, 733.0f / 875.0f, 0.001f);
    near("scale 111", RewindAnim_LookAt(111).scale, 1.0f, 0.0001f);
    near("scale 89.5", RewindAnim_LookAt(89.5f).scale, (767.0f + 711.0f) / 2.0f / 875.0f, 0.002f);
    near("panel top 92", RewindAnim_LookAt(92).panelTop, 514.0f / 720.0f, 0.001f);
    near("panel top 106", RewindAnim_LookAt(106).panelTop, 560.0f / 720.0f, 0.001f);
    near("panel alpha 91", RewindAnim_LookAt(91).panelAlpha, 0.85f, 0.001f);
    near("bar 95", RewindAnim_LookAt(95).bar, 0.20f, 0.001f);
    near("bar 102", RewindAnim_LookAt(102).bar, 1.0f, 0.001f);
    near("cap1 96", RewindAnim_LookAt(96).cap1, 0.30f, 0.001f);
    near("cap1 98", RewindAnim_LookAt(98).cap1, 0.0f, 0.001f);
    near("cap2 100", RewindAnim_LookAt(100).cap2, 0.82f, 0.001f);
    near("cap2 109", RewindAnim_LookAt(109).cap2, 0.0f, 0.001f);
    near("idle bar", RewindAnim_LookAt(0).bar, 1.0f, 0.001f);
    near("after exit cap1", RewindAnim_LookAt(500).cap1, 0.0f, 0.001f);
    near("after exit bar", RewindAnim_LookAt(500).bar, 0.0f, 0.001f);
    near("start alpha 0", RewindAnim_StartAlpha(0.0f), 0.0f, 0.001f);
    near("start alpha in", RewindAnim_StartAlpha(0.05f), 0.5f, 0.001f);
    near("start alpha hold", RewindAnim_StartAlpha(3.0f), 1.0f, 0.001f);
    near("start alpha fading", RewindAnim_StartAlpha(REWIND_START_SEC + 2.0f / REWIND_REF_FPS), 0.78f, 0.001f);
    near("start alpha gone", RewindAnim_StartAlpha(REWIND_START_SEC + 0.2f), 0.0f, 0.001f);
    near("start alpha late", RewindAnim_StartAlpha(60.0f), 0.0f, 0.001f);

    /* press and hold: reference frame 92 is 6 frames after 86, 103 is 17 */
    RewindAnim a;
    RewindAnim_Init(&a);
    near("idle f", a.f, 86.0f, 0.001f);
    if (RewindAnim_Active(&a)) { fprintf(stderr, "FAIL idle active\n"); fails++; }
    for (int i = 0; i < 6; i++) RewindAnim_Step(&a, true, 1.0f / REWIND_REF_FPS);
    near("pressed 6 frames", a.f, 92.0f, 0.01f);
    if (RewindAnim_RealWindowShows(&a)) { fprintf(stderr, "FAIL real window shown while shrunk\n"); fails++; }
    for (int i = 0; i < 100; i++) RewindAnim_Step(&a, true, 1.0f / 60.0f);
    near("hold", a.f, 103.0f, 0.001f);
    /* released from the hold: 103 -> 111, then idle again (no extra fade) */
    for (int i = 0; i < 7; i++) RewindAnim_Step(&a, false, 1.0f / REWIND_REF_FPS);
    near("exit 7 frames", a.f, 110.0f, 0.01f);
    RewindAnim_Step(&a, false, 1.0f / REWIND_REF_FPS);
    if (RewindAnim_Active(&a)) { fprintf(stderr, "FAIL still active after exit\n"); fails++; }
    if (!RewindAnim_RealWindowShows(&a)) { fprintf(stderr, "FAIL real window hidden at full size\n"); fails++; }

    /* early release plays the enter backwards, back to idle */
    RewindAnim_Init(&a);
    for (int i = 0; i < 4; i++) RewindAnim_Step(&a, true, 1.0f / REWIND_REF_FPS);
    RewindAnim_Step(&a, false, 1.0f / REWIND_REF_FPS);
    near("early release", a.f, 89.0f, 0.01f);
    for (int i = 0; i < 10; i++) RewindAnim_Step(&a, false, 1.0f / REWIND_REF_FPS);
    if (RewindAnim_Active(&a)) { fprintf(stderr, "FAIL early release stuck\n"); fails++; }

    /* pressed again while leaving: back to the matching shrink, not a jump */
    RewindAnim_Init(&a);
    for (int i = 0; i < 40; i++) RewindAnim_Step(&a, true, 1.0f / REWIND_REF_FPS);
    for (int i = 0; i < 4; i++) RewindAnim_Step(&a, false, 1.0f / REWIND_REF_FPS);
    float before = RewindAnim_Look(&a).scale;
    RewindAnim_Step(&a, true, 0.0f);
    near("re-press scale", RewindAnim_Look(&a).scale, before, 0.01f);
    if (a.phase != 1) { fprintf(stderr, "FAIL re-press phase\n"); fails++; }

    /* strip, in seconds: the entries the game can go to, a tap moves the chosen point one second */
    {
        uint32_t sl[8] = { 120, 0, 60, 300, 180, 30, 240, 360 }, ent[9];
        int idx[9];
        int n = RewindStrip_Entries(sl, 8, 300, 300, ent, idx);   /* 300 and 360 are not before the frame 300 */
        near("entries count", (float)n, 6.0f, 0.0f);
        near("entries oldest", (float)ent[0], 30.0f, 0.0f);
        near("entries slot of oldest", (float)idx[0], 5.0f, 0.0f);
        near("entries last is the frame", (float)ent[n - 1], 300.0f, 0.0f);
        near("entries last is live", (float)idx[n - 1], -1.0f, 0.0f);
        near("entries sorted", (float)(ent[1] < ent[2] && ent[2] < ent[3]), 1.0f, 0.0f);
        n = RewindStrip_Entries(sl, 8, 300, 100, ent, idx);   /* only the last 100 frames can be reached */
        near("entries within history", (float)n, 2.0f, 0.0f);
        near("entries first within history", (float)ent[0], 240.0f, 0.0f);

        /* three taps back from frame 1147 (history 599, 60 frames a second): 1087, 1027, 967 */
        int off = 0;
        for (int i = 0; i < 3; i++) off = RewindStrip_Step(off, 599, 60, REWIND_STRIP_SIDE, 1);
        near("3 taps back", (float)(1147 - off), 967.0f, 0.0f);
        near("1 tap back", (float)(1147 - RewindStrip_Step(0, 599, 60, REWIND_STRIP_SIDE, 1)), 1087.0f, 0.0f);
        near("2 taps back", (float)(1147 - RewindStrip_Step(60, 599, 60, REWIND_STRIP_SIDE, 1)), 1027.0f, 0.0f);
        /* clamped to the oldest frame the history allows: 548, then it stays */
        off = 0;
        for (int i = 0; i < 12; i++) off = RewindStrip_Step(off, 599, 60, REWIND_STRIP_SIDE, 1);
        near("clamp to the oldest", (float)(1147 - off), 548.0f, 0.0f);
        near("clamp stays", (float)RewindStrip_Step(599, 599, 60, REWIND_STRIP_SIDE, 1), 599.0f, 0.0f);
        near("no history", (float)RewindStrip_Step(0, 0, 60, REWIND_STRIP_SIDE, 1), 0.0f, 0.0f);
        near("short history", (float)RewindStrip_Step(0, 25, 60, REWIND_STRIP_SIDE, 1), 25.0f, 0.0f);
        /* forward: one second a tap, at most REWIND_STRIP_SIDE seconds ahead of the game even with no future */
        off = 0;
        for (int i = 0; i < 3; i++) off = RewindStrip_Step(off, 599, 60, REWIND_STRIP_SIDE, 2);
        near("3 taps forward", (float)(1147 - off), 1147.0f + 180.0f, 0.0f);
        near("forward cap", (float)RewindStrip_Step(-180, 599, 60, REWIND_STRIP_SIDE, 2), -180.0f, 0.0f);
        near("forward from the past", (float)(1147 - RewindStrip_Step(180, 599, 60, REWIND_STRIP_SIDE, 2)), 1147.0f - 120.0f, 0.0f);
        near("back then forward", (float)RewindStrip_Step(RewindStrip_Step(0, 599, 60, REWIND_STRIP_SIDE, 1), 599, 60, REWIND_STRIP_SIDE, 2), 0.0f, 0.0f);
        near("forward after a clamp", (float)RewindStrip_Step(25, 25, 60, REWIND_STRIP_SIDE, 2), -35.0f, 0.0f);

        /* the thumbnail nearest to each second; ahead of the game a placeholder; older than the history, nothing */
        n = RewindStrip_Entries(sl, 8, 300, 300, ent, idx);   /* 30 60 120 180 240 300 */
        near("pick exact", (float)ent[RewindStrip_Pick(ent, n, 120, 0)], 120.0f, 0.0f);
        near("pick nearest below", (float)ent[RewindStrip_Pick(ent, n, 140, 0)], 120.0f, 0.0f);
        near("pick nearest above", (float)ent[RewindStrip_Pick(ent, n, 160, 0)], 180.0f, 0.0f);
        near("pick the frame", (float)ent[RewindStrip_Pick(ent, n, 300, 0)], 300.0f, 0.0f);
        near("pick ahead", (float)RewindStrip_Pick(ent, n, 301, 0), -1.0f, 0.0f);
        near("pick older than the history", (float)RewindStrip_Pick(ent, n, 10, 20), -2.0f, 0.0f);
        near("pick the oldest", (float)ent[RewindStrip_Pick(ent, n, 20, 20)], 30.0f, 0.0f);
    }
    near("strip side", REWIND_STRIP_SIDE, 3.0f, 0.0f);
    /* opacity: under the selected frame opaque (covered), opaque at one step, fading to the 4th */
    near("alpha under centre", RewindStrip_Alpha(0.25f), 1.0f, 0.001f);
    near("alpha at centre", RewindStrip_Alpha(0.0f), 0.0f, 0.001f);
    near("alpha 1st", RewindStrip_Alpha(1.0f), 1.0f, 0.001f);
    near("alpha 2nd", RewindStrip_Alpha(2.0f), 0.75f, 0.001f);
    near("alpha 3rd", RewindStrip_Alpha(3.0f), 0.5f, 0.001f);
    near("alpha sliding out", RewindStrip_Alpha(3.5f), 0.25f, 0.001f);
    near("alpha gone", RewindStrip_Alpha(4.0f), 0.0f, 0.001f);
    near("alpha right 1st", RewindStrip_Alpha(-1.0f), 1.0f, 0.001f);
    near("alpha right 2nd", RewindStrip_Alpha(-2.0f), 0.75f, 0.001f);
    near("alpha right 3rd", RewindStrip_Alpha(-3.0f), 0.5f, 0.001f);
    near("alpha right gone", RewindStrip_Alpha(-4.0f), 0.0f, 0.001f);
    /* a tap: the strip reaches the step's target in REWIND_SNAP_SEC, eased, then stays there */
    near("snap start", RewindStrip_SnapFrame(120, 60, 0.0f), 120.0f, 0.001f);
    near("snap half", RewindStrip_SnapFrame(120, 60, REWIND_SNAP_SEC * 0.5f), 90.0f, 0.001f);
    near("snap eased early", RewindStrip_SnapFrame(120, 60, REWIND_SNAP_SEC * 0.25f), 120.0f - 60.0f * 0.0625f, 0.001f);
    near("snap done", RewindStrip_SnapFrame(120, 60, 1.0f), 60.0f, 0.001f);

    /* Rewind <-> Suspend Menu handoff: the game is never unpaused on the way */
    {
        bool w;
        w = RewindHandoff_WantPause(true, 0, false, false, false, false);
        if (!w) { fprintf(stderr, "FAIL pause while the screen is open\n"); fails++; }
        w = RewindHandoff_WantPause(true, 1, false, false, false, false);
        if (w) { fprintf(stderr, "FAIL rewinding is not paused\n"); fails++; }
        w = RewindHandoff_WantPause(false, 0, false, true, false, false);
        if (!w) { fprintf(stderr, "FAIL ZR: paused while the screen leaves\n"); fails++; }
        w = RewindHandoff_WantPause(false, 0, false, false, true, false);
        if (!w) { fprintf(stderr, "FAIL ZR: paused until the menu took over\n"); fails++; }
        w = RewindHandoff_WantPause(false, 0, false, false, false, true);
        if (!w) { fprintf(stderr, "FAIL ZL: paused until the screen opens\n"); fails++; }
        w = RewindHandoff_WantPause(false, 0, false, false, false, false);
        if (w) { fprintf(stderr, "FAIL nothing pending: the game runs\n"); fails++; }
        if (RewindHandoff_MenuStep(true, true, false, true, 0.1f) != REWIND_HANDOFF_WAIT) { fprintf(stderr, "FAIL waits for the screen to leave\n"); fails++; }
        if (RewindHandoff_MenuStep(true, false, false, false, 0.1f) != REWIND_HANDOFF_WAIT) { fprintf(stderr, "FAIL waits for the pause\n"); fails++; }
        if (RewindHandoff_MenuStep(true, true, true, false, 0.1f) != REWIND_HANDOFF_WAIT) { fprintf(stderr, "FAIL waits for the pause key up\n"); fails++; }
        if (RewindHandoff_MenuStep(true, true, false, false, 0.1f) != REWIND_HANDOFF_GO) { fprintf(stderr, "FAIL goes when paused and left\n"); fails++; }
        if (RewindHandoff_MenuStep(false, false, false, false, 0.0f) != REWIND_HANDOFF_GO) { fprintf(stderr, "FAIL no pause support: go\n"); fails++; }
        if (RewindHandoff_MenuStep(true, false, false, false, REWIND_HANDOFF_MAX_SEC + 0.1f) != REWIND_HANDOFF_TIMEOUT) { fprintf(stderr, "FAIL stuck pause times out\n"); fails++; }
    }

    if (fails) { fprintf(stderr, "%d failures\n", fails); return 1; }
    puts("rewindanim_test: ok");
    return 0;
}
