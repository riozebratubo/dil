#include "dil/support/dil_desktop_windows.h"

#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_windows.h"
#include "dil/support/dil_desktop.h"

#include <math.h>

#include <algorithm>

namespace dil {
namespace desktop {
namespace host {

namespace {

// The window flags (the window type and the hints DIL knows), as the Windows layer reads them.
constexpr int kTypeMask    = 0xFF;
constexpr int kTypeDialog  = 0x03;
constexpr int kTypeSheet   = 0x05;
constexpr int kTypeDrawer  = 0x07;
constexpr int kTypePopup   = 0x09;
constexpr int kTypeTool    = 0x0B;
constexpr int kTypeToolTip = 0x0D;
constexpr int kTypeSplash  = 0x0F;
constexpr int kFrameless   = 0x800;
constexpr int kStaysOnTop  = 0x40000;

// What a .dil asked of a Window, kept for its next frame.
constexpr uint32_t kWantX = 1u << 0, kWantY = 1u << 1, kWantW = 1u << 2, kWantH = 1u << 3, kWantVis = 1u << 4,
                   kWantRaise = 1u << 5, kWantFocus = 1u << 6, kWantLower = 1u << 7, kWantLimits = 1u << 8,
                   kWantDock = 1u << 9;

Windowing*             g_ws = nullptr;
void                 (*g_dirty)() = nullptr;
float                (*g_main_scale)() = nullptr;
std::vector<NativeWin*> g_wins;

NativeWin* win_for(const dil::WindowState& w)
{
    for (NativeWin* nw : g_wins)
        if (nw->kind == NativeWin::Kind::Window && nw->w == &w)
            return nw;
    return nullptr;
}

void dirty()
{
    if (g_dirty)
        g_dirty();
}

// The window whose frames run with `session`: null for the main window's (a null session). `found` says
// whether it is one of ours at all.
NativeWin* win_for_session(const void* session, bool& found)
{
    found = session == nullptr;
    if (!session)
        return nullptr;
    for (NativeWin* nw : g_wins)
        if (nw->session == session && !nw->dead)
        {
            found = true;
            return nw;
        }
    return nullptr;
}

void apply_limits(NativeWin& nw, const dil::WindowState& w);

float main_scale() { return g_main_scale ? g_main_scale() : 1.0f; }

// dp -> logical px of the window system, at the main window's scale.
float dp_to_logical()
{
    const float dil_scale = dil::desktop::scale();   // px per dp
    return dil_scale / main_scale();
}

void report(NativeWin& nw)
{
    if (!nw.w || !nw.win)
        return;
    const float s = native_scale(nw);
    nw.reported_scale = s;
    int vis = nw.win->fullscreen ? 5 : nw.win->maximised ? 4 : nw.win->suspended ? 3 : 2;
    // Not up yet: how it was asked to be (showMaximized() on a hidden Window) is not what the window system says.
    if (!nw.shown)
        vis = nw.w->visibility;
    int x = nw.w->x, y = nw.w->y;
    if (nw.win->has_pos && nw.shown)
    {
        const float dp = dil::desktop::scale() > 0.0f ? dil::desktop::scale() : 1.0f;   // px per dp
        x = (int)lroundf((float)nw.win->x / dp);
        y = (int)lroundf((float)nw.win->y / dp);
    }
    dil::window_moved(*nw.w, x, y, (int)lroundf((float)nw.win->fb_w / s), (int)lroundf((float)nw.win->fb_h / s), vis);
}

void apply_visibility(NativeWin& nw, int vis)
{
    if (!nw.child)
        return;
    nw.child->set_fullscreen(vis == 5);
    if (vis != 5)
        nw.child->set_maximised(vis == 4);
    if (vis == 3)
        nw.child->minimise();
}

dil::input::Session* win_open(dil::WindowState& w)
{
    NativeWin* nw = win_for(w);
    if (!nw)
    {
        nw          = new NativeWin();
        nw->kind    = NativeWin::Kind::Window;
        nw->w       = &w;
        nw->session = dil::input::new_session();
        nw->root.reset(new dil::ItemContainer());
        g_wins.push_back(nw);
    }
    if (!nw->child && g_ws)
    {
        // Its root's width or height written while it was hidden (a binding that moved, no window to follow it):
        // the size it opens at. Opened at the size it went down at instead, and that new size taken as already
        // declared, it was never applied. Again open: only what changed since it was last up, so a size the user
        // left it at stays. The first time: unless it is a remembered Window, which comes back as it was left.
        if (const dil::Item* r = w.root)
        {
            const float main  = dil::desktop::scale() > 0.0f ? dil::desktop::scale() : 1.0f;
            const bool  again = nw->declared_w > 0.0f;
            if (again || w.remember.empty())
            {
                if (r->w_mode == dil::SizeMode::Affine && r->w_frac == 0.0f && r->w_off > 0.0f &&
                    (!again || fabsf(r->w_off / main - nw->declared_w) > 0.5f))
                    w.width = (int)lroundf(r->w_off / main);
                if (r->h_mode == dil::SizeMode::Affine && r->h_frac == 0.0f && r->h_off > 0.0f &&
                    (!again || fabsf(r->h_off / main - nw->declared_h) > 0.5f))
                    w.height = (int)lroundf(r->h_off / main);
            }
        }
        ChildSpec spec;
        spec.title  = w.title;
        const float k = dp_to_logical();
        spec.width  = std::max(1, (int)lroundf((float)(w.width > 0 ? w.width : 640) * k));
        spec.height = std::max(1, (int)lroundf((float)(w.height > 0 ? w.height : 480) * k));
        spec.placed = w.placed;
        spec.x = (int)lroundf((float)w.x * k);
        spec.y = (int)lroundf((float)w.y * k);
        const int type = w.flags & kTypeMask;
        spec.frameless = (w.flags & kFrameless) || type == kTypePopup || type == kTypeToolTip || type == kTypeSplash;
        spec.tool      = type == kTypeTool;
        spec.dialog    = type == kTypeDialog || type == kTypeSheet || type == kTypeDrawer;
        spec.stay_on_top = (w.flags & kStaysOnTop) != 0;
        spec.appbar             = w.is_appbar();
        spec.appbar_takes_focus = w.appbar.takes_focus;
        // The window of the Window it belongs to, while that one is up; else the main window's.
        spec.independent = w.independent;
        if (!w.independent && w.owner)
            if (NativeWin* o = win_for(*w.owner))
                spec.owner = o->child.get();
        nw->child = g_ws->create_child(spec);
        if (!nw->child)
        {
            dil::log_info("dil", "cannot make a window for Window \"%s\"", w.title.c_str());
            return nw->session;
        }
        nw->win = &nw->child->window();
        dil::log_info("dil", "Window \"%s\" opened, %dx%d px", w.title.c_str(), nw->win->fb_w, nw->win->fb_h);
        nw->win->session = nw->session;
        nw->stale = true;
        nw->shown = false;
        // What the .dil declared, not the size a remembered Window comes back at: that one is not a rewrite of it.
        nw->declared_w = (float)(w.width > 0 ? w.width : 640);
        nw->declared_h = (float)(w.height > 0 ? w.height : 480);
        if (const dil::Item* r = w.root)
        {
            const float main = dil::desktop::scale() > 0.0f ? dil::desktop::scale() : 1.0f;
            if (r->w_mode == dil::SizeMode::Affine && r->w_frac == 0.0f && r->w_off > 0.0f)
                nw->declared_w = r->w_off / main;
            if (r->h_mode == dil::SizeMode::Affine && r->h_frac == 0.0f && r->h_off > 0.0f)
                nw->declared_h = r->h_off / main;
        }
        nw->pending = w.is_appbar() ? kWantDock : 0;
        apply_limits(*nw, w);
        report(*nw);
    }
    return nw->session;
}

void win_close(dil::WindowState& w)
{
    NativeWin* nw = win_for(w);
    if (!nw)
        return;
    if (nw->win && nw->held)
    {
        dil::input::cancel(now_seconds(), nw->session);
        nw->held = 0;
    }
    nw->child.reset();
    nw->win   = nullptr;
    nw->shown = false;
}

void win_changed(dil::WindowState& w, char what)
{
    NativeWin* nw = win_for(w);
    if (!nw || !nw->child)
        return;
    switch (what)
    {
    case 't': nw->child->set_title(w.title); return;
    case 'x': nw->pending |= kWantX; break;
    case 'y': nw->pending |= kWantY; break;
    case 'w': nw->pending |= kWantW; break;
    case 'h': nw->pending |= kWantH; break;
    case 'V': nw->pending |= kWantVis; break;
    case 'r': nw->pending |= kWantRaise; break;
    case 'a': nw->pending |= kWantFocus; break;
    case 'l': nw->pending |= kWantLower; break;
    case 'm': case 'n': case 'M': case 'N': nw->pending |= kWantLimits; break;
    case 'B': case 'F': nw->pending |= kWantDock; break;   // an AppBarWindow's dock, its hideForFullScreen
    default: return;
    }
}

// An AppBarWindow: docked by the layer, and what it says written back to the control. True: docked, so its
// x, y, width and height are the dock's and not the .dil's.
bool apply_dock(NativeWin& nw, dil::WindowState& w)
{
    if (!w.docked())
        return false;
    const float k = dp_to_logical();
    int x = 0, y = 0, ww = 0, hh = 0;
    bool full = false;
    if (!nw.child->dock(w.appbar.edge, std::max(1, (int)lroundf(w.appbar.thickness * k)), w.appbar.hide_for_full,
                        w.appbar.screen, x, y, ww, hh, full))
        return false;
    nw.dock_k = k;
    w.appbar.full_app = full;
    w.appbar.docked_x = (int)lroundf((float)x / k);
    w.appbar.docked_y = (int)lroundf((float)y / k);
    w.appbar.docked_w = (int)lroundf((float)ww / k);
    w.appbar.docked_h = (int)lroundf((float)hh / k);
    if (w.appbar.changed && w.ctx)
        w.appbar.changed(w.ctx);
    return true;
}

// A Window's size limits in logical px, onto its window.
void apply_limits(NativeWin& nw, const dil::WindowState& w)
{
    const float k  = dp_to_logical();
    auto        px = [k](int dp) { return dp > 0 ? std::max(1, (int)lroundf((float)dp * k)) : 0; };
    nw.child->set_size_limits(px(w.min_width), px(w.min_height), px(w.max_width), px(w.max_height));
}

// The Window's state is going: its record goes with it, once no frame is
// walking the list (reap_native_windows()). Left, it pointed at the freed state.
void win_forget(dil::WindowState& w)
{
    NativeWin* nw = win_for(w);
    if (!nw)
        return;
    if (nw->win && nw->held)
    {
        dil::input::cancel(now_seconds(), nw->session);
        nw->held = 0;
    }
    nw->child.reset();
    nw->win   = nullptr;
    nw->shown = false;
    nw->w     = nullptr;
    nw->dead  = true;
}

// Whether `w`'s tree is the host's to lay out (dil::WindowHost::lays_out): its window is up and has a size --
// laid out by the app's lay_out_other_windows() and draw_windows() -- or is minimised, whose tree keeps the size
// it had, as for a minimised window (as dil_desktop_win32.cpp's). The runtime lays out the rest: hidden,
// or made and not drawn yet.
bool win_lays_out(const dil::WindowState& w)
{
    const NativeWin* nw = win_for(w);
    if (!w.visible || !nw || nw->dead || !nw->child || !nw->win)
        return false;
    return nw->win->suspended || (nw->win->fb_w > 0 && nw->win->fb_h > 0);
}

// The scale it is drawn at, once it has a window; 0 before: the frame's.
float win_scale_for(const dil::WindowState& w)
{
    const NativeWin* nw = win_for(w);
    return nw && nw->child && nw->win ? native_scale(*nw) : 0.0f;
}

const dil::WindowHost kWindowHost = { &win_open, &win_close, &win_forget, &win_lays_out, &win_scale_for };

//-----------------------------------------------------------------------------
// Popups (a layer that can place them: the Mac)
//-----------------------------------------------------------------------------

dil::input::Session* pop_open(dil::Popup& p)
{
    NativeWin* nw = new NativeWin();
    nw->kind    = NativeWin::Kind::Popup;
    nw->popup   = &p;
    nw->session = dil::input::new_session();
    nw->root.reset(new dil::ItemContainer());
    g_wins.push_back(nw);
    dirty();
    return nw->session;
}

// Its window goes now; the rest waits for reap_native_windows(), since this may run inside a frame of a host
// walking the list.
void pop_close(dil::Popup& p)
{
    for (NativeWin* nw : g_wins)
        if (nw->kind == NativeWin::Kind::Popup && nw->popup == &p && !nw->dead)
        {
            if (nw->held)
            {
                dil::input::cancel(now_seconds(), nw->session);
                nw->held = 0;
            }
            nw->child.reset();
            nw->win   = nullptr;
            nw->popup = nullptr;
            nw->dead  = true;
        }
    dirty();
}

bool pop_work_area(const void* session, const dil::Rect* at, dil::Rect& out)
{
    bool found = false;
    NativeWin* owner = win_for_session(session, found);
    if (!found || !g_ws || (owner && !owner->child))
        return false;
    return g_ws->work_area(owner ? owner->child.get() : nullptr, at, out);
}

dil::PopupHost g_popup_host = { &pop_open, &pop_close, &pop_work_area };

void prepare_popup(NativeWin& nw)
{
    dil::Popup* const p = nw.popup;
    if (!p || !p->opened() || !g_ws)
        return;
    bool found = false;
    NativeWin* owner = win_for_session(p->owner_session(), found);
    const dil::Rect f = p->window_frame();
    if (!found || (owner && !owner->child) || f.w <= 0.0f || f.h <= 0.0f)
        return;
    PopupSpec spec;
    spec.owner   = owner ? owner->child.get() : nullptr;
    spec.frame   = f;
    spec.pad     = p->window_pad();
    spec.passive = p->passive;
    if (!nw.child)
    {
        nw.child = g_ws->create_popup(spec);
        if (!nw.child)
            return;
        nw.win          = &nw.child->window();
        nw.win->session = nw.session;
        nw.stale        = true;
        nw.shown        = false;
        return;
    }
    g_ws->place_popup(*nw.child, spec);
    if (nw.win->remapped)
    {
        nw.win->remapped = false;
        nw.stale         = true;
        dirty();
    }
}

uint64_t hash_bytes(uint64_t h, const void* data, size_t n)
{
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < n; ++i)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

} // namespace

void install_window_elements(Windowing* ws, float (*scale)(), void (*dirty_fn)())
{
    g_ws         = ws;
    g_main_scale = scale;
    g_dirty      = dirty_fn;
    set_session_blocked([](const dil::input::Session* s) {
        bool found = false;
        const NativeWin* nw = win_for_session(s, found);
        return found && (nw ? input_blocked(*nw) : any_modal_open());
    });
    dil::set_window_host(&kWindowHost);
    dil::set_window_hook(&win_changed);
    if (ws && ws->popups())
    {
        g_popup_host.see_through = ws->popups_see_through();
        dil::set_popup_host(&g_popup_host);
    }
}

bool popups_see_through()
{
    return g_ws && g_ws->popups_see_through();
}

const std::vector<NativeWin*>& native_windows() { return g_wins; }

void reap_native_windows()
{
    for (size_t i = g_wins.size(); i-- > 0;)
    {
        NativeWin* nw = g_wins[i];
        if (!nw->dead)
            continue;
        dil::input::delete_session(nw->session);
        g_wins.erase(g_wins.begin() + (std::ptrdiff_t)i);
        delete nw;
    }
}

float native_scale(const NativeWin& nw)
{
    // A popup is drawn at the scale of the window it was opened from.
    if (nw.kind == NativeWin::Kind::Popup)
    {
        bool found = false;
        const NativeWin* o = nw.popup ? win_for_session(nw.popup->owner_session(), found) : nullptr;
        return o && o->kind == NativeWin::Kind::Window ? native_scale(*o) : dil::desktop::scale();
    }
    if (!nw.win)
        return dil::desktop::scale();
    return dil::desktop::scale() * nw.win->scale / main_scale();
}

bool native_window_size_pending(const NativeWin& nw)
{
    if (nw.dead || nw.kind != NativeWin::Kind::Window || !nw.w || !nw.child || nw.w->docked())
        return false;
    if (nw.pending & (kWantX | kWantY | kWantW | kWantH))
        return true;
    const dil::Item* r = nw.w->root;
    if (!r)
        return false;
    const float main = dil::desktop::scale() > 0.0f ? dil::desktop::scale() : 1.0f;
    if (r->w_mode == dil::SizeMode::Affine && r->w_frac == 0.0f && r->w_off > 0.0f &&
        fabsf(r->w_off / main - nw.declared_w) > 0.5f)
        return true;
    return r->h_mode == dil::SizeMode::Affine && r->h_frac == 0.0f && r->h_off > 0.0f &&
           fabsf(r->h_off / main - nw.declared_h) > 0.5f;
}

void prepare_native_window(NativeWin& nw)
{
    if (nw.dead)
        return;
    if (nw.kind == NativeWin::Kind::Popup)
    {
        prepare_popup(nw);
        return;
    }
    if (!nw.w || !nw.child)
        return;
    dil::WindowState& w = *nw.w;
    // The window closed itself (its close button): ask the .dil, whose onClosing may keep it up. One a modal
    // Window blocks does not close, as a disabled owner on Windows does not: kept, the ask would be carried
    // out when the modal one went.
    if (nw.win->close_requested)
    {
        nw.win->close_requested = false;
        if (w.close_request && !input_blocked(nw))
            w.close_request(w.ctx);
        return;
    }
    // Its own width and height written again by the .dil: what the window is.
    if (const dil::Item* r = w.root)
    {
        const float main = dil::desktop::scale() > 0.0f ? dil::desktop::scale() : 1.0f;
        if (r->w_mode == dil::SizeMode::Affine && r->w_frac == 0.0f && r->w_off > 0.0f)
        {
            const float dw = r->w_off / main;
            if (fabsf(dw - nw.declared_w) > 0.5f) { nw.declared_w = dw; w.width = (int)lroundf(dw); nw.pending |= kWantW; }
        }
        if (r->h_mode == dil::SizeMode::Affine && r->h_frac == 0.0f && r->h_off > 0.0f)
        {
            const float dh = r->h_off / main;
            if (fabsf(dh - nw.declared_h) > 0.5f) { nw.declared_h = dh; w.height = (int)lroundf(dh); nw.pending |= kWantH; }
        }
    }
    if (w.is_appbar() && (nw.child->dock_stale() || (nw.dock_k > 0.0f && fabsf(dp_to_logical() - nw.dock_k) > 1e-4f)))
        nw.pending |= kWantDock;
    // The scale moved under it with no move and no resize (Theme.desktopScale written: an app's zoom setting).
    // The window keeps its pixels, which are other dp now: told to the .dil below, and held to its limits,
    // which are dp. (Not yet compiled or run on Linux or macOS.)
    const bool rescaled = nw.shown && nw.reported_scale > 0.0f && fabsf(native_scale(nw) - nw.reported_scale) > 0.0005f;
    if (rescaled && (w.min_width | w.min_height | w.max_width | w.max_height))
        nw.pending |= kWantLimits;
    const uint32_t want = nw.pending;
    nw.pending = 0;
    // What the window system did to it (a drag, its first size on screen), told to the .dil -- but not over a
    // place or size the .dil has just written: reported now, the window's old size went into w.width and the
    // resize below put the window back at it (a Window reopened after its width binding moved kept its old
    // size for good: Maczee's apps menu after a layout change, 2026-12-04). The report after it says what it got.
    if ((nw.win->resized || rescaled) && !(want & (kWantX | kWantY | kWantW | kWantH)))
        report(nw);
    if (!want)
        return;
    const float k = dp_to_logical();
    if (want & kWantVis)
        apply_visibility(nw, w.visibility);
    // Docked, a bar is where its dock puts it: the .dil's x, y, width and height are not heard.
    bool docked = w.docked() && w.appbar.docked_w > 0;
    if (want & kWantDock)
        docked = apply_dock(nw, w);
    if (!docked && (want & (kWantW | kWantH)) && !nw.win->fullscreen && !nw.win->maximised)
        nw.child->resize(std::max(1, (int)lroundf((float)(w.width > 0 ? w.width : 1) * k)),
                         std::max(1, (int)lroundf((float)(w.height > 0 ? w.height : 1) * k)));
    if ((want & (kWantX | kWantY)) && !docked)
        nw.child->move((int)lroundf((float)w.x * k), (int)lroundf((float)w.y * k));
    if (want & (kWantRaise | kWantFocus))
        nw.child->raise();
    if (want & kWantLimits)
        apply_limits(nw, w);
    report(nw);
}

void feed_native_window(NativeWin& nw, double t)
{
    if (!nw.win)
        return;
    Window& W = *nw.win;
    if (W.pointer_left)
    {
        W.pointer_left = false;
        if (nw.hovering)
        {
            dil::input::leave(t, nw.session);
            nw.hovering = false;
        }
    }
    // A modal Window blocks it: its presses are not heard until that one is gone.
    if (input_blocked(nw))
        W.in.changes.clear();
    feed_pointer(W.in, nw.held, nw.at, nw.hovering, t, nw.session);
    // The window's own copy, as the main window's is kept (dil_app_linux.cpp): the Wayland host asks
    // it whether the button is still down before it starts a drag out (drag_out_start()), and for a
    // Window element's it was never set -- no row could be dragged out of one (Filo's every window).
    W.held = nw.held;
}

bool native_window_changed(NativeWin& nw, const dil::DrawList& dl)
{
    uint64_t h = 1469598103934665603ull;
    const int fw = nw.win ? nw.win->fb_w : 0, fh = nw.win ? nw.win->fb_h : 0;
    h = hash_bytes(h, &fw, sizeof fw);
    h = hash_bytes(h, &fh, sizeof fh);
    h = dil::desktop::hash_draw_list(h, dl);
    // A picture rewritten in place -- an AnimatedImage's next frame, a video
    // frame -- keeps its name and its quad: only its version says it moved
    // (review 2026-11-04: such a Window showed the first frame for good).
    for (const dil::DrawCmd& c : dl.commands())
    {
        const uint32_t v = dil::texture_version(c.tex);
        h = hash_bytes(h, &v, sizeof v);
    }
    for (const dil::CustomEffect& ce : dl.customs())
        for (dil::TextureId t : ce.tex)
        {
            const uint32_t v = dil::texture_version(t);
            h = hash_bytes(h, &v, sizeof v);
        }
    // (Pass 0 is the screen, which every list has: a layer is a pass past it.)
    const bool effects = dl.passes().size() > 1 || !dl.customs().empty();
    // What the screen shows of it is not the frame drawn last (X11: exposed, or mapped again; the main
    // window's is taken by its host's frame): drawn again though nothing in it changed. Nothing read
    // this for a Window's window or a popup's, and where the server keeps no contents an unchanged
    // one stayed as the server left it.
    if (nw.win && nw.win->uncovered)
    {
        nw.win->uncovered = false;
        nw.stale          = true;
    }
    if (!nw.stale && !effects && h == nw.drawn)
        return false;
    nw.drawn = h;
    nw.stale = false;
    return true;
}

void native_window_presented(NativeWin& nw)
{
    if (nw.shown || !nw.child)
        return;
    nw.shown = true;
    // The app's last word on where it goes, before anyone sees it there.
    if (nw.kind == NativeWin::Kind::Window && nw.w)
        dil::windows::before_first_show(*nw.w, nw.child->native_handle());
    nw.child->show();
    if (nw.kind == NativeWin::Kind::Popup)
        return;
    if (nw.w)
    {
        apply_visibility(nw, nw.w->visibility);
        // Maximised, full screen or minimised was just asked for and the window system has not answered: reporting
        // the window as it still is would write "normal" over what the app asked. Its answer is reported.
        if (nw.w->visibility != 2)
            return;
    }
    report(nw);
}

bool any_modal_open()
{
    return dil::windows::blocked(dil::main_window());
}

bool input_blocked(const NativeWin& nw)
{
    if (nw.kind == NativeWin::Kind::Window)
        return nw.w && dil::windows::blocked(*nw.w);
    // A popup: as the window it was opened from.
    bool found = false;
    const NativeWin* o = nw.popup ? win_for_session(nw.popup->owner_session(), found) : nullptr;
    if (!found)
        return false;
    return o ? input_blocked(*o) : any_modal_open();
}

void sync_active(const Window& main)
{
    // A Window element's first: on Wayland the main window counts as active while *any* window of the app
    // has the keyboard (that is what "the app is active" hangs on there), so asked first it hid them all --
    // dil::windows::active() never named a Window, and nothing could tell which was in use.
    for (const NativeWin* nw : g_wins)
        if (nw->kind == NativeWin::Kind::Window && !nw->dead && nw->win && nw->w && nw->win->active)
        {
            dil::windows::activated(nw->w);
            return;
        }
    if (main.active)
    {
        dil::windows::activated(&dil::main_window());
        return;
    }
    // The app lost the keyboard to another's: menus open in windows of their own close, as a native one
    // does (a press outside every window of ours is one no frame of ours sees).
    if (dil::windows::app_active())
        dismiss_popup_windows();
    dil::windows::activated(nullptr);
}

NativeWin* native_window_of(const Child* child)
{
    for (NativeWin* nw : g_wins)
        if (child && nw->child.get() == child)
            return nw;
    return nullptr;
}

void dismiss_popup_windows()
{
    dil::popup_dismiss_windows();
}

} // namespace host
} // namespace desktop
} // namespace dil
