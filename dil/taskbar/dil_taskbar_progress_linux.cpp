// dil::taskbar_progress on Linux: com.canonical.Unity.LauncherEntry over the
// session bus (see dil_taskbar_progress.h).
//
// The protocol is a signal, Update(s app_uri, a{sv} properties), that any dock
// listening matches to the app by its .desktop file: app_uri is
// "application://<desktop id>.desktop". KDE Plasma's task manager, Ubuntu Dock
// (Dash to Dock), Dash to Panel, Plank and Latte listen; stock GNOME Shell does
// not, and nothing says whether anyone is there, so every change is sent. The
// same properties answer Query() on the object, for a dock started after the
// bar went up (libunity's object answers it too).
//
// One icon for the app: `w` is not looked at, and the last change made to any
// window is what shows.
#include "dil/taskbar/dil_taskbar_progress_backend.h"

#include <string>
#include <vector>

#include "dil/platform/dil_platform_linux.h"
#include "dil/support/dil_dbus.h"

namespace dil {
namespace taskbar_progress {
namespace detail {

namespace {

const char* const kIface = "com.canonical.Unity.LauncherEntry";

State             g_shown;
dbus::Connection* g_exported_on = nullptr;   // the bus Query() is answered on
std::string       g_path;

dbus::Connection* bus()
{
    platform::linuxsvc::Services* s = platform::linuxsvc::installed();
    return s && s->running() ? &s->bus() : nullptr;
}

std::string app_uri()
{
    return "application://" + platform::linuxsvc::desktop_id() + ".desktop";
}

// An object path of the app's own: libunity hashes the URI into one; any
// path will do, so it is the desktop id with what a path may not hold
// turned into '_'.
std::string object_path()
{
    std::string p = "/com/canonical/unity/launcherentry/";
    for (char c : platform::linuxsvc::desktop_id())
        p += (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? c : '_';
    return p;
}

dbus::Value properties(const State& s)
{
    dbus::Value d = dbus::Value::Dict();
    const bool up = s.mode != Mode::None;
    d.dict_set("progress", dbus::Value::Double(up && s.mode != Mode::Indeterminate ? s.value / 100.0 : 0.0));
    d.dict_set("progress-visible", dbus::Value::Bool(up));
    d.dict_set("urgent", dbus::Value::Bool(s.mode == Mode::Error));
    return d;
}

void export_query(dbus::Connection* c)
{
    if (g_exported_on == c)
        return;
    g_path        = object_path();
    g_exported_on = c;
    c->export_object(g_path, [](const dbus::Message& call, std::vector<dbus::Value>& out, std::string& error_name,
                                std::string& error_text) {
        if (call.interface == kIface && call.member == "Query")
        {
            out.push_back(dbus::Value::String(app_uri()));
            out.push_back(properties(g_shown));
            return true;
        }
        error_name = "org.freedesktop.DBus.Error.UnknownMethod";
        error_text = "no such method";
        return false;
    });
}

} // namespace

bool available() { return true; }

void apply(const WindowState*, const State& s)
{
    g_shown = s;
    dbus::Connection* c = bus();
    if (!c || !c->connected())
        return;
    export_query(c);
    c->send_signal(g_path, kIface, "Update", { dbus::Value::String(app_uri()), properties(s) });
}

void forget(const WindowState*) {}

} // namespace detail
} // namespace taskbar_progress
} // namespace dil
