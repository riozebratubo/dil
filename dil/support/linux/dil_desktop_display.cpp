// Which window system the Linux host talks to: Wayland when WAYLAND_DISPLAY is
// set, X11 otherwise; DIL_BACKEND=wayland|x11 overrides. Wayland that cannot be opened falls back to X11
// (XWayland) and the log says so.
#include "dil/support/linux/dil_desktop_linux.h"

#include "dil/runtime/dil_log.h"

#include <spawn.h>
#include <stdlib.h>
#include <string.h>

extern char** environ;

namespace dil {
namespace desktop {
namespace lx {

namespace {
Display* g_current = nullptr;
}

Display* current_display() { return g_current; }

bool open_url(const char* url)
{
    if (!url || !*url)
        return false;
    char* argv[] = { (char*)"xdg-open", (char*)url, nullptr };
    pid_t pid    = 0;
    if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) != 0)
        return false;
    // A child that is reaped by nobody is a zombie until we exit; a detached waiter would be heavier than this.
    return true;
}

std::string clipboard_get() { return g_current ? g_current->clipboard_text() : std::string(); }
void clipboard_set(const std::string& t)
{
    if (g_current)
        g_current->set_clipboard_text(t);
}

std::unique_ptr<Display> create_display(const WindowSpec& spec)
{
    const char* force = getenv("DIL_BACKEND");
    const bool  wl_env = getenv("WAYLAND_DISPLAY") && *getenv("WAYLAND_DISPLAY");
    const bool  want_wl = force && *force ? !strcmp(force, "wayland") : wl_env;
    const bool  want_x  = force && *force ? !strcmp(force, "x11") : true;

    if (want_wl)
    {
        std::unique_ptr<Display> d = create_wayland_display();
        if (d->open(spec))
        {
            g_current = d.get();
            return d;
        }
        dil::log_info("dil", "Wayland could not be used%s", want_x ? "; trying X11" : "");
    }
    if (want_x)
    {
        std::unique_ptr<Display> d = create_x11_display();
        if (d && d->open(spec))
        {
            g_current = d.get();
            return d;
        }
    }
    return nullptr;
}

} // namespace lx
} // namespace desktop
} // namespace dil
