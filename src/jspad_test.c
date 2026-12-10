/* jspad_test.c - the capture logic of jspad.c (no device, no GUI): a clear press registers once,
 * then nothing registers until the pad is all at rest. */
#include "jspad.c"
#include <assert.h>

#if defined(__linux__)
#define BTN(n, v) Feed(d, 0, JS_EVENT_BUTTON, (n), (v), false)
#define AX(n, v) Feed(d, 0, JS_EVENT_AXIS, (n), (v), false)

static JsDev *Fresh(int axesInit)
{
    JsDev *d = &devs[0];
    memset(devs, 0, sizeof(devs));
    d->fd = -1;
    devCount = 1;
    havePress = false;
    for (int a = 0; a < 6; a++) Feed(d, 0, JS_EVENT_AXIS, a, axesInit, true);
    return d;
}

int main(void)
{
    JsDev *d = Fresh(-32767);   /* opened before its first report: every axis at the minimum */
    /* the first centred report of a stick is its rest, not a press */
    AX(0, 0); AX(1, 0);
    assert(d->seq == 0 && !d->waitRest);
    /* push, then release to centre: one press, the release is not another */
    AX(1, -32767);
    assert(d->seq == 1 && d->lastKind == 2 && d->lastIdx == 1 && d->waitRest);
    AX(1, 0);
    assert(d->seq == 1 && !d->waitRest);
    /* a button and an axis in one report: the first is the press, the second its echo */
    BTN(7, 1); AX(5, 32767);
    assert(d->seq == 2 && d->lastKind == 1 && d->lastIdx == 7);
    /* until everything is back at rest nothing new counts */
    BTN(7, 0);
    assert(d->waitRest);
    BTN(3, 1);
    assert(d->seq == 2);
    BTN(3, 0); AX(5, -32767);   /* a trigger's rest is its minimum */
    assert(!d->waitRest || d->engaged[5]);
    AX(5, -32767);
    assert(!d->waitRest && d->seq == 2);
    /* a press right after counts again; a small wobble does not */
    AX(0, 5000);
    assert(d->seq == 2);
    AX(0, 0); AX(0, 32767);
    assert(d->seq == 3 && d->lastKind == 3 && d->lastIdx == 0);
    AX(0, 0);
    assert(!d->waitRest);
    /* a trigger that rests at its minimum: its press is away from the minimum */
    AX(4, -32767);
    assert(d->seq == 3);
    AX(4, 32767);
    assert(d->seq == 4 && d->lastKind == 3 && d->lastIdx == 4);
    AX(4, -32767);
    assert(!d->waitRest);
    /* a press released inside the same drain does not leave the pad waiting */
    BTN(1, 1); BTN(1, 0);
    assert(d->seq == 5 && !d->waitRest);
    puts("jspad_test: ok");
    return 0;
}
#else
int main(void) { return 0; }
#endif
