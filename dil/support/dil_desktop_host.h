// DIL platform support: what the Linux and the Mac desktop layers share.
//
// The shapes a desktop window system's layer hands its host, so the code above the backend reads the same on
// Linux (dil/support/linux/dil_desktop_linux.h: Wayland and X11) and on the Mac
// (dil/support/macos/dil_desktop_cocoa.h): the pointer as the transitions a window saw, the window as the backend
// reports it, a window of its own for a `Window` element, and keys delivered through the host's filter. Moved
// out of the Linux layer's `lx::` namespace, which still names each of them (`lx::Window` is `host::Window`).
// Only the loop differs between the two: poll() on Linux, [NSApp run] on the Mac.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_input.h"

namespace dil {
namespace desktop {
namespace host {

//-----------------------------------------------------------------------------
// Pointer input
//-----------------------------------------------------------------------------

// What a window's pointer events said, held until the frame reads them: the button as the
// transitions seen, never as the level it happens to be at now (a click that starts and ends
// between two frames still has to become a press and a release). Same shape as
// win32::PointerInput; positions are in the window's buffer pixels.
struct PointerInput
{
    float x = 0.0f, y = 0.0f;
    bool  valid = false;
    float wheel_x = 0.0f, wheel_y = 0.0f;   // notches since the frame last read them

    struct Change
    {
        bool    down;
        float   x, y;
        uint8_t button = dil::kLeftButton;
        // The modifiers the window system said were held (as bits, logical: on
        // the Mac from_host() applied), handed to dil::input::set_held_modifiers()
        // before the press; -1 for none known.
        int     mods = -1;
    };
    std::vector<Change> changes;

