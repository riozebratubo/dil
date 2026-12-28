// DIL platform support: the Mac desktop.
//
// The Cocoa counterpart of dil/support/linux/dil_desktop_linux.h, with the same shapes
// (dil/support/dil_desktop_host.h): an NSApplication, the main NSWindow with DIL's view in it, the pointer as
// the transitions the view saw (in the window's backing pixels), keys through dil_keycodes.h with
// dil::keys::from_host() applied (⌘ is ControlModifier, ⌃ is MetaModifier: decision 9), the
// trackpad (precise scrolling, pinch and rotate as two synthesised touch points, swipe-back), the input method
// (NSTextInputClient), the windows of `Window` elements and popups as windows of their own (child windows, the
// Windows model), the standard menus, and the loop.
//
// The loop is Cocoa's own ([NSApp run]); the host is called back once the run loop has handled what came and
// is about to sleep (Loop::run's `frame`), which is where it draws if a frame is due. request() wakes it from
// any thread (a CFRunLoopSource, the counterpart of Linux's eventfd and of ALooper_wake). A display link paces
// frames only while an animation runs (Loop::animate), as wl_surface.frame does on Wayland.
//
// Plain C++ on the outside, so the host (dil/app/dil_app_macos.mm) and the preview see no Objective-C types;
// pointers to Cocoa objects are void*.
#pragma once

#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_input.h"
#include "dil/support/dil_desktop_host.h"
#include "dil/support/dil_desktop_windows.h"

namespace dil {
namespace desktop {
namespace mac {

using host::Child;
using host::ChildSpec;
using host::KeyFilter;
using host::PointerInput;
using host::Window;
using host::deliver_back_button;
using host::feed_pointer;
using host::now_seconds;
using host::set_key_filter;

// What draws into the windows: an OpenGL 4.1 core context per window (NSOpenGLContext, all sharing the main
// one's objects) or a CAMetalLayer per window.
enum class Surface { GL, Metal };

struct WindowSpec
{
    std::string title;
    int  width = 1024, height = 720;   // points
    int  min_w = 0, min_h = 0;         // points
    bool placed = false;               // x, y: the content's top-left, points from the main screen's top-left
    int  x = 0, y = 0;
    bool maximised = false;            // zoomed
    bool fullscreen = false;
    bool hidden = false;               // never show it (tests)
    bool transparent_titlebar = false; // full-size content under a see-through title bar (MacManifest "titlebar")
    Surface surface = Surface::GL;
};

// The application's menus (decision 10): the app menu, Edit, Window, and the app's own between them.
struct MenuItem
{
    std::string title;
    std::string shortcut;          // "Ctrl+S", "Ctrl+Shift+Z", "F5": DIL's spelling, Ctrl is ⌘
    bool enabled = true;
    bool checkable = false, checked = false;
    bool separator = false;
    int  id = 0;                   // handed to the callback
    std::vector<MenuItem> children;   // a submenu
};

struct AppCallbacks
{
    // Finder (or `open`) asked the app to open these files: at launch or while it runs.
    void (*open_files)(const std::vector<std::string>& paths) = nullptr;
    // ...or a link in one of the app's schemes (dil_app LINKS, CFBundleURLTypes): `open myapp:x`.
    void (*open_url)(const std::string& url) = nullptr;
    // ⌘Q, the Dock's Quit, logout: true lets the app go (the host saves first). Never called twice.
    bool (*should_quit)() = nullptr;
    // Asked before should_quit: true when the app has windows of its own to ask first (each as its close
    // button asks). The quit then waits -- for a moment, not for the user -- until quit_answer() says.
    bool (*quit_asks)() = nullptr;
    // The app's own menu item `id` was chosen.
    void (*menu_item)(int id) = nullptr;
    // The app became active or resigned it (the lifecycle), or was hidden / unhidden.
    void (*active)(bool on) = nullptr;
    void (*hidden)(bool on) = nullptr;
    // The system's look changed: dark mode, the accent colour, the 24-hour setting, the locale.
    void (*appearance)() = nullptr;
};

// The NSApplication, its delegate and the standard menus. Once, before anything else; `app_name` is what the
// app menu says (About <name>, Hide <name>, Quit <name>). `regular` false keeps it out of the Dock (tests).
void start_application(const std::string& app_name, const AppCallbacks& cb, bool regular = true);
// The app's own menus, between Edit and Window (a DIL MenuBar, M6). Replaces the ones set before.
void set_app_menus(const std::vector<MenuItem>& menus);
// Performs the menu bar's item at `path` ("File/Open", by titles) as a click on it would (tests). False when
// there is none or it is disabled.
bool perform_menu(const std::string& path);
// Brings the app to the front.
void activate_app();
// The answer to a quit that quit_asks held: go (should_quit is asked, and the process ends) or stay.
// Nothing when no quit waits.
void quit_answer(bool go);

// The system's look, as dil::desktop wants it.
struct Appearance
{
    bool     dark = false;
    unsigned accent = 0;            // packed dil::Color (0xAABBGGRR); NSColor.controlAccentColor
    bool     clock_24h = false;
    bool     reduce_motion = false;
    bool     high_contrast = false;
};
Appearance appearance();

//-----------------------------------------------------------------------------
// The loop
//-----------------------------------------------------------------------------

namespace loop {
// Runs [NSApp run] until stop(); `frame` is called on the main thread whenever the run loop is about to wait
// (after events, a wake, a timer or a display-link tick) -- the host draws there if a frame is due.
void run(void (*frame)());
// Ends run() after the current pass. From the main thread.
void stop();
// Wakes the loop from any thread: `frame` runs soon.
void request();
// `frame` runs again at `t` (now_seconds() clock) at the latest; kNever cancels.
void wake_at(double t);
// While on, the display link ticks once per refresh and each tick wakes the loop; ticks() counts them.
void animate(bool on);
uint64_t ticks();
} // namespace loop

//-----------------------------------------------------------------------------
// The display
//-----------------------------------------------------------------------------

class Display : public host::Windowing
{
public:
    virtual ~Display() {}

