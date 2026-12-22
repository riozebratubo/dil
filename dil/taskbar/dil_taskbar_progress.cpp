// dil::taskbar_progress: the state machine every backend shares
// (dil_taskbar_progress.h). One State per window; each change goes to the
// backend at once.
#include "dil/taskbar/dil_taskbar_progress.h"
#include "dil/taskbar/dil_taskbar_progress_backend.h"

#include <vector>

#include "dil/runtime/dil_window.h"
#include "dil/runtime/dil_windows.h"

namespace dil {
namespace taskbar_progress {

namespace {

struct Entry
{
    const WindowState* w = nullptr;
    detail::State      s;
};

std::vector<Entry> g_entries;

// The window a call names: a Window's state, or the app's own for null and
// for anything that is not a Window.
const WindowState* resolve(const Item* window)
{
    if (const WindowState* w = dil::windows::state_of(window))
        return w;
    return &dil::main_window();
}

// Drops the entries of Windows that are gone: a WindowState is freed with its
// element, and a later one may be given the same address.
void prune()
{
    const WindowState* main = &dil::main_window();
    std::vector<const WindowState*> live;
    for (Item* it : dil::windows::all())
        if (const WindowState* w = dil::windows::state_of(it))
            live.push_back(w);
    for (size_t i = 0; i < g_entries.size();)
    {
        const WindowState* w = g_entries[i].w;
        bool alive = w == main;
        for (const WindowState* l : live)
            alive = alive || l == w;
        if (alive)
        {
            ++i;
            continue;
        }
        detail::forget(w);
        g_entries.erase(g_entries.begin() + (std::ptrdiff_t)i);
    }
}

detail::State& state_for(const WindowState* w)
{
    for (Entry& e : g_entries)
        if (e.w == w)
            return e.s;
    g_entries.push_back(Entry{ w, {} });
    return g_entries.back().s;
}

double clamp_percent(double v)
{
    if (!(v >= 0.0))   // NaN too
        return 0.0;
    return v > 100.0 ? 100.0 : v;
}

void change(const Item* window, void (*how)(detail::State&, double), double v)
{
    if (!detail::available())
        return;
    prune();
    const WindowState* w = resolve(window);
    detail::State&     s = state_for(w);
    const detail::State before = s;
    how(s, v);
    if (s.mode == before.mode && s.value == before.value)
        return;
    detail::apply(w, s);
}

} // namespace

bool available() { return detail::available(); }

void start(const Item* window)
{
    change(window, [](detail::State& s, double) {
        s.mode  = detail::Mode::Indeterminate;
        s.value = 0.0;
    }, 0.0);
}

void set(double percent, const Item* window)
{
    change(window, [](detail::State& s, double v) {
        s.mode  = detail::Mode::Normal;
        s.value = v;
    }, clamp_percent(percent));
}

// Pause and error keep the value; from indeterminate (no value yet) they show
// a full bar, which an empty one in the state's colour would hide.
static void colour(detail::State& s, detail::Mode m)
{
    if (s.mode == detail::Mode::None || s.mode == detail::Mode::Indeterminate)
        s.value = 100.0;
    s.mode = m;
}

void pause(const Item* window)
{
    change(window, [](detail::State& s, double) { colour(s, detail::Mode::Paused); }, 0.0);
}

void error(const Item* window)
{
    change(window, [](detail::State& s, double) { colour(s, detail::Mode::Error); }, 0.0);
}

void end(const Item* window)
{
    change(window, [](detail::State& s, double) {
        s.mode  = detail::Mode::None;
        s.value = 0.0;
    }, 0.0);
}

namespace detail {

// For a backend that must show a window's state again by itself (Windows,
// when a button is made again): what that window has now.
State current(const WindowState* w)
{
    for (const Entry& e : g_entries)
        if (e.w == w)
            return e.s;
    return State{};
}

} // namespace detail

} // namespace taskbar_progress
} // namespace dil