    // The platform took the pointer -- a drag of ours going out (the third gaps round
    // H7): what is held ends as a cancel at the next feed, since its release
    // will not come.
    bool cancel = false;
};

// One mouse, one point: the first button down presses it, only that button's release lets it go;
// another pressed meanwhile is part of it. Then a hover if nothing is held, then the wheel.
// `held` is the button down and `at` where the pointer last was, both kept between calls.
void feed_pointer(PointerInput& in, uint8_t& held, dil::Vec2& at, bool& hovering, double t,
                  dil::input::Session* session = nullptr);

//-----------------------------------------------------------------------------
// Keys
//-----------------------------------------------------------------------------

// A key as the screen gets it: its number, the modifiers held (already the logical ones: on the Mac
// dil::keys::from_host() has made ⌘ ControlModifier), what it types, whether the keyboard is repeating it.
// Sent with dil::input::key(), after the host's filter -- which may take it (F11 is the host's own, full
// screen). Key_Back is sent with no text.
using KeyFilter = bool (*)(int key, int mods, bool down, bool repeat);   // true: taken
void     set_key_filter(KeyFilter f);
uint32_t deliver_key(int key, int mods, const char* text, bool down, bool repeat, double t,
                     dil::input::Session* session = nullptr);
// Whether the window whose frames run with `session` (null: the main window's) is blocked by a modal
// Window: a key pressed in it is not sent (one let go still is, so nothing stays held). Set by
// install_window_elements().
void set_session_blocked(bool (*fn)(const dil::input::Session* session));

// The mouse's side button ("button 4" on the Mac, BTN_SIDE on Linux): Key_Back down and up.
void     deliver_back_button(bool down, double t, dil::input::Session* session = nullptr);

//-----------------------------------------------------------------------------
// Windows
//-----------------------------------------------------------------------------

// The main window as the backend reports it. Written by the backend, read by the host.
struct Window
{
    int   fb_w = 0, fb_h = 0;    // the drawable in pixels
    float scale = 1.0f;          // pixels per logical px (Mac: per point): 1, 1.25, 2, ...
    int   logical_w = 0, logical_h = 0;
    bool  maximised = false, fullscreen = false;
    int   x = 0, y = 0;          // where the window is on the screen, in pixels, when the backend knows (X11, the Mac)
    bool  has_pos = false;
    bool  active = false;        // keyboard focus
    bool  suspended = false;     // minimised, or hidden behind another (xdg-shell 'suspended'; the Mac: hidden)
    bool  configured = false;    // the first configure has come: it may be drawn
    bool  close_requested = false;
    bool  resized = false;       // fb_w/fb_h/scale changed since the host last cleared this
    bool  wants_frame = false;   // the backend wants a frame (expose, a resize)
    bool  uncovered   = false;   // shown just now, uncovered, or (the Mac's GL) its surface remade: the next frame is drawn whole
    bool  remapped = false;      // a popup's, taken off screen and made again: drawn whether or not it changed
    bool  pointer_inside = false;
    bool  pointer_left = false;  // the pointer went out: tell DIL once
    int   cursor = 0;            // the pointer's shape over it (Dil.CursorShape), as its last frame found (Linux)
    // The input session its frames run with: null for the main window's, a window of its own for a Window
    // element's (keys arrive in the session of the window that has the keyboard).
    dil::input::Session* session = nullptr;
    PointerInput in;
    uint8_t      held = 0;
    dil::Vec2    at{};
    bool         hovering = false;
};

// A window of its own for a `Window` element (a second toplevel, parented to the main one). On Wayland it
// cannot be placed (the compositor does that) and is sized by the client; on X11 and the Mac it can be both.
struct ChildSpec
{
    std::string title;
    int  width = 640, height = 480;   // logical px
    bool placed = false;              // x, y say where it goes (X11 and the Mac)
    int  x = 0, y = 0;                // logical px, on the desktop
    bool frameless = false;           // Dil.FramelessWindowHint, a Popup or a ToolTip type
    bool tool      = false;           // a Dil.Tool window: no taskbar entry
    bool dialog    = false;           // Dil.Dialog: no minimise or maximise
    bool stay_on_top = false;
    // Whose transient it is (dil_windows.h): another Window's window, or null for the main window's; none
    // at all when `independent` (a taskbar entry of its own, not kept above anything).
    class Child* owner = nullptr;
    bool independent = false;
    // An AppBarWindow's (dil_window.h WindowState::AppBar): a bar the layer docks with Child::dock() -- on
    // the Mac a non-activating panel on every Space. takes_focus: its clicks make it the key window.
    bool appbar = false;
    bool appbar_takes_focus = false;
};

class Child
{
public:
    virtual ~Child() {}
    virtual Window& window() = 0;
    virtual bool    make_current() = 0;
    virtual bool    swap() = 0;
    virtual bool    can_draw() = 0;
    virtual void    set_title(const std::string& title) = 0;
    virtual void    resize(int logical_w, int logical_h) = 0;
    virtual void    move(int logical_x, int logical_y) {(void)logical_x; (void)logical_y;}   // X11 and the Mac
    virtual void    show() = 0;
    virtual void    set_fullscreen(bool on) = 0;
    virtual void    set_maximised(bool on) = 0;
    virtual void    minimise() = 0;
    virtual void    raise() = 0;
    // A Window's minimumWidth/Height and maximumWidth/Height, in logical px
    // (0: no limit). A window already outside them is resized into them, as
    // the main window's set_size_limits() does; the user's drags stop there.
    virtual void    set_size_limits(int min_w, int min_h, int max_w, int max_h)
    {
        (void)min_w; (void)min_h; (void)max_w; (void)max_h;
    }
    // An AppBarWindow's dock (dil_window.h WindowState::AppBar): along `edge` (Windows' ABE_* numbers, 4
    // Floating) of the screen named `screen` ("": its own), `thickness` logical px across it; hidden while a
    // full-screen app is in front there when `hide_for_full`. Says where it went, logical px on the desktop,
    // and whether a full-screen app is up. False: the layer cannot dock (Floating, or no support), and the
    // window is placed as any other.
    virtual bool    dock(int edge, int thickness, bool hide_for_full, const std::string& screen, int& x, int& y,
                         int& w, int& h, bool& full_app)
    {
        (void)edge; (void)thickness; (void)hide_for_full; (void)screen; (void)x; (void)y; (void)w; (void)h;
        (void)full_app;
        return false;
    }
    // Something dock() depends on changed since it ran (the screens, the Space, the app in front): the
    // layer docks the bar again.
    virtual bool    dock_stale() { return false; }
    // The window system's own window (an NSWindow* on the Mac), for
    // dil::windows::before_first_show(); null where there is none to give.
    virtual void*   native_handle() { return nullptr; }
};

// The monotonic clock in seconds, as the host's frames use.
double now_seconds();

} // namespace host
} // namespace desktop
} // namespace dil