    // Makes the main window and its drawing surface (not shown until show()). False with why logged.
    virtual bool open(const WindowSpec& spec) = 0;
    virtual Window& window() = 0;

    virtual void set_title(const std::string& title) = 0;
    virtual void set_fullscreen(bool on) = 0;   // native full screen (toggleFullScreen:)
    virtual bool fullscreen() = 0;
    virtual void set_maximised(bool on) = 0;    // zoom
    virtual void minimise() = 0;
    virtual void show() = 0;
    virtual void close() = 0;
    // How small and large the user may make the main window's content, points, 0 for no limit on that
    // side: the manifest's min_size or ApplicationWindow's minimumWidth/Height, whichever is larger, and
    // its maximumWidth/Height. The window is put inside them at once.
    virtual void set_size_limits(int /*min_w*/, int /*min_h*/, int /*max_w*/, int /*max_h*/) {}
    // The content's frame in points, top-left from the main screen's top-left (what geometry is saved as);
    // false while it is full screen.
    virtual bool content_frame(int& x, int& y, int& w, int& h) = 0;
    // Whether a point (content's top-left) is on some screen: a saved position is used only then.
    virtual bool on_a_screen(int x, int y, int w, int h) = 0;

    // GL: the context made current for the main window, and the swap.
    virtual bool  make_current() = 0;
    virtual bool  swap() = 0;
    virtual void* gl_proc(const char* name) = 0;
    // Metal: the main window's CAMetalLayer (CAMetalLayer*) and its device (id<MTLDevice>).
    virtual void* metal_layer() = 0;
    virtual void* metal_device() = 0;
    // Child windows' layers: a Child made by this display's create_child()/create_popup().
    virtual void* metal_layer_of(Child& c) = 0;

    // Whether a frame may be drawn now: false while an animation outruns the display (no display-link tick
    // since the last frame).
    virtual bool can_draw() = 0;
    // Whether a frame for input (a press, a key, a scroll) may be drawn now: it does not wait for the tick,
    // except behind another frame drawn early for input -- at most one frame ahead of the display. Without it,
    // input while a spinner turned waited for the next tick (an app scanning, 2026-12-14).
    virtual bool can_draw_for_input() { return can_draw(); }
    virtual void drawn() = 0;   // a frame was presented: the next waits for a tick

    virtual void set_keep_awake(bool on) = 0;
    virtual std::string clipboard_text() = 0;
    virtual void        set_clipboard_text(const std::string& text) = 0;

    // The title bar light or dark, following the app's own look (its theme can be dark on a light system).
    virtual void set_dark_titlebar(bool dark) = 0;

    // The NSWindow* of the main window, for sheets and the share picker.
    virtual void* ns_window() = 0;
    // The NSView* DIL draws in.
    virtual void* ns_view() = 0;
};

// The one display (the Mac has one connection to its window server). Null before create_display().
Display* current_display();
std::unique_ptr<Display> create_display();

// The clipboard as the platform hooks want it: NSPasteboard.
std::string clipboard_get();
void        clipboard_set(const std::string& text);

// Dil.openUrlExternally(): NSWorkspace. False when nothing could be opened.
bool open_url(const char* url);

// The pointer's shape over the app's windows (Dil.CursorShape's number, as MouseArea.cursorShape gives it; -1 or
// an unknown one is the arrow): NSCursor, set only when it changes. The host calls it after a frame of a window
// the pointer is in, with the shape that frame's hover pass found.
void show_cursor(int dil_shape);

// The input method on the view that has the keyboard (NSTextInputClient): installs dil::desktop's ImeHooks.
void install_ime_hooks();

// Teaches DIL the macOS keyboard: the key under `key_code` (a kVK_ virtual key code) as DIL's number, 0 for none.
// `chars` is what the key types with no modifier (charactersByApplyingModifiers:0). `keypad` is set for the
// number pad's keys.
int dil_key_from_mac(unsigned short key_code, const std::u32string& chars, bool& keypad);
// NSEventModifierFlags -> modifier bits, physical (⌘ Meta, ⌃ Control) -- from_host() makes them logical.
int dil_mods_from_mac(unsigned long flags);

// Fonts the system has (CoreText): a system face by family, weight and slant; null when there is none.
dil::font::Face* system_face(const char* family, int weight, bool italic);
// The font CoreText draws a code point with when no packed face has it (dil::font's fallback loader); null for
// none, and for colour emoji, which stb_truetype cannot draw (Q11).
dil::font::Face* fallback_face(char32_t cp);

} // namespace mac
} // namespace desktop
} // namespace dil
