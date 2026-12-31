// DIL platform support: the win32 window and its input.
//
// What every DIL host on Windows shares -- the preview and the shipping host
// (dil/app/dil_app_win32.cpp) -- so there is one win32 code path: creating a window, an OpenGL context on it, turning a Windows
// message into what dil::input wants (pointer, wheel, keys), mapping the
// window's state onto the app's lifecycle, and a `Window` element as a window
// of its own.
//
// Built into dil_support for every host that is not Android; on a non-Windows
// desktop build this file simply is not compiled in.
#pragma once

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdint.h>

#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_window.h"

namespace dil {
namespace desktop {
namespace win32 {

//-----------------------------------------------------------------------------
// The window
//-----------------------------------------------------------------------------

// Registers `class_name` once and creates a window titled `title`, sized so
// its client area is client_w x client_h, near the corner of the work area.
// Null on failure, with why already printed.
HWND create_window(const wchar_t* class_name, const wchar_t* title,
                    int client_w, int client_h, WNDPROC wnd_proc);

// An OpenGL context on the window's device context, made current on this
// thread. False on failure, with why already printed.
bool create_gl(HWND hwnd, HDC& dc, HGLRC& rc);

// Gives a window's DC the pixel format create_gl() gave the main window's, so
// the one context can draw into it too (a `Window` element's window).
bool set_gl_pixel_format(HDC dc);

// The reverse of both of the above, in the right order.
void destroy_window(HWND hwnd, const wchar_t* class_name, HDC dc, HGLRC rc);

// Real pixels, whatever the monitor's scaling is: a preview window and a
// screenshot both come out the size they were asked for. Call once, before
// creating the window.
void enable_dpi_awareness();

// The monitor's dots per inch for a window (96 at 100 % scaling), or for the
// primary monitor when there is no window yet. Per-monitor: it changes when the
// window is dragged to another one (WM_DPICHANGED).
int dpi_for_window(HWND hwnd);

// UTF-8 <-> UTF-16, for the titles and paths every win32 call wants wide.
std::wstring widen(const std::string& s);
std::string  narrow(const wchar_t* w, int len = -1);

//-----------------------------------------------------------------------------
// Pointer input
//-----------------------------------------------------------------------------

// What a window's pointer messages said, held until the frame reads it. The
// button is kept as the transitions the window saw, never as the level it
// happens to be at now: a click is an event, and one that starts and ends
// between two frames still has to become a press and a release.
struct PointerInput
{
    float x = 0.0f, y = 0.0f;
    bool  valid         = false;
    bool  left_down     = false;   // the level, for a drag
    bool  right_clicked = false;   // true for exactly the frame after the down
    float wheel_x = 0.0f, wheel_y = 0.0f;   // notches since the frame last read them
    int   wheel_mods = -1;                  // the keys the last wheel message said were held; -1 none

    // Whether the right and middle buttons go into `changes` as well, each
    // as the button it is (dil_input.h's kRightButton, kMiddleButton). A host
    // that reads `changes` as the left button alone leaves this off.
    bool  all_buttons = false;

    struct Change
    {
        bool    down;
        float   x, y;
        uint8_t button = 1;   // dil::kLeftButton
        // The modifiers the message said were held (as bits), handed to
        // dil::input::set_held_modifiers() before the press; -1 for none known.
        int     mods = -1;
    };
    std::vector<Change> changes;

