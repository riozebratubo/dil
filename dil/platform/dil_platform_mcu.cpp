// dil::platform on a microcontroller with no operating system
// (dil/platform/dil_platform.h; a build with DIL_BARE_METAL).
//
// What a phone or a desktop answers from its system, a board answers from
// nothing: there is no file system the runtime knows of, no locale but the
// one the app sets, nothing to share with and nobody to ask for a permission.
// Each call says so in the way the header promises for a target with nothing
// to offer -- an empty string, false -- so a screen that uses one still builds
// and runs.
//
// A board that does have somewhere to keep files (a flash file system, a card)
// sets it with dil::platform::set_files_dir() before the app starts.

#include "dil/platform/dil_platform.h"
#include "dil/platform/dil_system_info.h"

namespace dil {
namespace platform {

namespace {

std::string g_app_id;
std::string g_files_dir;
std::string g_locale = "en-US";
void (*g_locale_hook)(const std::string&) = nullptr;
void (*g_locale_listeners[8])()           = {};
int g_locale_listener_count               = 0;
void (*g_open_file_hook)(const std::string&) = nullptr;

void fill_system(SystemInfo& s)
{
    s.name         = "Bare metal";
    s.product_type = "mcu";
}

} // namespace

std::string files_dir() { return g_files_dir; }
std::string cache_dir() { return g_files_dir; }
std::string external_dir() { return g_files_dir; }

std::string app_id() { return g_app_id.empty() ? std::string("dil") : g_app_id; }
void        set_app_id(const std::string& id) { g_app_id = id; }

std::vector<std::string> arguments() { return std::vector<std::string>(); }

std::string system_locale() { return g_locale; }
void        set_locale_hook(void (*hook)(const std::string& locale)) { g_locale_hook = hook; }
std::vector<std::string> system_locales() { return std::vector<std::string>{ g_locale }; }

void add_locale_listener(void (*fn)())
{
    if (fn && g_locale_listener_count < 8)
        g_locale_listeners[g_locale_listener_count++] = fn;
}

void locale_changed()
{
    if (g_locale_hook)
        g_locale_hook(g_locale);
    for (int i = 0; i < g_locale_listener_count; ++i)
        g_locale_listeners[i]();
}

bool share_file(const std::string&, const std::string&, const std::string&) { return false; }
bool share_text(const std::string&, const std::string&) { return false; }
bool share_files(const std::vector<std::string>&, const std::string&, const std::string&, const std::string&)
{
    return false;
}
void set_share_hook(bool (*)(const std::string&, const std::string&, const std::string&)) {}
void set_share_items_hook(bool (*)(const std::string&, const std::vector<std::string>&, const std::string&,
                                   const std::string&))
{
}

// Nothing to grant: answered at once, as on any platform with no permission model.
void request_permissions(const std::vector<std::string>&, std::function<void(bool all_granted)> done)
{
    if (done)
        done(true);
}

void set_open_file_hook(void (*hook)(const std::string& path)) { g_open_file_hook = hook; }
void deliver_open_file(const std::string& path)
{
    if (g_open_file_hook)
        g_open_file_hook(path);
}

Power power() { return Power(); }

bool pointer_screen(ScreenRect&) { return false; }
void start_on_screen(const ScreenRect&) {}
void message_box(const std::string&, const std::string&) {}

const SystemInfo& system_info()
{
    return system_info_from(&fill_system);
}

} // namespace platform
} // namespace dil
