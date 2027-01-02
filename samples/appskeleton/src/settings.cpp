#include "src/settings.h"

#include "src/database.h"

#include <cstdlib>
#include <unordered_map>

namespace skeleton::settings {

namespace {

std::unordered_map<std::string, std::string> g_cache;
bool g_loaded   = false;
int  g_revision = 0;

void fill_defaults()
{
    auto& s = g_cache;
    s["app_font_size"] = "17";
    s["theme_type"]    = "dark";
    s["theme_preset"]  = "1";

    // Immersive fullscreen. Off by default: a general-purpose app keeps the
    // system bars unless it has a reason not to.
    s["android_immersive"] = "false";
}

} // namespace

void ensure_loaded()
{
    if (g_loaded)
        return;
    g_loaded = true;
    fill_defaults();
    for (const auto& kv : database::settings_current_values())
        g_cache[kv.first] = kv.second;
}

std::string value(const std::string& name)
{
    ensure_loaded();
    const auto it = g_cache.find(name);
    if (it != g_cache.end())
        return it->second;
    // Not a known setting: what the table has.
    std::string v;
    database::setting(name, v);
    return v;
}

bool is_true(const std::string& name)
{
    return value(name) == "true";
}

int int_value(const std::string& name, int fallback)
{
    const std::string v = value(name);
    if (v.empty())
        return fallback;
    char*      end = nullptr;
    const long n   = std::strtol(v.c_str(), &end, 10);
    return (end && *end == '\0') ? (int)n : fallback;
}

bool save(const std::string& name, const std::string& v)
{
    ensure_loaded();
    if (!database::save_setting(name, v))
        return false;
    g_cache[name] = v;
    ++g_revision;
    return true;
}

int revision() { return g_revision; }

} // namespace skeleton::settings
