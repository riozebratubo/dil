// NSAccessibility for a DIL window: what VoiceOver, Accessibility Inspector and
// any AXUIElement client see. A provider over dil::a11y -- the tree TalkBack reads on Android and UI Automation on
// Windows (dil_win32_uia.h) -- so an app that writes Accessible.* is reachable on all three.
//
// Cocoa asks on the main thread, which is the frame thread here, so the provider serves the last snapshot the host
// published (update()); an action (press, which VoiceOver's VO-Space is) is queued and performed by the next frame
// as a tap at the node's centre (take_taps()), as on Windows, so it takes the same path a click does.
//
// Roles (a mac_role beside role_name/android_class_name), labels, help (the description), enabled, focused, frames
// in screen coordinates; values for check boxes, radio buttons and switches (0/1). Q15: press for anything
// clickable; increment/decrement and slider values, an editor's text and the text-range parameters need values the
// tree does not hold yet (as on Windows) and are not offered.
#pragma once

#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_a11y.h"

namespace dil {
namespace desktop {
namespace mac {
namespace ax {

#if DIL_ACCESSIBILITY

// The view the tree is described under (an NSView*). Once, after it exists.
void attach(void* ns_view);

// Once a frame, after the screen is built. Cheap until a client has asked for the tree; then it rebuilds the
// snapshot and posts the notifications (layout changed, value changed, focus moved).
void update(Item& root);

// The presses clients asked for since the last call, as the view's pixels, for the caller's input path.
std::vector<Vec2> take_taps();

// Whether a client has ever asked.
bool active();

// How many nodes the last snapshot held (tests, the log).
int node_count();

// NSAccessibilityRole for a DIL role ("AXButton", "AXCheckBox", ...).
const char* mac_role(AccessibleRole role);

// For the view (DilView's accessibility methods): its children (an NSArray*), and the element at a screen point
// (id), or nil for the view itself.
void* children();
void* hit(double screen_x, double screen_y);
void* focused();

#else

// No ACCESSIBILITY (dil/cmake/dil_a11y.cmake): the bridge is not compiled in and
// the host's calls fold away; the view answers as one with nothing inside.
inline void attach(void*) {}
inline void update(Item&) {}
inline std::vector<Vec2> take_taps() { return {}; }
inline bool active() { return false; }
inline int node_count() { return 0; }
inline const char* mac_role(AccessibleRole) { return ""; }
inline void* children() { return nullptr; }
inline void* hit(double, double) { return nullptr; }
inline void* focused() { return nullptr; }

#endif // DIL_ACCESSIBILITY

} // namespace ax
} // namespace mac
} // namespace desktop
} // namespace dil
