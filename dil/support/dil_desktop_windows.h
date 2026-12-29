// `Window` elements -- and, where the window system can place them, popups -- as windows of their own on a
// desktop whose layer speaks dil_desktop_host.h: Linux and the Mac.
// The counterpart of dil_desktop_win32.h's NativeWin.
//
// A Window becomes a toplevel the layer makes (Windowing::create_child), parented to the window it belongs
// to (ChildSpec::owner) or to none; its frames run in an input session of its own that its layer answers. A
// popup (a Menu, a ComboBox's list, a ToolTip, a Dialog) gets a borderless window of its own when the layer
// says it can make one (Windowing::popups()): the Mac, X11 (override-redirect, opaque) and Wayland (an
// xdg_popup the compositor keeps on the output) all can, as Windows can. Without, popups stay inside the window
// they were opened from, as on a phone. Which windows a modal Window blocks, and which has the keyboard, are
// dil::windows' (dil_windows.h).
#pragma once

#include <memory>
#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_window.h"
#include "dil/support/dil_desktop_host.h"

namespace dil {
namespace desktop {
namespace host {

// A popup's window: borderless, never activated, see-through where its content does not draw.
struct PopupSpec
{
    Child*    owner = nullptr;    // the window it was opened from; null for the main window
    dil::Rect frame{};            // where it goes, in the owner's buffer pixels (Popup::window_frame())
    float     pad = 0.0f;         // see-through room round its content, buffer pixels (Popup::window_pad())
    bool      passive = false;    // lets every press through (a tooltip)
};

// What a layer can make: the windows of Window elements and, if it can place them, popups'.
class Windowing
{
public:
    virtual ~Windowing() {}
    // A window of its own for a Window element; null when the layer cannot make one.
    virtual std::unique_ptr<Child> create_child(const ChildSpec&) { return nullptr; }

    // Whether create_popup() works: popups are then shown in windows of their own.
    virtual bool popups() { return false; }
    // Whether a popup's window can be see-through round its content (PopupSpec::pad), where its shadow is
    // drawn: Wayland's and the Mac's can; X11's are opaque, and made exactly the popup's size.
    virtual bool popups_see_through() { return true; }
    virtual std::unique_ptr<Child> create_popup(const PopupSpec&) { return nullptr; }
    // Moves and resizes a popup's window to `spec.frame` (its layer moved it).
    virtual void place_popup(Child&, const PopupSpec&) {}
    // The work area of the screen `owner` (null: the main window) is on, in that window's buffer pixels:
    // what a popup opened from it may cover. With `at` (in those pixels): the screen that rectangle is most
    // on instead, where the host can tell (Popup::own_monitor).
    virtual bool work_area(Child* owner, const dil::Rect* at, dil::Rect& out)
    {
        (void)owner; (void)at; (void)out;
        return false;
    }
};

struct NativeWin
{
    enum class Kind : uint8_t { Window, Popup };
    Kind                 kind = Kind::Window;
    dil::WindowState*    w = nullptr;       // a Window's
    dil::Popup*          popup = nullptr;   // a popup's
    std::unique_ptr<Child> child;
    dil::input::Session* session = nullptr;
    Window*              win = nullptr;       // child->window()
    uint64_t             drawn = 0;
    bool                 stale = true;
    bool                 shown = false;
    float                declared_w = 0.0f, declared_h = 0.0f;
    float                reported_scale = 0.0f;   // px per dp when its place was last told to the .dil (report())
    // An AppBarWindow's: the dp -> logical px it was last docked at. The
    // app's scale can come after the first dock (a theme's desktopScale, a
    // screen's): docked again when it does, or the strip kept the old
    // thickness -- a bar 40 points tall with 32 of content (2026-12-02).
    float                dock_k = 0.0f;
    uint32_t             pending = 0;
    uint8_t              held = 0;
    dil::Vec2            at{};
    bool                 hovering = false;
    bool                 dead = false;
    std::unique_ptr<dil::ItemContainer> root;   // what its frames route: nothing of the screen's tree
};

// Registers the WindowHost with the runtime for windows made by `ws` -- and the PopupHost when ws->popups().
// `main_scale` returns the main window's pixels per logical px (the scale a Window's size in dp is turned into
// logical px with). `dirty` (may be null) is called when a frame is due because a window came or went.
void install_window_elements(Windowing* ws, float (*main_scale)(), void (*dirty)() = nullptr);

// Whether popups' windows are see-through (Windowing::popups_see_through()): a host clears a popup's
// window to nothing before drawing it when they are, and to its background when not.
bool popups_see_through();

// Every one there is, in the order they were made -- an opener before what it opened. Walk it by index: a
// frame may open one, which adds to it; one that closes is marked `dead` and stays until reap_native_windows().
const std::vector<NativeWin*>& native_windows();
void reap_native_windows();
void prepare_native_window(NativeWin& nw);
// Its frame wrote a width or height for it that prepare_native_window() has not applied yet (a binding that
// settled only in that frame): the next frame is owed, which nothing else may ask for.
bool native_window_size_pending(const NativeWin& nw);
void feed_native_window(NativeWin& nw, double t);
float native_scale(const NativeWin& nw);
bool native_window_changed(NativeWin& nw, const dil::DrawList& dl);
void native_window_presented(NativeWin& nw);
// A modal Window up blocks the main window (dil::windows::blocked()): its pointer and keys are not heard.
bool any_modal_open();
// ...or blocks this one: a Window's that a modal one blocks, or a popup's opened from such a window.
bool input_blocked(const NativeWin& nw);
// Tells dil::windows which of the app's windows has the keyboard -- `main` the main window, else a Window
// element's whose Window::active is set, else none -- once a frame, before input is fed.
void sync_active(const Window& main);
// The NativeWin whose window is `child`, or null.
NativeWin* native_window_of(const Child* child);
// The app lost the foreground, or its window moved: popups in windows of their own that a press elsewhere
// closes, close.
void dismiss_popup_windows();

} // namespace host
} // namespace desktop
} // namespace dil
