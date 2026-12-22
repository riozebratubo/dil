// UIAccessibility for DIL's view: what VoiceOver, Switch Control and the
// Accessibility Inspector see. A provider over dil::a11y -- the tree TalkBack reads on Android, UI Automation on
// Windows (dil_win32_uia.h) and NSAccessibility on the Mac (dil_a11y_cocoa.h) -- so an app that writes Accessible.*
// is reachable on all four.
//
// UIKit asks on the main thread, which is the frame thread here, so the provider serves the last snapshot the host
// published (update()); an action (activate, which a double tap under VoiceOver is) is queued and performed by the
// next frame as a tap at the node's centre (take_taps()), as on the Mac and Windows, so it takes the same path a
// touch does.
//
// The view is an accessibility container of one UIAccessibilityElement per node (flat, in tree order): roles become
// traits, labels, hints (the description), values for check boxes, radio buttons and switches, frames in screen
// coordinates, the two-finger Z (escape) is Back, the three-finger scroll is the wheel, and the layout-changed and
// focus notifications are posted as the tree changes. Slider and editor values are not in the tree yet (as on the
// Mac and Windows) and are not offered.
#pragma once

#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_a11y.h"

namespace dil {
namespace desktop {
namespace ios {
namespace a11y {

#if DIL_ACCESSIBILITY

// The view the tree is described under (a UIView*). Once, after it exists.
void attach(void* ui_view);

// Once a frame, after the screen is built. Cheap until VoiceOver or an inspector has asked for the tree; then it
// rebuilds the snapshot and posts the notifications.
void update(Item& root);

// The presses clients asked for since the last call, as the view's pixels, for the caller's input path.
std::vector<Vec2> take_taps();

bool active();
int  node_count();

// For the view (DilView's accessibility methods): its elements (an NSArray*), and the two gestures.
void* elements();
bool  escape();                  // the two-finger Z: Back
bool  scroll(int direction);     // UIAccessibilityScrollDirection

// UIAccessibilityTraits for a DIL role.
unsigned long traits_of(AccessibleRole role);

#else

// No ACCESSIBILITY (dil/cmake/dil_a11y.cmake): the bridge is not compiled in and
// the host's calls fold away; the view answers as one with nothing inside.
inline void attach(void*) {}
inline void update(Item&) {}
inline std::vector<Vec2> take_taps() { return {}; }
inline bool active() { return false; }
inline int  node_count() { return 0; }
inline void* elements() { return nullptr; }
inline bool  escape() { return false; }
inline bool  scroll(int) { return false; }
inline unsigned long traits_of(AccessibleRole) { return 0; }

#endif // DIL_ACCESSIBILITY

} // namespace a11y
} // namespace ios
} // namespace desktop
} // namespace dil