    // Called for every left-button transition, for a host that logs its input.
    void (*on_button)(bool down, float x, float y) = nullptr;
};

// The message, if it is a pointer one: updates `in` and returns true (the
// handler's result is 0). Captures the mouse while the left button is down.
bool pointer_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, PointerInput& in);

// Touch and pen: the WM_POINTER family. A touch contact
// or a pen becomes a DIL pointer of its own -- pinch, MultiPointTouchArea and
// fling work on them -- with the pen's pressure, and a hovering pen a hover. The
// mouse is left to the legacy messages pointer_message() reads. True when `msg`
// was a touch or pen message (and then the window procedure returns 0, which
// also keeps Windows from making mouse messages of it). `log` is called with a
// line for each event if given, for --log-input.
bool touch_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, double t, void (*log)(const char* line) = nullptr,
                   dil::input::Session* session = nullptr);

// Lets go of every contact still down (the window lost focus mid-gesture).
void touch_reset(double t, dil::input::Session* session = nullptr);

// The pointer as the transitions a window saw, into `session`: a press, a
// move, a release, each in order and each with its button, then a hover if
// nothing is held, then the wheel. `held` is the buttons down (as bits) and
// `at` where the pointer last was, both kept between calls. Once a frame,
// before that frame routes.
void feed_pointer(PointerInput& in, uint8_t& held, dil::Vec2& at, bool& hovering, double t,
                  dil::input::Session* session = nullptr);

//-----------------------------------------------------------------------------
// The input method (IMM32, Q5)
//-----------------------------------------------------------------------------
//
// An editor with active focus takes composition: its pre-edit text is shown
// inline (TextInput::set_preedit), the committed result is typed into it
// (TextInput::commit), and the candidate window opens beside its caret. With no
// editor focused the window has no input method context at all, so a screen that
// takes no typing never sees one. TSF is deferred.

// Makes `hwnd` the window that composes, and installs the hooks in dil_desktop.
// With windows of Window elements up, the one composing is the one the
// focused editor's keys arrive in, found through set_ime_window().
void ime_install(HWND hwnd);

// Which window composes for an editor, and where the caret it reports (in
// the pixels of the window it is drawn in) is in that window's: the host
// that shows windows of its own answers. Without one, ime_install()'s window,
// with no offset.
void set_ime_window(HWND (*window_for)(const dil::Item* editor, POINT& offset));

// The IME messages. True, with the result in `result`, when handled.
bool ime_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT& result);

//-----------------------------------------------------------------------------
// Keys
//-----------------------------------------------------------------------------

// DIL's number for a Windows virtual key (dil_keycodes.h), or 0 for one DIL
// has no name for. `keypad` is set for the number pad's keys, which is also
// how one tells Enter from the keypad's own Enter.
int key_from_vk(WPARAM vk, bool extended, bool shift, bool& keypad);

// What a down key types: the character TranslateMessage has already queued
// behind this key's WM_KEYDOWN/WM_SYSKEYDOWN, with the layout and any dead
// key before it applied, as UTF-8. Empty if nothing is queued -- a dead key
// itself queues WM_DEADCHAR, and types nothing. `text` must hold at least 8
// bytes; a queued WM_CHAR/WM_SYSCHAR is left for whoever else peeks it too.
void queued_char(HWND hwnd, char text[8]);

struct KeyOptions
{
    // F5 and F12 are the preview's own (reload, screenshot) and never reach the
    // screen.
    bool skip_f5_f12 = false;

    // Back the way Android's Back key is: Alt+Left
    // goes to the screen as Key_Back. (Escape reaches it as Key_Escape, which
    // DIL routes the same way; the mouse's X1 button is pointer_message()'s.)
    bool back_keys = false;
};

// A WM_KEYDOWN/WM_SYSKEYDOWN/WM_KEYUP/WM_SYSKEYUP, for the screen, as a phone's
// hardware keyboard would send it: its number, the modifiers held, what it
// types, and whether the keyboard is repeating it. Returns dil::input::key()'s
// serial, or 0 when nothing was sent (a key DIL has no name for). `key_out`, if
// given, gets the key sent.
uint32_t key_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, double t,
                     const KeyOptions& options = KeyOptions{}, int* key_out = nullptr,
                     dil::input::Session* session = nullptr);

// A WM_CHAR that no key-down typed: text sent with SendInput's
// KEYEVENTF_UNICODE (VK_PACKET -- a password manager's auto-type, an on-screen
// keyboard, AutoHotkey), an Alt+Numpad code (its character comes after Alt is
// let go), a key DIL has no name for, the second character a dead key leaves,
// and characters outside the BMP (a surrogate pair, in two messages). Sent to
// the screen as a key with no name (0) that types it. A WM_CHAR the key-down
// before it already typed is swallowed. True when `msg` was a WM_CHAR.
bool char_message(UINT msg, WPARAM wp, double t, dil::input::Session* session = nullptr);

// The Back gesture that is not a key: the mouse's X1 button (WM_XBUTTONDOWN).
// Sends Key_Back down and up. True when `msg` was such a message.
bool back_button_message(UINT msg, WPARAM wp, double t, dil::input::Session* session = nullptr);

//-----------------------------------------------------------------------------
// Lifecycle
//-----------------------------------------------------------------------------

// The window's state as the app's (Dil.application.state on a desktop):
// focused is active, another window in front inactive, minimised suspended --
// and leaving active flushes the settings store (dil::desktop::set_lifecycle).
// Call from WM_SIZE and WM_ACTIVATE.
void size_lifecycle(HWND hwnd, WPARAM size_type);
void activate_lifecycle(WPARAM activate);

