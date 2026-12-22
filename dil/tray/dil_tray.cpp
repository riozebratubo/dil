// dil::tray -- the platform-free half: the state, the icon file, the events.
// See dil_tray.h; the backends are dil_tray_win32.cpp, dil_tray_linux.cpp,
// dil_tray_macos.mm and dil_tray_none.cpp.

#include "dil/tray/dil_tray.h"

#include "dil/runtime/dil_app_window.h"
#include "dil/runtime/dil_jpeg.h"
#include "dil/runtime/dil_png.h"

#include "dil/runtime/dil_local_path.h"

#include <cstdio>
#include <vector>

namespace dil {
namespace tray {

namespace {

detail::State g_state;
Events        g_events;

void changed()
{
    ++g_state.revision;
    detail::backend_update(g_state);
}

bool read_file(const std::string& path, std::vector<uint8_t>& out)
{
    FILE* f = open_local(path, "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    bool ok = size > 0 && size < (64L << 20);
    if (ok)
    {
        out.resize((size_t)size);
        ok = std::fread(out.data(), 1, out.size(), f) == out.size();
    }
    std::fclose(f);
    return ok;
}

// The window's close button hides it only while an icon is up to bring it
// back: shown, and a tray there to show it in (review 2026-11-20c: with the
// icon switched off, or GNOME without its tray extension, closing hid the app
// for good). Asked as the window closes, so a tray that comes or goes later
// counts. Before main: this file is linked only when the tray is used.
bool icon_is_up() { return g_state.visible && detail::backend_available(); }

struct InstallGuard
{
    InstallGuard() { app_window::set_close_hides_guard(&icon_is_up); }
};
InstallGuard g_install_guard;

} // namespace

bool available() { return detail::backend_available(); }

bool show()
{
    if (!g_state.visible)
    {
        g_state.visible = true;
        changed();
    }
    return available();
}

void hide()
{
    if (g_state.visible)
    {
        g_state.visible = false;
        changed();
    }
}

bool shown() { return g_state.visible; }

void set_icon_rgba(const std::vector<uint8_t>& rgba, int w, int h)
{
    if (w <= 0 || h <= 0 || rgba.size() != (size_t)w * h * 4)
    {
        g_state.rgba.clear();
        g_state.w = g_state.h = 0;
    }
    else
    {
        g_state.rgba = rgba;
        g_state.w    = w;
        g_state.h    = h;
    }
    changed();
}

bool set_icon_file(const std::string& path)
{
    // A file:// URL as Image reads one: %20 and the like undone, localhost
    // and file:///C:/ handled (review 2026-11-20c: "My%20Icons" was looked
    // for as written).
    const std::string p = local_path_of(path);
    if (p.empty())
    {
        set_icon_rgba({}, 0, 0);
        return true;
    }
    std::vector<uint8_t> bytes, rgba;
    int                  w = 0, h = 0;
    std::string          err;
    if (!read_file(p, bytes))
        return false;
    // The tray shows it small: no need for more than 256 px.
    const bool ok = (bytes.size() > 2 && bytes[0] == 0xFF && bytes[1] == 0xD8)
                        ? decode_jpeg(bytes.data(), bytes.size(), rgba, w, h, err, 256, 256)
                        : decode_png(bytes.data(), bytes.size(), rgba, w, h, err);
    if (!ok)
        return false;
    set_icon_rgba(rgba, w, h);
    return true;
}

void set_tooltip(const std::string& text)
{
    if (g_state.tooltip == text)
        return;
    g_state.tooltip = text;
    changed();
}

void set_title(const std::string& text)
{
    if (g_state.title == text)
        return;
    g_state.title = text;
    changed();
}

void set_menu(const std::vector<MenuItem>& items)
{
    g_state.menu = items;
    changed();
}

bool show_message(const std::string& title, const std::string& text, int kind)
{
    if (!g_state.visible)
        return false;
    return detail::backend_message(title, text, kind);
}

void set_events(Events ev) { g_events = std::move(ev); }

namespace detail {

const State& state() { return g_state; }

// Each handler runs from a copy: one may destroy the SystemTrayIcon that set
// it, whose destructor replaces g_events -- the std::function running then
// destroyed under itself (review 2026-11-04d, as ws and audio had it).
void activated(Reason r)
{
    if (const auto fn = g_events.activated)
        fn(r);
}

void triggered(const std::string& id)
{
    if (const auto fn = g_events.triggered)
        fn(id);
}

void message_clicked()
{
    if (const auto fn = g_events.message_clicked)
        fn();
}

} // namespace detail

} // namespace tray
} // namespace dil
