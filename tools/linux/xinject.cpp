// Drives an X server with XTest: pointer moves, clicks, wheel and typed keys, for the input checks of the
// X11 backend in a nested Xephyr (Wayland offers no way to inject events from outside).
//
//   xinject <display> move X Y | click [1|2|3] | down [N] | up [N] | scroll up|down [N] | key <keysym> [mods...]
//           | type <text> | sleep MS
//
// Several commands may follow one another:  xinject :2 move 100 80 click 1 type "héllo" key Return
// Built by tools/linux/xinject.sh with the host compiler; XTest is loaded at run time.
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <dlfcn.h>
#include <string.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>

typedef int (*FakeKey)(Display*, unsigned int, Bool, unsigned long);
typedef int (*FakeButton)(Display*, unsigned int, Bool, unsigned long);
typedef int (*FakeMotion)(Display*, int, int, int, unsigned long);

static Display* dpy;
static FakeKey fake_key;
static FakeButton fake_button;
static FakeMotion fake_motion;

static void key(KeySym sym, bool shift = false)
{
    const KeyCode kc = XKeysymToKeycode(dpy, sym);
    if (!kc) { fprintf(stderr, "xinject: no key for keysym 0x%lx\n", (unsigned long)sym); return; }
    const KeyCode sh = XKeysymToKeycode(dpy, XK_Shift_L);
    if (shift) fake_key(dpy, sh, True, 0);
    fake_key(dpy, kc, True, 0);
    fake_key(dpy, kc, False, 0);
    if (shift) fake_key(dpy, sh, False, 0);
    XFlush(dpy);
    usleep(20000);
}

int main(int argc, char** argv)
{
    if (argc < 3) { fprintf(stderr, "usage: xinject <display> commands...\n"); return 2; }
    dpy = XOpenDisplay(argv[1]);
    if (!dpy) { fprintf(stderr, "xinject: cannot open %s\n", argv[1]); return 1; }
    void* h = dlopen("libXtst.so.6", RTLD_NOW);
    if (!h) { fprintf(stderr, "xinject: no libXtst\n"); return 1; }
    fake_key = (FakeKey)dlsym(h, "XTestFakeKeyEvent");
    fake_button = (FakeButton)dlsym(h, "XTestFakeButtonEvent");
    fake_motion = (FakeMotion)dlsym(h, "XTestFakeMotionEvent");
    for (int i = 2; i < argc; ++i)
    {
        const std::string c = argv[i];
        if (c == "move" && i + 2 < argc) { fake_motion(dpy, -1, atoi(argv[i + 1]), atoi(argv[i + 2]), 0); i += 2; }
        else if (c == "click") { int b = (i + 1 < argc && atoi(argv[i + 1]) > 0) ? atoi(argv[++i]) : 1; fake_button(dpy, b, True, 0); fake_button(dpy, b, False, 0); }
        else if (c == "down") { int b = (i + 1 < argc && atoi(argv[i + 1]) > 0) ? atoi(argv[++i]) : 1; fake_button(dpy, b, True, 0); }
        else if (c == "up") { int b = (i + 1 < argc && atoi(argv[i + 1]) > 0) ? atoi(argv[++i]) : 1; fake_button(dpy, b, False, 0); }
        else if (c == "scroll" && i + 1 < argc) { const int b = std::string(argv[++i]) == "up" ? 4 : 5; int n = (i + 1 < argc && atoi(argv[i + 1]) > 0) ? atoi(argv[++i]) : 1; while (n--) { fake_button(dpy, b, True, 0); fake_button(dpy, b, False, 0); } }
        else if (c == "key" && i + 1 < argc)
        {
            const std::string name = argv[++i];
            const KeySym s = XStringToKeysym(name.c_str());
            if (s == NoSymbol) { fprintf(stderr, "xinject: unknown key %s\n", name.c_str()); return 1; }
            // modifiers listed after the key: ctrl, alt, shift
            bool ctrl = false, alt = false, shift = false;
            while (i + 1 < argc && (!strcmp(argv[i + 1], "ctrl") || !strcmp(argv[i + 1], "alt") || !strcmp(argv[i + 1], "shift")))
            { const std::string m = argv[++i]; ctrl |= m == "ctrl"; alt |= m == "alt"; shift |= m == "shift"; }
            if (ctrl) fake_key(dpy, XKeysymToKeycode(dpy, XK_Control_L), True, 0);
            if (alt) fake_key(dpy, XKeysymToKeycode(dpy, XK_Alt_L), True, 0);
            key(s, shift);
            if (alt) fake_key(dpy, XKeysymToKeycode(dpy, XK_Alt_L), False, 0);
            if (ctrl) fake_key(dpy, XKeysymToKeycode(dpy, XK_Control_L), False, 0);
        }
        else if (c == "type" && i + 1 < argc)
        {
            // ASCII only: each character through its keysym, Shift for upper case and the shifted symbols.
            for (const char* p = argv[++i]; *p; ++p)
            {
                const unsigned char ch = (unsigned char)*p;
                KeySym s = ch; bool shift = false;
                if (ch >= 'A' && ch <= 'Z') shift = true;
                else if (strchr("~!@#$%^&*()_+{}|:\"<>?", ch)) shift = true;
                if (ch == ' ') s = XK_space;
                key(s, shift);
            }
        }
        else if (c == "sleep" && i + 1 < argc) { XFlush(dpy); usleep((useconds_t)atoi(argv[++i]) * 1000); }
        else { fprintf(stderr, "xinject: bad command %s\n", c.c_str()); return 2; }
        XFlush(dpy);
        usleep(30000);
    }
    XSync(dpy, False);
    XCloseDisplay(dpy);
    return 0;
}
