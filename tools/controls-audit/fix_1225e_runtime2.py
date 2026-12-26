"""Controls review 2026-12-25e: the keyboard-navigation flag also comes on when
something takes the focus that no pointer gave it (a handler's
forceActiveFocus(), `focus: true`), so only a focus a click or a tap gave goes
without its ring. Run once.
"""
from edit_lib import sub, report

R = "dil/runtime/"
sub(R + "dil_input.h", """// Routing's half: what happened to one key.
void note_key(""", """// Whether a pointer's press, move or release is being routed now: what an
// item taking the focus asks (Item::set_focus), to tell a focus the pointer
// gave -- a click on a ComboBox, a tap on a field -- from one a key or the
// app's own code gave.
bool in_pointer_dispatch();

// Routing's half: what happened to one key.
void note_key(""")
sub(R + "dil_input.cpp", """void route_input(const Ctx& c, Item& root)
{""", """namespace {
int g_pointer_dispatch = 0;
struct PointerDispatch
{
    PointerDispatch() { ++g_pointer_dispatch; }
    ~PointerDispatch() { --g_pointer_dispatch; }
};
} // namespace

bool input::in_pointer_dispatch() { return g_pointer_dispatch > 0; }

void route_input(const Ctx& c, Item& root)
{""")
sub(R + "dil_input.cpp", """        case InputKind::Press:
            app::set_keyboard_navigation(false);
            press(c, root, e);
            break;
        case InputKind::Move:    move_or_release(c, root, e, false); break;
        case InputKind::Release: move_or_release(c, root, e, true); break;""", """        case InputKind::Press:
        {
            app::set_keyboard_navigation(false);
            const PointerDispatch routing;
            press(c, root, e);
            break;
        }
        case InputKind::Move:
        {
            const PointerDispatch routing;
            move_or_release(c, root, e, false);
            break;
        }
        case InputKind::Release:
        {
            const PointerDispatch routing;
            move_or_release(c, root, e, true);
            break;
        }""")
sub(R + "dil_focus.cpp", """#include "dil/runtime/dil.h"
#include "dil/runtime/dil_keyseq.h"
""", """#include "dil/runtime/dil.h"
#include "dil/runtime/dil_keyseq.h"
#include "dil/runtime/dil_screen.h"
""")
sub(R + "dil_focus.cpp", """void Item::set_focus(bool on)
{
    if (on)
        g_arrival = 0;
""", """void Item::set_focus(bool on)
{
    if (on)
        g_arrival = 0;
    // A focus no pointer gave -- a handler's forceActiveFocus(), `focus: true`
    // -- shows as the keyboard's does (app::keyboard_navigation()): only what
    // a click or a tap focused goes without its ring.
    if (on && !input::in_pointer_dispatch())
        app::set_keyboard_navigation(true);
""")
sub(R + "dil_screen.h", """// Whether the last thing the person used was the keyboard: true from a key
// going down, false from a press of a mouse, a finger or a pen (route_input()
// says which). `Dil.application.keyboardNavigation`, which is what a control's
// `visualFocus` asks besides its focus -- the ring is drawn for someone
// walking the screen with keys, not round whatever a click left the focus on
// -- and what a menu underlines its mnemonics by. A change bumps version().""",
    """// Whether the keyboard is what is in use: true from a key going down, and
// from anything taking the focus that no pointer gave it (a handler's
// forceActiveFocus(), `focus: true`: Item::set_focus); false from a press of
// a mouse, a finger or a pen (route_input() says which).
// `Dil.application.keyboardNavigation`, which is what a control's
// `visualFocus` asks besides its focus -- the ring is drawn for someone
// walking the screen with keys, not round whatever a click left the focus on
// -- and what a menu underlines its mnemonics by. A change bumps version().""")
report()
