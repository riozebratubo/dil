// AT-SPI2 for a DIL window: what Orca, Accerciser and dogtail see on a Linux desktop. A provider over dil::a11y
// -- the tree TalkBack reads on Android, UI Automation on Windows (dil_win32_uia.h) and VoiceOver on the Mac
// (dil_a11y_cocoa.h) -- so an app that writes Accessible.* is reachable on all of them.
//
// The desktop's accessibility bus is a D-Bus of its own, found through the session bus (org.a11y.Bus). The
// bridge connects to it with DIL's own client (dil_dbus.h), makes the application a child of the desktop, and
// answers for three levels of objects: the application, its window (a frame) and one object for each node
// of the tree. Clients ask on the host's thread, between frames, so the provider serves the last snapshot
// the host published (update()); an action (a click, which Orca's activate is) is queued and performed by the
// next frame as a tap at the node's centre (take_taps()), so it takes the path a click does.
//
// Offered: org.a11y.atspi.Accessible (names, descriptions, roles, states, parents and children), Application,
// Component (where a node is, which node is at a point) and Action ("click"; "increment" and "decrement" for a
// slider), and the events a screen reader follows the app by: focus, checked, enabled, a name or a description
// that changed, children added and removed, the window activated and deactivated, an announcement (a toast).
// Not offered: Text, EditableText and Value -- the tree holds neither an editor's text nor a slider's number,
// as on the other systems (a slider's value is in its description) -- a filled Cache (its GetItems answers
// with no items, so clients ask object by object), and key events forwarded to the registry (an Orca before 46 on X11 needs them for its own commands inside the window).
//
// The main window's tree only: a Window element's window is not described yet.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_a11y.h"

namespace dil {
namespace desktop {
namespace lx {
namespace atspi {

// The window the tree is in, as the host knows it this frame.
struct WindowInfo
{
    std::string title;
    bool  active = false;        // it has the keyboard
    float width = 0, height = 0; // its content, in pixels
    // Where its content's top left corner is on the screen, when the window system says (X11 does, Wayland
    // does not), in the units a client is answered in.
    bool  has_origin = false;
    int   x = 0, y = 0;
    // Pixels per unit a client is answered in: 1 where the origin is known (X11 counts in pixels), the
    // window's scale otherwise (Wayland counts in logical pixels).
    float scale = 1.0f;
};

#if DIL_ACCESSIBILITY

// Once, as the host starts: finds the accessibility bus, connects and registers the application under
// `app_name`. False when there is none (a bare window manager, a container without one): one line in the
// log, and every call below then does nothing.
bool start(const char* app_name);

// The accessibility bus's socket for the loop's poll(), -1 for none, and how long until a call of ours
// times out (-1: none will).
int fd();
int next_timeout_ms();

// Answers what clients asked. True when a frame is wanted: the first client has just asked (the tree is
// published from the next frame on), or one asked the app to do something.
bool dispatch();

// Once a frame, after the screen is built. Cheap until something reads the tree (the desktop says a screen
// reader runs, or a client has asked); then it rebuilds the snapshot and sends the events.
void update(Item& root, const WindowInfo& window);

// The presses clients asked for since the last call, as the window's pixels, for the caller's input path.
std::vector<Vec2> take_taps();

// Whether anything reads the tree.
bool active();

// How many nodes the last snapshot held (tests, the log).
int node_count();

// AtspiRole for a DIL role (43 for a Button: ATSPI_ROLE_PUSH_BUTTON).
uint32_t atspi_role(AccessibleRole role);

#else

// No ACCESSIBILITY (dil/cmake/dil_a11y.cmake): the bridge is not compiled in and the host's calls fold away.
inline bool start(const char*) { return false; }
inline int  fd() { return -1; }
inline int  next_timeout_ms() { return -1; }
inline bool dispatch() { return false; }
inline void update(Item&, const WindowInfo&) {}
inline std::vector<Vec2> take_taps() { return {}; }
inline bool active() { return false; }
inline int  node_count() { return 0; }
inline uint32_t atspi_role(AccessibleRole) { return 0; }

#endif // DIL_ACCESSIBILITY

} // namespace atspi
} // namespace lx
} // namespace desktop
} // namespace dil
