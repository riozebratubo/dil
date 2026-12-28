// DIL - windows as values (dil_window.h), and dil::windows, the registry that looks across them
// (dil_windows.h): one file, since the registry is the list kept here.
#include "dil/runtime/dil_window.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_flick.h"
#include "dil/runtime/dil_screen.h"
#include "dil/runtime/dil_settings.h"
#include "dil/runtime/dil_windows.h"

#include <stdint.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <vector>

namespace dil {

namespace {

WindowState               g_main;
std::vector<WindowState*> g_windows;
void (*g_hook)(WindowState&, char) = nullptr;
const WindowHost* g_host = nullptr;

// Destroyed Windows' roots no Item has been made at since (dil.h), and what
// a value naming one reads and writes: nothing's window.
std::vector<const Item*> g_gone;
WindowState              g_none;

// dil::windows': its revision and listener, and focus as the host last said it.
uint32_t           g_all_rev    = 1;
uint32_t           g_shown_seq  = 0;
void             (*g_listener)(uint32_t) = nullptr;
const WindowState* g_active     = &g_main;
// windows::by_use(): the Windows that had the keyboard, the latest first.
std::vector<const WindowState*> g_used;
void forget_use(const WindowState* w)
{
    for (size_t i = g_used.size(); i-- > 0;)
        if (g_used[i] == w)
            g_used.erase(g_used.begin() + (long)i);
}
bool               g_app_active = true;

void changed(WindowState& w, char what)
{
    ++w.revision;
    if (g_hook)
        g_hook(w, what);
    windows::touch();
    want_next_frame();
}

} // namespace

WindowState& main_window()
{
    return g_main;
}

namespace {
void root_reborn(const Item* it)
{
    g_gone.erase(std::remove(g_gone.begin(), g_gone.end(), it), g_gone.end());
    g_window_roots_gone = !g_gone.empty();
}
} // namespace

WindowState& window_of(const Item* it)
{
    // A Window value kept past its Window: freed, or another's now -- not walked.
    if (g_window_roots_gone && std::find(g_gone.begin(), g_gone.end(), it) != g_gone.end())
        return g_none;
    for (const Item* p = it; p; p = p->parent)
        for (WindowState* w : g_windows)
            if (w->root == p)
                return *w;
    return g_main;
}

namespace {
// window_of() for set_window_of_hook(): null for the app's own.
const WindowState* window_of_or_null(const Item* it)
{
    WindowState& w = window_of(it);
    return &w == &g_main ? nullptr : &w;
}

// For set_window_active_hook(): whether that window (null: the app's own) has
// the keyboard, and the app the system's.
//
// An AppBarWindow that never takes the keyboard (appbar.takes_focus off: a
// taskbar, whose clicks must leave the app in front where it is) is never
// active, so the rule would keep every tip of it away -- an app's bars showed
// none (2026-11-25). Windows' own taskbar shows its tips on hover alone, and
// so does such a bar: the pointer is only over it when nothing covers it.
bool window_active(const WindowState* w)
{
    if (w && w->is_appbar() && !w->appbar.takes_focus)
        return true;
    return g_app_active && (w ? w : &g_main) == g_active;
}
} // namespace

void register_window(WindowState& w)
{
    if (std::find(g_windows.begin(), g_windows.end(), &w) == g_windows.end())
    {
        g_windows.push_back(&w);
        ++w.revision;
    }
    if (w.root && g_window_roots_gone)
        root_reborn(w.root);
    set_window_of_hook(&window_of_or_null);
    set_window_active_hook(&window_active);
    set_unhosted_windows_layout(&lay_out_unhosted_windows);
    windows::touch();
}

void unregister_window(WindowState& w)
{
    g_windows.erase(std::remove(g_windows.begin(), g_windows.end(), &w), g_windows.end());
    if (w.root && std::find(g_gone.begin(), g_gone.end(), w.root) == g_gone.end())
    {
        g_gone.push_back(w.root);
        g_window_roots_gone  = true;
        g_window_root_reborn = &root_reborn;
    }
    // Nothing goes on naming it: what belonged to it is the app's now.
    for (WindowState* o : g_windows)
        if (o->owner == &w)
            o->owner = nullptr;
    if (g_active == &w)
        g_active = &g_main;
    forget_use(&w);
    windows::touch();
}

double window_read(const Item* it, char what)
{
    const WindowState& w    = window_of(it);
    const bool         main = &w == &g_main;
    switch (what)
    {
    case 'x': return w.x;
    case 'y': return w.y;
    case 'w': return main && w.width <= 0 ? (double)screen::metrics().width : w.width;
    case 'h': return main && w.height <= 0 ? (double)screen::metrics().height : w.height;
    case 'V':
        // The app's own follows what was last asked of the platform.
        if (main)
            return platform::full_screen() ? 5 : (w.visibility == 5 ? 2 : w.visibility);
        return w.visibility;
    case 'v': return main ? 1.0 : (w.visible ? 1.0 : 0.0);
    default:  return 0.0;
    }
}

std::string window_title(const Item* it)
{
    return window_of(it).title;
}

void window_set(const Item* it, char what, double v)
{
    WindowState& w = window_of(it);
    if (&w == &g_none)
        return;
    // Saturated: a NaN or a value past an int (a script's x = 1e300) was an
    // undefined cast.
    const int    n = sat_i(v);
    switch (what)
    {
    case 'x': if (w.x == n && w.placed) return; w.x = n; w.placed = true; break;
    case 'y': if (w.y == n && w.placed) return; w.y = n; w.placed = true; break;
    case 'w': if (w.width == n) return; w.width = n; break;
    case 'h': if (w.height == n) return; w.height = n; break;
    case 'V':
        if (w.visibility == n)
            return;
        w.visibility = n;
        if (&w == &g_main)
            platform::set_full_screen(n == 5);
        break;
    case 'v':
        if (w.visible == (v != 0.0))
            return;
        w.visible = v != 0.0;
        break;
    case 'm': if (w.min_width == n) return;  w.min_width = n;  break;
    case 'n': if (w.min_height == n) return; w.min_height = n; break;
    case 'M': if (w.max_width == n) return;  w.max_width = n;  break;
    case 'N': if (w.max_height == n) return; w.max_height = n; break;
    default:
        return;
    }
    changed(w, what);
}

namespace {
bool (*g_close_query)(void* self) = nullptr;
void* g_close_query_self          = nullptr;
bool (*g_close_action)()          = nullptr;
} // namespace

void app_close_query_set(bool (*refuses)(void* self), void* self)
{
    g_close_query      = refuses;
    g_close_query_self = self;
}

void app_close_query_forget(void* self)
{
    if (g_close_query_self != self)
        return;
    g_close_query      = nullptr;
    g_close_query_self = nullptr;
}

bool app_close_allowed() { return !g_close_query || !g_close_query(g_close_query_self); }

void app_close_action_set(bool (*act)()) { g_close_action = act; }

bool app_close() { return app_close_allowed() && g_close_action && g_close_action(); }

void window_set_title(const Item* it, const std::string& t)
{
    WindowState& w = window_of(it);
    if (&w == &g_none)
        return;
    if (w.title == t)
        return;
    w.title = t;
    changed(w, 't');
}

void window_request(const Item* it, char what)
{
    WindowState& w = window_of(it);
    if (&w == &g_none)
        return;
    if (g_hook)
        g_hook(w, what);
    want_next_frame();
}

void window_moved(WindowState& w, int x, int y, int width, int height, int visibility)
{
    if (w.x == x && w.y == y && w.width == width && w.height == height && w.visibility == visibility)
        return;
    w.x          = x;
    w.y          = y;
    w.width      = width;
    w.height     = height;
    w.visibility = visibility;
    if (visibility == 2)
    {
        w.normal_x   = x;
        w.normal_y   = y;
        w.normal_w   = width;
        w.normal_h   = height;
        w.has_normal = true;
    }
    if (visibility == 2 || visibility == 4)
        w.normal_max = visibility == 4;
    ++w.revision;
    windows::touch();
    want_next_frame();
}

uint32_t window_revision(const Item* it)
{
    const WindowState& w = window_of(it);
    if (&w == &g_none)
        return 0u;
    // The app's own is as big as the screen, which turns under it.
    if (&w == &g_main)
        return w.revision + screen::version() * 7919u + (platform::full_screen() ? 1u : 0u);
    // Which window it is, too: an item whose window is registered after a
    // binding read it (one a statement created) reads another window then,
    // whose count may be the one the app's had.
    return w.revision * 2654435761u + (uint32_t)((uintptr_t)&w >> 4) * 40503u + 1u;
}

double through_read(const Item* it, char what)
{
    if (!it)
        return 0.0;
    switch (what)
    {
    case 'x': return it->frame.x - (it->parent ? it->parent->frame.x : 0.0f);
    case 'y': return it->frame.y - (it->parent ? it->parent->frame.y : 0.0f);
    case 'w': return it->frame.w;
    case 'h': return it->frame.h;
    case 'v': return it->effective_visible() ? 1.0 : 0.0;
    case 'o': return it->opacity;
    default:  break;
    }
    // A Flickable's (a ListView, a ScrollView): where its content is and what
    // it is doing -- what a collapsing app bar follows.
    // Anything else reads 0 (false).
    const Flickable* f = const_cast<Item*>(it)->as_flickable();
    if (!f)
        return 0.0;
    switch (what)
    {
    case 'C': return f->content_y();
    case 'K': return f->content_size().h;
    case 'd': return f->dragging_v() ? 1.0 : 0.0;
    case 'm': return f->moving_v() ? 1.0 : 0.0;
    case 'b': return f->at_y_beginning() ? 1.0 : 0.0;
    case 'P': return f->pull_px();
    case 'Q': return (double)f->refresh_count();
    case 'R': return f->refreshing ? 1.0 : 0.0;
    default:  return 0.0;
    }
}

void set_window_hook(void (*hook)(WindowState& w, char what))
{
    g_hook = hook;
}

void set_window_host(const WindowHost* host)
{
    g_host = host;
}

const WindowHost* window_host()
{
    return g_host;
}

// A Window nothing else laid out read as a window of no size: its root's
// frame 0x0 until its own window drew a frame, so `width: win.width - 36` was
// -36, a wrapped Text measured at that width a word a line, and a dialog that
// sized itself to its fields asked to be taller than the screen (an app's pin
// Options, 2026-11-30). Laid out here instead, hidden or not yet drawn, at
// the size its window will have; that window lays it out again on its first
// frame, at its real size and scale.
namespace {
// `own_scale`: at its monitor's scale (the host's scale_for), as it opens;
// otherwise at the frame's. A hidden one is laid out at the frame's: the
// generated layout keeps one LayoutEnv a component, and a Window written in a
// screen's component, laid out at another monitor's scale every marked frame
// it stays hidden, had that whole component measured again each time (review
// 2026-11-30). Its window lays it out at its own scale when it is shown.
void lay_out_window_at(const Ctx& c, WindowState& w, bool own_scale)
{
    if (!w.root || w.docked())
        return;
    Rect r = c.bounds;
    Ctx  wc = c;
    if (g_host)
    {
        float s = own_scale && g_host->scale_for ? g_host->scale_for(w) : 0.0f;
        if (s <= 0.0f)
            s = c.scale > 0.0f ? c.scale : 1.0f;
        const int wd = w.width > 0 ? w.width : 640;
        const int ht = w.height > 0 ? w.height : 480;
        r        = Rect{ 0.0f, 0.0f, (float)wd * s, (float)ht * s };
        wc.scale = s;
        // In window pixels, as the host lays its windows out: a pass at
        // another px is another LayoutEnv, and everything measured again.
        wc.px = 1.0f;
    }
    wc.bounds = r;
    set_display(r);
    const_cast<Item*>(w.root)->arrange_to(wc, r);
    set_display(c.bounds);
}
} // namespace

void lay_out_window(const Ctx& c, WindowState& w)
{
    lay_out_window_at(c, w, true);
}

void lay_out_unhosted_windows(const Ctx& c)
{
    // By index: arranging runs no handler, but a list walked by reference
    // is not one to trust across a call out.
    for (size_t i = 0; i < g_windows.size(); ++i)
    {
        WindowState* const w = g_windows[i];
        if (!w || !w->root)
            continue;
        const bool hosts = g_host && (g_host->lays_out ? g_host->lays_out(*w) : w->visible);
        // Without a host (a phone), one that is up is the screen's own layer.
        if (hosts || (!g_host && w->visible))
            continue;
        lay_out_window_at(c, *w, false);
    }
}

namespace {
std::map<const void*, std::unique_ptr<WindowState>>& owned()
{
    static std::map<const void*, std::unique_ptr<WindowState>> m;
    return m;
}
} // namespace

WindowState& window_state_for(const void* owner)
{
    std::unique_ptr<WindowState>& w = owned()[owner];
    if (!w)
        w = std::make_unique<WindowState>();
    return *w;
}

void window_went_down(WindowState& w)
{
    if (!w.visible)
        return;
    windows::save(w);
    w.visible = false;
    ++w.revision;
    if (g_host && g_host->close)
        g_host->close(w);
    if (g_active == &w)
        g_active = &g_main;
    // What belongs to it goes down with it, as an owned window goes with its
    // owner: hidden, not asked -- its owner going is not its own close.
    for (WindowState* o : g_windows)
        if (o->owner == &w && !o->independent && o->visible && o->ask)
            o->ask(o->ctx, windows::kHide);
    windows::touch();
    want_next_frame();
}

void window_state_drop(const void* owner)
{
    auto it = owned().find(owner);
    if (it == owned().end())
        return;
    window_went_down(*it->second);
    if (g_host && g_host->forget)
        g_host->forget(*it->second);
    unregister_window(*it->second);
    owned().erase(it);
}

int window_count()
{
    return (int)g_windows.size();
}

WindowState* window_at(int i)
{
    return i >= 0 && i < (int)g_windows.size() ? g_windows[(size_t)i] : nullptr;
}

//-----------------------------------------------------------------------------
// dil::windows
//-----------------------------------------------------------------------------

namespace windows {

namespace {

// Whether `w` belongs to `owner`, at any remove.
bool belongs_to(const WindowState* w, const WindowState* owner)
{
    for (int guard = 0; w && guard < 64; ++guard)
    {
        if (w->independent)
            return false;
        w = w->owner;
        if (w == owner)
            return true;
    }
    return false;
}

bool up(const Item* window)
{
    const WindowState* w = state_of(window);
    return w && w->visible;
}

std::string key(const WindowState& w, const char* what)
{
    return "dil.window." + w.remember + "." + what;
}

} // namespace

uint32_t revision()
{
    return g_all_rev;
}

void set_listener(void (*fn)(uint32_t))
{
    g_listener = fn;
    if (fn)
        fn(g_all_rev);
}

void touch()
{
    ++g_all_rev;
    if (g_listener)
        g_listener(g_all_rev);
}

std::vector<Item*> all()
{
    std::vector<Item*> out;
    for (WindowState* w : g_windows)
        if (w->root)
            out.push_back(const_cast<Item*>(w->root));
    return out;
}

std::vector<Item*> shown()
{
    std::vector<Item*> out;
    for (WindowState* w : g_windows)
        if (w->root && w->visible)
            out.push_back(const_cast<Item*>(w->root));
    return out;
}

int count()
{
    int n = 0;
    for (WindowState* w : g_windows)
        if (w->root && w->visible)
            ++n;
    return n;
}

WindowState* state_of(const Item* window)
{
    if (!window)
        return nullptr;
    for (WindowState* w : g_windows)
        if (w->root == window)
            return w;
    return nullptr;
}

Item* item_of(const WindowState* w)
{
    return w && w != &g_main ? const_cast<Item*>(w->root) : nullptr;
}

Item* find(const std::string& title)
{
    for (WindowState* w : g_windows)
        if (w->root && w->title == title)
            return const_cast<Item*>(w->root);
    return nullptr;
}

std::vector<Item*> by_use()
{
    std::vector<Item*> out;
    for (const WindowState* w : g_used)
        if (Item* const it = item_of(w))
            out.push_back(it);
    return out;
}

void activated(const WindowState* w)
{
    const bool app = w != nullptr;
    if (!w)
        w = g_active;   // the one that had it is the one it comes back to
    if (app && w != &g_main && (g_used.empty() || g_used.front() != w))
    {
        forget_use(w);
        g_used.insert(g_used.begin(), w);
    }
    if (w == g_active && app == g_app_active)
        return;
    g_active     = w;
    g_app_active = app;
    touch();
    want_next_frame();
}

Item* active()
{
    return g_app_active ? item_of(g_active) : nullptr;
}

bool app_active()
{
    return g_app_active;
}

void set_owner(WindowState& w, WindowState* owner, bool independent)
{
    // One that is not up is not there to own it (its window would be the app's, and its going would
    // take this one down after the fact).
    if (owner == &g_main || owner == &w || belongs_to(owner, &w) || (owner && !owner->visible))
        owner = nullptr;
    if (independent)
        owner = nullptr;
    if (w.owner == owner && w.independent == independent)
        return;
    w.owner       = owner;
    w.independent = independent;
    ++w.revision;
    touch();
}

Item* owner(const Item* window)
{
    const WindowState* w = state_of(window);
    return w ? item_of(w->owner) : nullptr;
}

bool independent(const Item* window)
{
    const WindowState* w = state_of(window);
    return w && w->independent;
}

void opened(WindowState& w)
{
    w.shown_seq = ++g_shown_seq;
}

namespace {
// The top of the hierarchy `w` is in: the independent window it belongs to, or the app's own.
const WindowState* top_of(const WindowState* w)
{
    for (int guard = 0; w && guard < 64; ++guard)
    {
        if (w->independent)
            return w;
        if (!w->owner)
            break;
        w = w->owner;
    }
    return &g_main;
}
} // namespace

std::vector<WindowState*> blocked_by(const WindowState& m)
{
    std::vector<WindowState*> out;
    if (!m.visible || m.modality == 0)
        return out;
    // WindowModal: its own hierarchy -- the windows it belongs to, and their others ("its parent
    // window, all grandparent windows, and all siblings of its parent and grandparent windows").
    // ApplicationModal: every window.
    const WindowState* top = top_of(&m);
    if (m.modality != 1 || top == &g_main)
        out.push_back(&g_main);
    for (WindowState* o : g_windows)
        if (o != &m && !belongs_to(o, &m) && (m.modality != 1 || top_of(o) == top))
            out.push_back(o);
    return out;
}

bool blocked(const WindowState& w)
{
    return blocker(w) != nullptr;
}

namespace {
// Whether `w` is in blocked_by(m), asked of the one window: blocker() built
// every modal window's whole list for each question, per input event
// (review 2026-11-21 A2). `w` is the app's own or a registered one.
bool blocks(const WindowState& m, const WindowState& w)
{
    if (!m.visible || m.modality == 0)
        return false;
    const WindowState* top = top_of(&m);
    if (&w == &g_main)
        return m.modality != 1 || top == &g_main;
    return &w != &m && !belongs_to(&w, &m) && (m.modality != 1 || top_of(&w) == top);
}
} // namespace

WindowState* blocker(const WindowState& w)
{
    // Only the app's own and the registered ones are in anyone's list.
    if (&w != &g_main && std::find(g_windows.begin(), g_windows.end(), &w) == g_windows.end())
        return nullptr;
    // The modal ones up, newest first.
    std::vector<WindowState*> modal;
    for (WindowState* m : g_windows)
        if (m->visible && m->modality != 0)
            modal.push_back(m);
    if (modal.empty())
        return nullptr;
    std::sort(modal.begin(), modal.end(),
              [](const WindowState* a, const WindowState* b) { return a->shown_seq > b->shown_seq; });
    for (WindowState* m : modal)
    {
        if (m == &w || belongs_to(&w, m))
            return nullptr;
        if (blocks(*m, w))
            return m;
    }
    return nullptr;
}

bool ask(const Item* window, int what)
{
    WindowState* w = state_of(window);
    if (!w || !w->ask)
        return false;
    w->ask(w->ctx, what);
    want_next_frame();
    return true;
}

void raise(const Item* window)
{
    if (up(window))
        window_request(window, 'r');
}

void activate(const Item* window)
{
    if (up(window))
        window_request(window, 'a');
}

void lower(const Item* window)
{
    if (up(window))
        window_request(window, 'l');
}

void close_all()
{
    for (Item* it : shown())
        ask(it, kClose);
}

void hide_all()
{
    for (Item* it : shown())
        ask(it, kHide);
}

void cascade(int step)
{
    int x = 0, y = 0, n = 0;
    for (Item* it : shown())
    {
        const WindowState* w = state_of(it);
        if (!w || w->visibility != 2)
            continue;
        if (n == 0)
        {
            x = w->x;
            y = w->y;
        }
        window_set(it, 'x', (double)(x + n * step));
        window_set(it, 'y', (double)(y + n * step));
        window_request(it, 'r');
        ++n;
    }
}

bool restore(WindowState& w)
{
    if (w.remember.empty() || w.restored)
        return false;
    w.restored   = true;
    const int ww = settings::get_int(key(w, "w").c_str(), 0);
    const int wh = settings::get_int(key(w, "h").c_str(), 0);
    if (ww <= 0 || wh <= 0)
        return false;
    w.x          = settings::get_int(key(w, "x").c_str(), 0);
    w.y          = settings::get_int(key(w, "y").c_str(), 0);
    w.width      = ww;
    w.height     = wh;
    w.placed     = true;
    w.normal_x   = w.x;
    w.normal_y   = w.y;
    w.normal_w   = ww;
    w.normal_h   = wh;
    w.has_normal = true;
    if (settings::get_bool(key(w, "max").c_str(), false))
        w.visibility = 4;
    ++w.revision;
    return true;
}

void save(const WindowState& w)
{
    if (w.remember.empty() || !w.visible)
        return;
    // Where it was Windowed last; one never Windowed (shown maximised) keeps the size it has.
    const bool normal = w.has_normal;
    if (!normal && (w.width <= 0 || w.height <= 0))
        return;
    settings::set_autoflush(false);
    settings::set_int(key(w, "x").c_str(), normal ? w.normal_x : w.x);
    settings::set_int(key(w, "y").c_str(), normal ? w.normal_y : w.y);
    settings::set_int(key(w, "w").c_str(), normal ? w.normal_w : w.width);
    settings::set_int(key(w, "h").c_str(), normal ? w.normal_h : w.height);
    // Minimised: what it was before.
    settings::set_bool(key(w, "max").c_str(), w.visibility == 4 || (w.visibility == 3 && w.normal_max));
    settings::flush();
    settings::set_autoflush(true);
}

void save_all()
{
    for (const WindowState* w : g_windows)
        save(*w);
}

namespace {

// The holds on new windows' first showing: token -> when it ends by itself,
// and the window that took it (null: none yet).
struct FirstShowHold
{
    std::chrono::steady_clock::time_point until;
    const void*                           window = nullptr;
};
std::map<int, FirstShowHold>& first_show_holds()
{
    static std::map<int, FirstShowHold> m;
    return m;
}

} // namespace

namespace {
void (*g_before_first_show)(WindowState&, void*) = nullptr;
}

void set_before_first_show(void (*fn)(WindowState& w, void* native)) { g_before_first_show = fn; }

void before_first_show(WindowState& w, void* native)
{
    if (g_before_first_show)
        g_before_first_show(w, native);
}

namespace {
void (*g_before_quit)() = nullptr;
}

void set_before_quit(void (*fn)()) { g_before_quit = fn; }

void before_quit()
{
    if (g_before_quit)
        g_before_quit();
}

int hold_first_show(int max_ms)
{
    if (max_ms <= 0)
        return 0;
    static int s_next = 0;
    const int  token  = ++s_next > 0 ? s_next : (s_next = 1);
    first_show_holds()[token] = FirstShowHold{ std::chrono::steady_clock::now() + std::chrono::milliseconds(max_ms), nullptr };
    return token;
}

void release_first_show(int token)
{
    if (first_show_holds().erase(token))
        dil::want_next_frame();
}

int first_show_held_ms(const void* window)
{
    auto&      m   = first_show_holds();
    const auto now = std::chrono::steady_clock::now();
    // Its own hold, else the oldest no window has taken (tokens rise: the map's first).
    FirstShowHold* mine = nullptr;
    FirstShowHold* open = nullptr;
    for (auto it = m.begin(); it != m.end();) {
        if (it->second.until <= now) {
            it = m.erase(it);   // lasted as long as it may
            continue;
        }
        if (it->second.window == window && window)
            mine = &it->second;
        else if (!it->second.window && !open)
            open = &it->second;
        ++it;
    }
    if (!mine && open) {
        open->window = window;   // this window's from now on
        mine         = open;
    }
    if (!mine)
        return 0;
    return (int)std::chrono::duration_cast<std::chrono::milliseconds>(mine->until - now).count() + 1;
}

} // namespace windows

} // namespace dil
