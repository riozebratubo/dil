// DIL platform support: the Linux desktop.
//
// What the Wayland and the X11 backends share, so there is one Linux code path above them: the
// pointer as the transitions a window saw, a keyboard (xkbcommon: a keymap, modifiers, compose
// and repeat), the keysym -> key table, the system fonts (fontconfig, through dlopen), and the
// Display interface the host (dil/app/dil_app_linux.cpp, and the preview) drives.
//
// A Display is a connection to a window system and the main window on it. It writes what it
// hears into the Window it owns -- pointer transitions, size and scale, the lifecycle -- and
// calls dil::input::key() directly, as the Win32 layer does; the host reads the Window once per
// frame. The loop is the host's: it poll()s fd() with its own wake fd and timer.
#pragma once

#include <stdint.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "dil/render/dil_font.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_input.h"
#include "dil/render/dil_draw.h"
#include "dil/support/dil_desktop_host.h"
#include "dil/support/dil_desktop_windows.h"

namespace dil {
namespace desktop {
namespace lx {

//-----------------------------------------------------------------------------
// What the Mac's layer shares (dil/support/dil_desktop_host.h)
//-----------------------------------------------------------------------------

using host::PointerInput;
using host::feed_pointer;
using host::KeyFilter;
using host::set_key_filter;
using host::deliver_back_button;
using host::Window;
using host::ChildSpec;
using host::Child;
using host::now_seconds;

//-----------------------------------------------------------------------------
// Keys
//-----------------------------------------------------------------------------

// DIL's number (dil_keycodes.h) for an X keysym, or 0 for one DIL has no name for. `keypad` is set
// for the number pad's keys. The keysym is the key's own, with no modifier but Shift's layout
// level applied -- a key is named by what it types unshifted, as the Windows host does.
int dil_key_from_keysym(uint32_t keysym, bool& keypad);

// A keyboard: the compositor's keymap (an fd with the text, as wl_keyboard.keymap hands over, or a
// keymap the X server has), the modifiers it says are down, and what a key press means.
class Keyboard
{
public:
    Keyboard();
    ~Keyboard();

    bool available() const;

    // wl_keyboard.keymap: a mmap'able fd with the keymap text. Closes the fd.
    bool set_keymap_fd(int fd, uint32_t size);
    // A keymap as text (X11: from xkb_x11, or a default "us" one when nothing is known).
    bool set_default_keymap();
    // The X server's keymap for the core keyboard, over an xcb connection (xcb_connection_t*), through
    // xkbcommon-x11. False when libxkbcommon-x11 is missing or the server has no XKB.
    bool set_x11_keymap(void* xcb_connection);
    // wl_keyboard.modifiers.
    void update_mask(uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group);

    struct Result
    {
        int      key     = 0;        // DIL's number, 0 when DIL has none
        int      mods    = 0;        // Modifier bits, KeypadModifier included
        char     text[16] = {};      // what it types (UTF-8), empty for none
        bool     repeats = false;    // the keymap says holding it repeats
        bool     dead    = false;    // part of a compose sequence: no key event
        uint32_t keysym  = 0;
    };
    // `code` is the evdev code (wl_keyboard.key) -- the XKB keycode is code + 8. Fills `out`; false
    // when there is nothing to send.
    bool press(uint32_t code, bool down, Result& out);

    // The current modifier bits.
    int modifiers() const;

private:
    struct Impl;
    Impl* d;
};

// A key as the screen gets it (host::deliver_key, through the host's filter). Alt+Left is Key_Back, as in a
// browser and in Explorer; the Alt is dropped so a Back handler does not see a
// modified key. The mouse's side button (BTN_SIDE, "button 8") is host::deliver_back_button().
uint32_t deliver_key(const Keyboard::Result& r, bool down, bool repeat, double t,
                     dil::input::Session* session = nullptr);

//-----------------------------------------------------------------------------
// The display
//-----------------------------------------------------------------------------

struct WindowSpec
{
    std::string title;
    std::string app_id;          // the Wayland app_id: the .desktop file's name; also the X11 WM_CLASS
    int  width  = 960, height = 640;   // logical px
    int  min_w = 0, min_h = 0;         // logical px
    bool maximised = false;
    bool hidden    = false;      // never show it (tests)
};

// What a backend asks of the host and the host asks of it. Its create_child() makes the windows of Window
// elements (dil_desktop_windows.h).
class Display : public host::Windowing
{
public:
    virtual ~Display() {}

    // "wayland" or "x11".
    virtual const char* name() const = 0;

