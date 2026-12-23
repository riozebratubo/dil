// DIL - the app's own window from C++: see dil_app_window.h.

#include "dil/runtime/dil_app_window.h"

#include "dil/runtime/dil_window.h"

namespace dil {
namespace app_window {

namespace {

Hooks g_hooks;
bool  g_close_hides = false;
bool  g_start_hidden = false;
bool (*g_close_guard)() = nullptr;

// An allowed close: hidden where a tray icon keeps the app, else the app ends.
bool finish_close() { return close_hides() ? hide() : quit(); }

} // namespace

void install(const Hooks& h)
{
    g_hooks = h;
    dil::app_close_action_set(&finish_close);   // ApplicationWindow's close()
}

bool available() { return g_hooks.show != nullptr; }

bool show()
{
    if (!g_hooks.show)
        return false;
    g_hooks.show();
    return true;
}

bool hide()
{
    if (!g_hooks.hide)
        return false;
    g_hooks.hide();
    return true;
}

bool shown() { return g_hooks.shown ? g_hooks.shown() : true; }

bool quit()
{
    if (!g_hooks.quit)
        return false;
    g_hooks.quit();
    return true;
}

void set_close_hides(bool on) { g_close_hides = on; }

bool close_hides() { return g_close_hides && g_hooks.hide != nullptr && (!g_close_guard || g_close_guard()); }

void set_close_hides_guard(bool (*ok)()) { g_close_guard = ok; }

bool close_allowed() { return dil::app_close_allowed(); }

bool close() { return dil::app_close(); }

void set_start_hidden(bool on) { g_start_hidden = on; }

bool start_hidden() { return g_start_hidden; }

} // namespace app_window
} // namespace dil