// WM_ACTIVATE on any of the app's windows: the app stays active while
// activation only moves between its own windows (the main one, a Window's),
// as the application state does.
void activate_lifecycle(WPARAM activate, LPARAM other);

// Whether `hwnd` is one of this process's windows.
bool own_window(HWND hwnd);

// The pointer's shape over a window's client area: what its frame's hover pass
// found (dil::input::cursor_shape(), cursorShape; Dil.CursorShape's
// numbers). Told after each of the window's frames; shown at once when the
// pointer is over that window, and again on each WM_SETCURSOR.
void show_cursor(HWND hwnd, int dil_shape);
// WM_SETCURSOR, from a window procedure: true when it set the shape (the
// pointer is over the client area and the window's shape is not the arrow).
bool cursor_message(HWND hwnd, LPARAM lp);
// A window going away forgets its shape.
void forget_cursor(HWND hwnd);

//-----------------------------------------------------------------------------
// Windows of their own: `Window` elements and popups
//-----------------------------------------------------------------------------
//
// The device is a phone, but what a Window shows is a second window, and a
// desktop shows that as one: its own title, its own size (at its monitor's
// scale), its own close button, keys and pointer. It is owned by the host's
// window, as a transient window is by its parent: it stays above it, has no
// taskbar button, and goes when it goes. Its flags pick its frame (Dil.Dialog,
// Dil.Tool, FramelessWindowHint, WindowStaysOnTopHint), its modality disables
// the windows it blocks, and x, y, width, height and visibility go both ways.
//
// A popup -- a Menu, a ComboBox's list, a ToolTip, a Dialog -- may be shown in
// a borderless window of its own too (dil_popup.h's PopupHost), so it can reach
// past the edges of the window it was opened from. It never takes activation:
// its keys arrive in that window.
//
// Each is drawn in a frame of its own, with an input::Session of its own that
// its layer answers, so the main frame neither draws it nor lets its presses
// through.

struct NativeWin
{
    enum class Kind : uint8_t { Window, Popup };
    Kind                 kind    = Kind::Window;
    dil::WindowState*    w       = nullptr;   // a Window's
    dil::Popup*          popup   = nullptr;   // a popup's
    HWND                 hwnd    = nullptr;
    HDC                  dc      = nullptr;
    dil::input::Session* session = nullptr;
    int                  fb_w = 0, fb_h = 0;
    int                  dpi = 96;
    PointerInput         in;
    uint8_t              held = 0;            // buttons its frames pressed and have not released
    dil::Vec2            at{};
    bool                 tracking = false;    // TrackMouseEvent is armed
    bool                 hovering = false;
    bool                 left     = false;    // WM_MOUSELEAVE came, for its next frame
    bool                 left_fed = false;    // ...and this frame told it: the host draws one more
    void*                backend = nullptr;   // the graphics backend's, if it keeps any

    // What its frames route: nothing of the screen's tree is in this window,
    // its presses go to the layer it was made for. One per window, so each
    // window's held points are its own.
    dil::ItemContainer   root;

    bool     shown = false;       // put on screen, after its first frame
    bool     stale = true;        // must be presented: new, resized, uncovered
    uint64_t drawn = 0;           // the last presented frame, hashed
    float    declared_w = 0.0f;   // a Window's own width and height as written, dp,
    float    declared_h = 0.0f;   //   last seen: a .dil writing them resizes it
    float    reported_scale = 0.0f;   // px per dp when its place was last told to the .dil (report())
    bool     full = false;        // a Window shown full screen
    bool     sizing = false;      // its border or title bar is being dragged (Windows' modal loop)
    bool     menu_loop = false;   // its system menu is up (another loop of Windows')
    WINDOWPLACEMENT placement{};  //   and where it goes back to
    std::vector<HWND> disabled;   // what its modality disabled, to enable again
    uint32_t pending = 0;         // what a .dil asked of a Window, done before its next frame
    bool     dead    = false;     // a popup's that closed: let go by reap_native_windows()

    // An AppBarWindow's dock: registered with the shell
    // (ABM_NEW), and the strip last given to it, so a dock that changes
    // nothing sends nothing (the ABN_POSCHANGED loop an app met).
    bool     ab_registered = false;
    DWORD    ab_shell_pid  = 0;       // the Explorer it registered with (Shell_TrayWnd's process)
    bool     ab_applied    = false;
    bool     ab_hidden     = false;   // hidden for a full-screen app on its monitor
    bool     ab_shell_full = false;   // the shell's ABN_FULLSCREENAPP said one is (checked, not trusted)
    HWND     ab_full_hwnd  = nullptr; // the full-screen window the bar stands aside for (appbar_apply_full)
    int      ab_edge       = -1;
    RECT     ab_strip{};
    HMONITOR ab_monitor    = nullptr;
    float    ab_scale      = 0.0f;    // px per dp when last docked: at another it docks again (prepare_window)
    bool     ab_reserved   = false;   // ...and its strip is the shell's (ABM_SETPOS); an auto-hide bar's is not