    // Connects and makes the main window and its GL context (not yet shown unless configure came).
    // False with why logged.
    virtual bool open(const WindowSpec& spec) = 0;

    virtual Window& window() = 0;

    // The pointer's shape over `w` (the main window or a child's): what its frame's hover pass found
    // (dil::input::cursor_shape(), cursorShape; Dil.CursorShape's numbers).
    virtual void show_cursor(Window& /*w*/, int /*dil_shape*/) {}

    // The desktop's cursor theme and size (logical px), for a backend that loads the images itself; "" and
    // 0 for its default. XCURSOR_THEME and XCURSOR_SIZE win over them.
    virtual void set_cursor_theme(const std::string& /*name*/, int /*size*/) {}

    // The fd to poll() for POLLIN. Call prepare() first and dispatch() when it fired.
    virtual int fd() = 0;
    // Flushes requests and, on Wayland, takes the read lock. True: poll fd() now. False: events are
    // already queued -- call dispatch() at once instead of sleeping.
    virtual bool prepare() = 0;
    // Reads and handles whatever arrived (after poll said so), or handles what is queued.
    virtual void dispatch(bool readable) = 0;
    // Called by the host when it has stopped waiting without reading (a timer or a wake fd): lets the
    // backend release a read lock prepare() took.
    virtual void cancel_prepare() = 0;

    // The key repeat the compositor asked for: delay and rate. rate 0 disables. A host polls
    // `repeat_timer_ms()` as a poll timeout and calls `repeat_tick()` when it is due.
    virtual int  repeat_timeout_ms() = 0;   // -1: no key is repeating
    virtual void repeat_tick() = 0;

    // The window ----------------------------------------------------------
    virtual void set_title(const std::string& title) = 0;
    virtual void set_fullscreen(bool on) = 0;
    virtual void set_maximised(bool on) = 0;
    virtual void minimise() = 0;
    virtual void show() = 0;
    // The first frame is drawn and the window is not to be shown (a tray app that starts hidden, an
    // app whose every window is a Window element): until show() it is no window of the desktop's at
    // all. Wayland, where a toplevel with nothing drawn in it still had a button in GNOME's dock.
    virtual void stay_hidden() {}
    // Off the screen with the app still running (a tray icon's "close to tray"): X11 unmaps
    // the window; Wayland has no hiding a toplevel short of destroying it, so it minimises.
    virtual void hide() { minimise(); }
    // How small and large the user may make the main window, logical px, 0 for no limit on that
    // side: the manifest's min_size or ApplicationWindow's minimumWidth/Height, whichever is
    // larger, and its maximumWidth/Height. The window is put inside them at once.
    virtual void set_size_limits(int /*min_w*/, int /*min_h*/, int /*max_w*/, int /*max_h*/) {}
    // Before show(): the window opens at this point of the virtual desktop (physical px), so that
    // full screen takes the monitor under it. X11; under Wayland the compositor picks.
    virtual void place(int /*x*/, int /*y*/) {}
    // The pixels size the host should lay out in, after the compositor's say.
    virtual bool make_current() = 0;
    // After drawing another window: no window's surface stays bound, where the context can be current
    // without one. Binding the main one again there has Mesa take its next back buffer at once, at the
    // size of now, and a resize arriving before the next frame is then drawn into the old one (found in
    // rdil's host: a maximised window left with its content off the top).
    virtual void release_current() { make_current(); }
    // The context was lost (swap() said so): a new one, current on the main window. False: none could
    // be made.
    virtual bool renew_context() { return false; }
    // Whether the main window is on the screen as far as the app has asked: false before show() and
    // after hide() where that really takes it off (X11 unmaps; a Wayland toplevel is only minimised,
    // which its user can undo, so there this stays true after the first show()).
    virtual bool shows() { return true; }
    virtual bool swap() = 0;                  // presents; false when the context is lost
    // Partial redraw (P14), EGL only: the age of the buffer about to be drawn (0:
    // draw it all), the damage set before drawing, and a present that names what changed. `r` is
    // x, y, w, h in GL's rows (from the bottom).
    // The refresh period of the output the main window is on, in seconds; 0 when the window
    // system does not say (the host then learns it from its frames: dil_pacing.h).
    virtual double refresh_period() { return 0.0; }
    virtual int  buffer_age() { return 0; }
    virtual void set_damage(const int* /*r*/) {}
    virtual bool swap_damage(const int* /*r*/) { return swap(); }

