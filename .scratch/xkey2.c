#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <stdlib.h>
#include <unistd.h>
int main(int argc, char **argv) {
    Display *d = XOpenDisplay(NULL);
    if (!d) return 1;
    XTestFakeMotionEvent(d, -1, 500, 300, 0); XFlush(d); usleep(200000);
    for (int i = 1; i < argc; i++) {
        KeySym ks = argv[i][0] == 'd' ? XK_Down : argv[i][0] == 'u' ? XK_Up : argv[i][0] == 'r' ? XK_Return : argv[i][0] == 'l' ? XK_Left : argv[i][0] == 'g' ? XK_Right : argv[i][0] == 'e' ? XK_Escape : argv[i][0] == 'a' ? XK_a : argv[i][0] == 'b' ? XK_b : XK_y;
        KeyCode kc = XKeysymToKeycode(d, ks);
        XTestFakeKeyEvent(d, kc, True, 0); XFlush(d); usleep(80000);
        XTestFakeKeyEvent(d, kc, False, 0); XFlush(d); usleep(300000);
    }
    XCloseDisplay(d);
    return 0;
}