    // A see-through AppBarWindow: its window was made for a surface whose
    // alpha the desktop shows through, and the backdrop last given to it
    // (WindowState::AppBar::backdrop; -1 none given yet).
    bool     see_through   = false;
    int      ab_backdrop   = -1;

    // An auto-hide AppBarWindow (WindowState::AppBar::auto_hide): how much of
    // it is in sight (0 its strip, 1 all of it), where that is sliding to, and
    // its window's timer for the wait before it goes. The slide is stepped by
    // its frames (feed_native_window), so each step's region and picture are
    // shown together, at the display's rate.
    bool     ah_on         = false;
    bool     ah_clipped    = false;   // its window has a region (less than all of it is there)
    float    ah_part       = 1.0f;
    float    ah_from       = 1.0f;
    float    ah_to         = 1.0f;
    double   ah_t0         = 0.0;     // when the slide began
    bool     ah_waiting    = false;   // the wait before it goes is running
    bool     ah_sliding    = false;
    bool     ah_drag       = false;   // a drag from another program is over it
};

// AppBarWindow: whether docking a bar also sets its monitor's work area to
// "the monitor less the bar's strip" (silently, SPI_SETWORKAREA without a
// broadcast) and fits maximised and snapped windows to it. Off by default; a
// taskbar replacement that hides Windows' own turns it on, since Windows 11's
// taskbar keeps its strip reserved even hidden (an app's AppBar.cpp).
void set_appbar_work_area_fix(bool on);
// A new shell (Explorer started again): every docked bar registered with it
// now, not when its TaskbarCreated comes (over a second later, after it has
// already worked the work area out without them). A bar already registered
// with that Explorer is left as it is.
void redock_appbars_with_new_shell();

// What the graphics backend does about one of these windows coming and going.
struct WindowBackend
{
    void (*created)(NativeWin& nw);   // hwnd/dc are new: set the pixel format, make a swap chain
    void (*closing)(NativeWin& nw);   // about to be destroyed
    void (*resized)(NativeWin& nw);   // fb_w/fb_h changed
    void (*dirty)() = nullptr;        // a message changed something: a frame is due
    double (*now)() = nullptr;        // the host's clock, seconds, for what a message feeds
    DWORD popup_ex_style = 0;         // more extended style for a popup's window: what its see-through surface needs
    // A Window's border or title bar being dragged: Windows runs a loop of its
    // own until it is let go, so the host's frame loop stops. This draws a
    // frame from inside it -- `resized` from its WM_SIZE (with the frames a
    // resize needs to settle), otherwise from a timer that loop dispatches,
    // when one is due. Null: such a window shows black where it grew until the
    // drag ends.
    void (*modal_frame)(bool resized) = nullptr;
};

// The caption of every Window element's window in the dark variant or the light one -- the app's own
// window is the host's -- and of each one made after. Called by the app, it is the app's from then
// on: the system's light or dark no longer changes it (follow_system_titles_dark).
void set_window_titles_dark(bool dark);
// The host's, as the system goes light or dark: applied only while the app has not set the
// variant itself (set_window_titles_dark).
void follow_system_titles_dark(bool dark);

// Registers the WindowHost with the runtime -- and the PopupHost when `popups`
// is set -- for windows owned by `owner`, the host's own. `log_name`
// prefixes the lines it prints ("dil-preview"); null prints nothing.
void install_window_elements(const wchar_t* class_name, const char* log_name, const WindowBackend& backend,
                             HWND owner = nullptr, bool popups = false);

// Every one there is, in the order they were made -- an opener before what it
// opened. Walk it by index: a frame may open one, which adds to it; one that
// closes is marked `dead` and stays until reap_native_windows().
const std::vector<NativeWin*>& native_windows();

// After the frames that walk native_windows(): the popups' that closed during
// them are let go.
void reap_native_windows();

// The scale its frames are built at: the host's own (dil::desktop::scale()),
// for a Window at its own monitor's DPI; for a popup, that of the window it
// was opened from.
float native_scale(const NativeWin& nw);

