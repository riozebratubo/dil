// DIL - the app's windows in one place: every Window element there is, what each one is doing, and what
// may be asked of it, for C++ and for a .dil (controls/common/windows.dil's `Windows` global).
//
// dil_window.h keeps each window's state; this is what looks across them:
//
//   - the list: every Window built and not yet destroyed, shown or hidden, in the order they were built
//     -- those written in a .dil, those a statement created (`DocWindow.create(box, { ... })`) and those
//     of a Repeater's or an Instantiator's delegate alike;
//   - focus: which window has the keyboard, as the desktop host reports it;
//   - ownership and modality: whose transient each one is, and which windows a modal one blocks -- the
//     one rule every desktop host applies;
//   - requests: show, hide, close (asking onClosing), raise, activate, minimise, maximise, from anywhere;
//   - remembering: a Window with `rememberAs` is put back where it was left, run after run.
//
// A Window is named by its value, as a `property Window w` holds it: the root item of its control. A
// null one is the app's own window. Everything here runs on the UI thread, inside a frame or between two.
// The code is in dil_window.cpp, next to the state it reads.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

namespace dil {

class Item;
struct WindowState;

namespace windows {

//-----------------------------------------------------------------------------
// Changes
//-----------------------------------------------------------------------------

// Moved by every change to any window: one built, shown, hidden, destroyed, moved, sized, renamed,
// (de)activated. A binding that reads the lists below depends on it.
uint32_t revision();
// Called after each change with revision(), inside a frame or between two: what `Windows.revision`
// follows. One listener; a later call replaces it.
void set_listener(void (*fn)(uint32_t revision));
// A change dil_window.cpp made, or a host: moves revision() and tells the listener.
void touch();

//-----------------------------------------------------------------------------
// The list
//-----------------------------------------------------------------------------

std::vector<Item*> all();     // every Window built, shown or hidden
std::vector<Item*> shown();   // ...those up now
int                count();   // shown().size()

// The state of the Window `window` names, or null when it names none (the app's own window included).
WindowState* state_of(const Item* window);
// The Window value of `w`: its root, or null for the app's own.
Item* item_of(const WindowState* w);

// The first Window built whose title is `title`, shown or not; null when none is.
Item* find(const std::string& title);

//-----------------------------------------------------------------------------
// Focus
//-----------------------------------------------------------------------------

// The host: `w` has the keyboard now -- &main_window() for the app's own -- or, null, the app lost it.
void activated(const WindowState* w);
// The window that has the keyboard: null for the app's own, and when the app has not got it.
Item* active();
// Whether one of the app's windows has the keyboard at all.
bool app_active();
// The Windows in the order they last had the keyboard, the latest first: what
// tells which was used last when none has it now (the app is behind another,
// or the one that had it has just been closed -- a closed Window stays in the
// order for as long as it is built). One that never had the keyboard is not
// among them, nor is the app's own window. For a program whose windows are all
// Window elements and which brings the one used last back in front.
std::vector<Item*> by_use();

//-----------------------------------------------------------------------------
// Ownership and modality
//-----------------------------------------------------------------------------

// Who `w` belongs to: `owner` a Window, null for the app's own window; `independent` none at all. A
// window cannot belong to itself or to one that belongs to it: such an owner is taken as the app's.
void set_owner(WindowState& w, WindowState* owner, bool independent);

// The Window `window` belongs to: null for the app's own window and for an independent one.
Item* owner(const Item* window);
bool  independent(const Item* window);

// A Window is being shown (its control's dil_open(), before the host opens it): stamped as the newest.
void opened(WindowState& w);

// What a modal Window blocks while it is up: a WindowModal one every window of its own
// hierarchy -- those under the same top window, the app's own (&main_window()) or an independent one --
// but itself and those that belong to it; an ApplicationModal one every other window of the app but those
// that belong to it. Empty for one that is not modal or not up.
std::vector<WindowState*> blocked_by(const WindowState& modal);
// Whether a modal Window that is up blocks `w` (&main_window() for the app's own). The newest modal one
// answers first: `w` being that one, or belonging to it, is not blocked by any shown before it.
bool blocked(const WindowState& w);
// ...and which one does: the modal Window that blocks `w`, or null (blockingWindow).
WindowState* blocker(const WindowState& w);

//-----------------------------------------------------------------------------
// Requests
//-----------------------------------------------------------------------------

// What a Window's control is asked to do in a handler of its own: show() and its kin (a visibility),
// hide() without asking, close() asking its onClosing first.
enum Ask : int
{
    kShow           = 1 << 0,
    kShowMaximized  = 1 << 1,
    kShowMinimized  = 1 << 2,
    kShowFullScreen = 1 << 3,
    kHide           = 1 << 4,
    kClose          = 1 << 5,
};
// Asks the Window `window` names; false when it names none. Done in the next frame, not now.
bool ask(const Item* window, int what);

// Now, through the host: to the front, the keyboard, the back. Only a window that is up moves.
void raise(const Item* window);
void activate(const Item* window);
void lower(const Item* window);

// Every Window up: closed (each asked first, as its close button asks) or hidden.
void close_all();
void hide_all();

// Every Window up and not maximised, minimised or full screen, stepped `step` dp right and down from
// where the first of them is, in the order they were built, and raised in that order.
void cascade(int step);

//-----------------------------------------------------------------------------
// Remembering
//-----------------------------------------------------------------------------

// Where a Window with `remember` set was left: put back into `w` (x, y, width, height and a maximised
// visibility, dp) the first time it is shown in a run, from the settings file `persist property` uses.
// True when something was there.
bool restore(WindowState& w);
// ...and kept: written when it goes down, and for every one up as the app quits (save_all(), which a
// desktop host calls where it saves its own window's place).
void save(const WindowState& w);
void save_all();

//-----------------------------------------------------------------------------
// Holding a new window's first showing
//-----------------------------------------------------------------------------

// A window not shown yet waits to be shown -- its first frame is not drawn -- until its hold is
// released or has lasted `max_ms`: an app whose new window would show empty for a frame (a file
// explorer's list before its folder's first read) holds it until that comes. A hold is the next new
// window's: the first not-shown window a host asks about takes it (first_show_held_ms), and other
// new windows meanwhile show as always (every one waited for any hold). Windows already up draw as
// always. The token goes to release_first_show(); 0 when max_ms <= 0 (nothing held).
int  hold_first_show(int max_ms);
void release_first_show(int token);   // a frame follows; an unknown or ended token is nothing
// For a host, about a window not shown yet (`window`: the host's own pointer for it): ms until its
// hold ends (a frame is due then), 0 when it has none -- it takes a hold no window has yet.
int  first_show_held_ms(const void* window);

//-----------------------------------------------------------------------------
// Placing a new window before it first shows
//-----------------------------------------------------------------------------

// Called once for each Window just before its window first shows -- its first frame drawn, so its
// size is known -- with the host's native window: an NSWindow* on the Mac, null where the host gives
// none. The app moves it into place there, so it never shows anywhere else first (a menu window put
// by its bar showed centred for a frame, then jumped: 2026-12-02). One placer; a later call replaces
// it. Hosts built on dil_desktop_windows.cpp (the Mac, Linux) call before_first_show().
void set_before_first_show(void (*fn)(WindowState& w, void* native));
void before_first_show(WindowState& w, void* native);

// Called once as the app is about to end by the system's word and not by its own (the Mac's Quit, a
// logout: the process ends there without the app's run() coming back) -- after every Window agreed to
// close. What the app would do after run(): its last saves, its workers told to stop. One hook; a
// later call replaces it. The Mac's host calls before_quit().
void set_before_quit(void (*fn)());
void before_quit();

} // namespace windows
} // namespace dil
