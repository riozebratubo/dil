// DIL - windows as values: `property Window w` and reads through an
// `element`.
//
// There is the app's own window -- on a phone, the screen -- and one for each
// Window element that is up. A .dil that holds a Window reads its x, y, width,
// height, visibility and title, and may write them; one that holds any other
// element reads its geometry, `visible` and `opacity`. Both are polled by the
// generated code, which asks window_revision() or through_read() once a frame
// and recomputes what reads them when the answer moved.
//
// A host that shows windows for real -- a desktop -- installs a hook and is
// told when a .dil moves or sizes one; the phone has nothing to move, so there
// the values are kept and read back, and the app's own window is the screen.
#pragma once

#include <cstdint>
#include <string>

namespace dil {

class Item;
class Popup;
struct Ctx;
namespace input { class Session; }

struct WindowState
{
    // What the window shows: null for the app's own, which shows the screen.
    const Item* root = nullptr;

    int         x = 0, y = 0;
    int         width = 0, height = 0;   // dp; the app's own reads the screen's while 0
    int         visibility = 2;          // Visibility: 2 Windowed, 5 FullScreen
    // The app's own: ApplicationWindow's minimumWidth/Height and
    // maximumWidth/Height, dp -- how small or large the user may drag it on a
    // desktop, on top of the manifest's min_size. 0 is no limit.
    int         min_width = 0, min_height = 0;
    int         max_width = 0, max_height = 0;
    std::string title;
    bool        visible = false;

    // A Window element's, as it was written, for a host that shows it as a
    // window of its own: window flags (Dil.Window, Dil.Dialog, Dil.Tool,
    // FramelessWindowHint, WindowStaysOnTopHint) and modality (Dil.NonModal,
    // Dil.WindowModal, Dil.ApplicationModal); and whether x and y say where it
    // goes (dp, on the desktop) rather than leaving that to the host.
    int         flags    = 1;
    int         modality = 0;
    bool        placed   = false;

    // Whose it is, as a transient parent: the Window it stays above,
    // minimises with and goes down with -- null for the app's own window.
    // `independent` is a window owned by nothing: a taskbar button of its
    // own, minimised and raised on its own, and a WindowModal one blocks
    // nothing. Set when it is shown (dil::windows::set_owner()).
    WindowState* owner       = nullptr;
    bool         independent = false;

    // Kept between runs under this name ("" for not at all): where it was and
    // how big, put back the next time it is first shown (dil_windows.h).
    std::string remember;
    bool        restored = false;        // looked for already, this run
    // Where it was the last time it was Windowed, dp: what is remembered
    // while it is maximised or full screen.
    int         normal_x = 0, normal_y = 0, normal_w = 0, normal_h = 0;
    bool        has_normal = false;
    bool        normal_max = false;      // maximised, the last time it was not minimised

    // When it was last shown (dil::windows::opened()): the newest modal one
    // is the one that answers first, the last shown first.
    uint32_t    shown_seq = 0;

    uint32_t    revision = 1;            // moved by every change, for the generated polls

    // A Window element's: the layer it is drawn in, and what asks it whether
    // it may close -- its onClosing -- and closes it when it may.
    Popup*      layer = nullptr;
    void      (*close_request)(void* ctx) = nullptr;
    // ...and what asks its control for the rest of what dil::windows may ask
    // of it from outside its own handlers (dil::windows::Ask): run by the
    // control in a handler of its own, which can show, hide and close it.
    void      (*ask)(void* ctx, int what) = nullptr;
    void*       ctx   = nullptr;

    // The host's own, for the window it made (see WindowHost).
    void*       host  = nullptr;