// Before its frame: a popup's window made or moved to where its layer says,
// a Window resized when its .dil wrote its width or height. Its opener's frame
// has run by now, which is where a popup is placed.
void prepare_native_window(NativeWin& nw);
// After a window's frame: whether that frame changed the size its .dil
// declares (a width bound to something that changed while it was hidden,
// worked out only now). prepare_native_window applies it before the next
// frame, so the host asks for one.
bool native_window_size_pending(const NativeWin& nw);

// Turns what the window's messages said into input on its own session, at time
// `t`. Once per frame, before that window's frame is built.
void feed_native_window(NativeWin& nw, double t);

// After its frame is built: whether it has to be presented at all -- a frame
// whose draw list is the one last presented, into a window nothing has
// uncovered or resized, need not be. `dl` is the frame's.
bool native_window_changed(NativeWin& nw, const dil::DrawList& dl);
// Its frame was drawn and could not be shown (a lost device): drawn again by
// the next, whatever it comes out as.
void native_window_not_presented(NativeWin& nw);

// Whether one of these windows needs frames although the host's own window is
// minimised: an independent Window (owned by nothing, so it stays up), or one
// asked for and not shown yet. The host goes on building its frames then --
// what a Window shows is worked out in the screen's build -- and draws only
// the windows; before, such a window stood still until the app's was back.
bool native_windows_need_frames();

// Frames inside Windows' own loops. A border or a title bar dragged, a press
// held on a title bar's button, the system menu: Windows runs a loop of its
// own then and the host's stops. A timer that loop dispatches keeps the frames
// coming; while one is on, the system's timer tick is the fine one (1 ms), or
// "every 10 ms" came every 15.6 and a drag was drawn at 64 frames a second.
// start() is safe to repeat; stop() without a start() does nothing.
void modal_frames_start(HWND hwnd, UINT_PTR timer_id);
void modal_frames_stop(HWND hwnd, UINT_PTR timer_id);
// A press on a window's frame starts the timer before anyone knows whether a
// loop follows: once no mouse button is held and no loop is known to run, the
// timer's handler stops it. This is the first half.
bool mouse_buttons_up();

// After it was presented: a new one goes on screen now, never blank.
void native_window_presented(NativeWin& nw);

// The host's window lost the foreground, moved, or was pressed outside its
// client area: popups in windows of their own that a press elsewhere closes,
// close.
void dismiss_popup_windows();
// Whether every popup up was opened from an AppBarWindow (or from a popup of
// one) -- none at all counts too.
bool only_bar_popups();

// DIL_TRACE_LEAVE=1: the pointer leaving a window of its own, told to
// OutputDebugString with a millisecond clock -- the message, the frame that
// hands it on, the window presented after (a hover that cleared late, PLAN
// an app D9). Off, a test of one bool.
bool trace_leave_on();
void trace_leave(const char* fmt, ...);
// DIL_TRACE_APPBAR=1: docked bars' dealings with the shell, the same way.
bool trace_appbar_on();
void trace_appbar(const char* fmt, ...);

// The screens there are: install_window_elements() reports
// them and which one each window is on. The host calls this when one of its
// windows moved or changed DPI, and with `displays_changed` when the monitors
// did (WM_DISPLAYCHANGE): Screen.* reads afresh where a window changed screen.
void screens_check(bool displays_changed = false);

// A drag of ours going out through OLE's loop, which takes
// the pointer: what each Window element's window held ends as a cancel, since
// its release will never come.
void release_window_pointers();

//-----------------------------------------------------------------------------
// Taskbar buttons (dil::taskbar_progress)
//-----------------------------------------------------------------------------

// The window a Window's state is shown in: the host's own for the app's
// (&dil::main_window(), or null); null for a Window that is not up.
HWND hwnd_for_window(const dil::WindowState* w);
// ...and back: &dil::main_window() for the host's own, a Window's state for
// its window, null for anything else (a popup's).
const dil::WindowState* window_for_hwnd(HWND h);

// "TaskbarButtonCreated", which the shell sends a window when it makes its
// button: on its first showing, after a hide, and when Explorer restarts. A
// window procedure hands every message here; true when it was that one, after
// the hook (set_taskbar_button_hook) has run.
bool taskbar_button_message(HWND hwnd, UINT msg);
// One hook; a later call replaces it. Null for none.
void set_taskbar_button_hook(void (*fn)(HWND hwnd));
// The message's number, registered once (0 if it could not be).
UINT taskbar_button_created_id();

} // namespace win32
} // namespace desktop
} // namespace dil

#endif // _WIN32
