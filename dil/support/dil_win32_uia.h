// UI Automation for a DIL window: what Narrator, Inspect and
// any UIA client see. A provider over dil::a11y -- the same tree TalkBack reads on
// Android -- so an app that writes Accessible.* is reachable on both.
//
// UIA calls a provider from threads of its own; DIL's tree belongs to the frame
// thread. So the provider serves from a snapshot the frame thread publishes after
// each build (update()), and an action a client asks for (Invoke, Toggle) is
// queued for the frame thread to perform as a tap at the node's centre
// (take_taps()). Nothing here touches an Item off its thread.
//
// Patterns (Q9, as far as the tree carries data): Invoke for anything clickable,
// Toggle for check boxes and switches, SelectionItem for radio buttons. Value,
// RangeValue, Scroll and ExpandCollapse need values the tree does not hold yet
// (an editor's text, a slider's number) and are not offered; Text is deferred.
#pragma once

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <vector>

#include "dil/runtime/dil.h"

namespace dil {
namespace desktop {
namespace win32 {
namespace uia {

#if DIL_ACCESSIBILITY

// A window UIA describes: the main one, and each Window element's own.
// Call once, after it exists; again to retitle it.
void attach(HWND hwnd, const wchar_t* title);

// The window is going: lets go of the providers UIA holds.
void detach(HWND hwnd);

// WM_GETOBJECT: the provider for UiaRootObjectId, or `handled` false for any other
// object (the caller then falls through to DefWindowProc).
LRESULT on_getobject(HWND hwnd, WPARAM wp, LPARAM lp, bool& handled);

// Once a frame, on the frame thread, after the window's tree is built: `root`
// is what `hwnd` shows (null: the main window). Cheap until a client has asked
// for that window's tree, and then it rebuilds the snapshot, publishes it when
// it changed, and raises the events (structure, focus, toggle).
void update(Item& root, HWND hwnd = nullptr);

// The taps clients asked for since the last call, as `hwnd`'s client-area
// pixels (null: the main window's), to be pressed and released by the
// caller's input path.
std::vector<Vec2> take_taps(HWND hwnd = nullptr);

// Whether any client has ever asked: the host draws a frame when a tap arrives.
bool active();

// How many nodes `hwnd`'s last snapshot held (null: the main window's).
int node_count(HWND hwnd = nullptr);

#else

// No ACCESSIBILITY (dil/cmake/dil_a11y.cmake): the provider is not compiled in,
// and the hosts' calls fold away to nothing. WM_GETOBJECT goes on to
// DefWindowProc, as for any window with no provider.
inline void attach(HWND, const wchar_t*) {}
inline void detach(HWND) {}
inline LRESULT on_getobject(HWND, WPARAM, LPARAM, bool& handled) { handled = false; return 0; }
inline void update(Item&, HWND = nullptr) {}
inline std::vector<Vec2> take_taps(HWND = nullptr) { return {}; }
inline bool active() { return false; }
inline int node_count(HWND = nullptr) { return 0; }

#endif // DIL_ACCESSIBILITY

} // namespace uia
} // namespace win32
} // namespace desktop
} // namespace dil

#endif // _WIN32