    // A Vulkan swapchain's window: the window system's own handles. kind 1 is Wayland (display =
    // wl_display*, surface = wl_surface*), 2 is X11 (display = Display*, window = the XID). False: this backend
    // cannot say, so the host stays on GL.
    struct NativeHandles
    {
        int           kind    = 0;
        void*         display = nullptr;
        void*         surface = nullptr;
        unsigned long window  = 0;
    };
    virtual bool native_handles(NativeHandles&) { return false; }
    // What swap() does before the buffer swap, for a presenter that is not EGL: Wayland asks for its frame callback
    // here, so can_draw() still paces frames.
    virtual void begin_present() {}
    // Whether a frame may be drawn now: false while the compositor has not yet asked for the next
    // (a frame callback is pending), so an animation does not outrun the display.
    virtual bool can_draw() = 0;
    // can_draw() for a frame input asked for (a press, a key, a scroll): Wayland lets one such frame
    // per compositor frame past a pending frame callback, so a click while a spinner turns is drawn
    // now instead of a frame later (an app's Bluetooth scan, 2026-12-14).
    virtual bool can_draw_for_input() { return can_draw(); }

    // The system ----------------------------------------------------------
    // Keeps the screen on (Inhibit portal on Wayland through D-Bus; XScreenSaverSuspend on X11).
    virtual void set_keep_awake(bool on) = 0;
    // Clipboard text (L9). Empty when none.
    virtual std::string clipboard_text() = 0;
    virtual void        set_clipboard_text(const std::string& text) = 0;
    // Beyond text: the MIME types the clipboard offers, one of them read, and several put
    // at once as one clipboard (MIME type, bytes).
    virtual std::vector<std::string> clipboard_types() = 0;
    virtual bool clipboard_read(const std::string& mime, std::string& out) = 0;
    virtual void clipboard_put(const std::vector<std::pair<std::string, std::string>>& items) = 0;

    // The GL loader and context for the window ("EGL").
    virtual void* gl_proc(const char* name) = 0;

    // DIL's own title bar (decision 10's last resort: no server-side frame and no libdecor): its height in the
    // window's pixels, 0 when the window has a frame from elsewhere. The host lays the screen out below it and
    // calls draw_titlebar() into the frame's draw list; the backend handles its pointer itself.
    virtual int  titlebar_height() { return 0; }
    virtual void draw_titlebar(dil::DrawList&, uint32_t /*background 0xAABBGGRR*/) {}


    // The window as a portal's parent_window: "wayland:<xdg-foreign handle>" or "x11:<xid in hex>"; empty
    // when it cannot be named.
    virtual std::string portal_parent() = 0;
    // Brings the window to the front, with the xdg-activation token a second launch handed over (may be empty).
    virtual void raise(const std::string& activation_token) = 0;
    // An xdg-activation token for a program the app is about to start, made with the last input the app
    // had: handed over as XDG_ACTIVATION_TOKEN, it lets that program's window come to the front. Waits for
    // the compositor's answer (one round trip). Empty where there is no such thing (X11, an old compositor)
    // or no window of the app has had input. The frame thread's.
    virtual std::string launch_token() { return std::string(); }
};

// The display create_display() opened, for the clipboard and the other platform hooks. Null before it.
Display* current_display();

// The clipboard as the platform hooks want it: through current_display(); empty / a no-op without one.
std::string clipboard_get();
void        clipboard_set(const std::string& text);

// A Dil.CursorShape as the cursor themes name it (the CSS names); null for BlankCursor.
const char* cursor_name(int dil_shape);

// Dil.openUrlExternally(): the desktop's opener. False when nothing could be started.
bool open_url(const char* url);

// Wayland when WAYLAND_DISPLAY is set, else X11; DIL_BACKEND=wayland|x11 overrides. Null when
// neither could be opened (the host reports it and exits).
std::unique_ptr<Display> create_display(const WindowSpec& spec);

// The two backends, for the host and tests that want one in particular.
std::unique_ptr<Display> create_wayland_display();
std::unique_ptr<Display> create_x11_display();

//-----------------------------------------------------------------------------
// The rest of the platform as DIL reads it (dil_desktop.h's declarations for Linux)
//-----------------------------------------------------------------------------

// The text scale and dark mode a Linux desktop has: from GNOME's gsettings schema through the Settings
// portal where there is one (L6, L8). Until then: light, 1.0.

// A system face by family ("sans-serif", "serif", "monospace" or a name), weight and slant, through
// fontconfig; null when there is none. For a host with a font resolver of its own (the preview).
dil::font::Face* system_face(const char* family, int weight, bool italic);

} // namespace lx
} // namespace desktop
} // namespace dil