    // An AppBarWindow's dock, written by its control
    // before it opens and again, with window_request(it, 'B'), when it
    // changes. `edge` < 0: a plain Window. The edges are Windows' ABE_* numbers.
    struct AppBar
    {
        enum Edge { Left = 0, Top = 1, Right = 2, Bottom = 3, Floating = 4 };
        int   edge          = -1;
        float thickness     = 40.0f;   // dp across the edge
        bool  reserve       = true;    // the screen's work area gives up the strip
        bool  hide_for_full = true;    // steps aside for a full-screen app on its screen ('F' when it changes)
        bool  takes_focus   = false;   // clicks activate it (a search field in the bar)
        // Auto-hide (docked only): it reserves nothing and steps off its edge,
        // `hidden_strip` dp of it left in sight, while the pointer is not on it
        // or on a popup of its own, no button of its is held, no drag is over
        // it and the app does not hold it (`hold_shown`, 'H' when it changes).
        // It goes `hide_delay_ms` after that began, and slides over `slide_ms`.
        bool  auto_hide     = false;
        bool  hold_shown    = false;
        int   hide_delay_ms = 400;
        int   slide_ms      = 160;
        float hidden_strip  = 2.0f;
        // See-through: its window shows the desktop where its content's alpha
        // lets it (read when its window is made), and what the system draws
        // behind that: 0 nothing, 1 a blur, 2 acrylic.
        bool  see_through   = false;
        int   backdrop      = 0;
        // The screen it docks on, by name (`screen.name`: "\\.\DISPLAY2");
        // empty: the one the window is on.
        std::string screen;
        // Said back by the host -- from its window's messages, outside a frame --
        // then `changed(ctx)` tells the control (Window's ctx, as close_request).
        bool  full_app      = false;   // a full-screen app is in front on its screen
        float shown_part    = 1.0f;    // auto-hide: how much of it is in sight, 0 (its strip) to 1
        int   docked_x = 0, docked_y = 0, docked_w = 0, docked_h = 0;   // where the dock put it, dp
        void (*changed)(void* ctx) = nullptr;
    };
    AppBar      appbar;
    bool        is_appbar() const { return appbar.edge >= 0; }
    bool        docked() const { return appbar.edge >= 0 && appbar.edge != AppBar::Floating; }
};

// A host that shows a Window element as a window of its own -- the desktop.
// Without one, a Window is drawn over the whole screen, modal, as a phone
// shows one: Back asks it to close.
struct WindowHost
{
    // The window goes up: make one `w.width` by `w.height` dp, titled
    // `w.title`, and hand back the input session its frames run with.
    input::Session* (*open)(WindowState& w);
    // It goes away.
    void (*close)(WindowState& w);
    // Optional. The state itself is about to be destroyed (its control is
    // gone): let go of whatever the host kept for it -- after close(), which
    // ran if it was up. The host's records of Windows otherwise outlived them,
    // each pointing at a state that no longer was.
    void (*forget)(WindowState& w) = nullptr;
    // Optional. Whether `w`'s tree is the host's now, not the runtime's: its
    // window is up and draws frames of its own size -- or is minimized, and
    // its tree is left as it was. Every other Window -- hidden, or up and not
    // drawn yet -- is laid out by the runtime (lay_out_unhosted_windows()).
    // Without it, every Window that is up is taken to be the host's: one shown
    // and not drawn yet is laid out by show() alone until its first frame.
    bool (*lays_out)(const WindowState& w) = nullptr;
    // Optional. The scale `w` is drawn at as it is shown -- its monitor's; 0
    // (or none given) for the frame's own. Read by lay_out_window() only:
    // hidden ones are laid out at the frame's scale.
    float (*scale_for)(const WindowState& w) = nullptr;
};
void              set_window_host(const WindowHost* host);
const WindowHost* window_host();

// A Window laid out at its own size, as its window will show it: `w.width`
// by `w.height` dp (640 by 480 while it has none, as show() opens it) at its
// monitor's scale -- or, with no window host (a phone), over the whole
// screen. Window.dil_open calls it as it is shown. A Window is never one that
// has not been laid out: lay_out_windows() also lays out each one its host
// does not -- hidden, or up and not drawn yet -- whenever the frame's layout
// does, at the frame's scale (lay_out_unhosted_windows()). What its content
// reads of it settles as for any layout, through its geometry watches. Not a
// docked AppBarWindow: its size is its dock's. Incremental: a tree nothing
// marked is not walked.
//
// The one gap: a Window made by a handler between frames (Component.create
// in a click) and read before the next frame -- not shown -- still reads a
// window of no size until then. show() is covered.
void lay_out_window(const Ctx& c, WindowState& w);
// Every Window its host does not lay out itself, through lay_out_window():
// run by dil::lay_out_windows() (installed by register_window()).
void lay_out_unhosted_windows(const Ctx& c);

// A Window control's state, found by the control's address as
// dil::popup_for() finds its Popup: made on first use, and let go -- taken
// down first, when it is up -- by window_state_drop() when the control goes.
WindowState& window_state_for(const void* owner);
void         window_state_drop(const void* owner);

// A Window going down: not visible, its host window closed. It stays on the
// list, read as the hidden window it now is, until window_state_drop().
void window_went_down(WindowState& w);

// Every Window element's state, up or hidden (`visible`).
int          window_count();
WindowState* window_at(int i);

// The app's own window.
WindowState& main_window();

// The window `it` is shown in: the Window element whose content holds it, or
// the app's own. Never null, and a null `it` is the app's own too.
WindowState& window_of(const Item* it);

// A Window element's state, from when it is built until it is gone.
void register_window(WindowState& w);
void unregister_window(WindowState& w);

// Through a Window: 'x' 'y' 'w' 'h' (dp), 'V' visibility, 'v' visible; and
// set only, the size limits: 'm' 'n' the minimum width and height, 'M' 'N' the
// maximum (dp, 0 for none).
double      window_read(const Item* it, char what);
std::string window_title(const Item* it);
void        window_set(const Item* it, char what, double v);
void        window_set_title(const Item* it, const std::string& t);

// The app's own window being closed by the user (the close button, Alt+F4, the
// taskbar). dilc gives the ApplicationWindow's onClosing to
// app_close_query_set(): `refuses` answers true to keep the window up --
// unsaved work it wants to ask about first. One screen holds it at a time;
// app_close_query_forget() when that screen goes. A host asks
// app_close_allowed() as the user closes the window (dil_app_window.h's
// close_allowed()): true with no query set.
void app_close_query_set(bool (*refuses)(void* self), void* self);
void app_close_query_forget(void* self);
bool app_close_allowed();
// ApplicationWindow's close(): what the user's close does, asked by the app
// itself -- the query first, then the action the host's side gave
// (dil_app_window.cpp: hidden where a tray icon keeps the app, else the app
// ends). False when the query refused, or with no host to close a window (a
// phone, a test).
void app_close_action_set(bool (*act)());
bool app_close();
uint32_t    window_revision(const Item* it);

// Through any element: 'x' 'y' (from its parent), 'w' 'h' in px; 'v' its
// effective visible, 'o' its opacity. Through a Flickable (a ListView, a
// ScrollView) also 'C' contentY and 'K' contentHeight in px, 'd' dragging
// vertically, 'm' moving vertically, 'b' atYBeginning; its pull to refresh's
// 'P' pullDistance (px), 'Q' refreshCount, 'R' refreshing. No element, or a
// Flickable member of something that is not one, reads 0 (false).
double through_read(const Item* it, char what);

// The host that shows windows: told of a change a .dil made to one -- the
// characters window_read() takes and 't' for the title -- or of what the .dil
// asked of it: 'r' raise(), 'a' requestActivate(), 'l' lower(). An
// AppBarWindow's: 'B' its dock changed, 'F' its hideForFullScreen alone (the
// bar shown or hidden again for a full-screen app, not docked again).
void set_window_hook(void (*changed)(WindowState& w, char what));

// What a .dil asks of the window `it` is shown in that is not a value: see
// set_window_hook().
void window_request(const Item* it, char what);

// The host saying where a window it shows went and how big it is, in dp, and
// its visibility -- the user moved, sized, maximised or minimised it. Read
// back by a .dil at once, and not handed back to the host.
void window_moved(WindowState& w, int x, int y, int width, int height, int visibility);

} // namespace dil
