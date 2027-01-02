#include "src/bridge.h"

#include "globals.dil.h"

#include "src/app_paths.h"
#include "src/database.h"
#include "src/settings.h"

#include "dil/render/dil_font.h"

#include <cstdio>
#include <cstdlib>

// The version, then "+g" and the short git revision of the tree it was built from,
// written by CMakeLists.txt into the build's appgen/app_version.h. A build without one
// (the preview's harness, when it is not on the include path) says "?".
#if __has_include("app_version.h")
#include "app_version.h"
#endif
#ifndef SKELETON_VERSION_NUMBER
#define SKELETON_VERSION_NUMBER "?"
#endif
#ifndef SKELETON_VERSION_FULL
#define SKELETON_VERSION_FULL "?"
#endif

namespace skeleton::bridge {

namespace {

bool g_ensured = false;

// The theme presets: the toolbar foreground, its
// background in the dark and the light theme, and the Material accent.
struct Preset
{
    const char* primary;
    const char* dark_bg;
    const char* light_bg;
    const char* accent;
};
const Preset kPresets[8] = {
    { "#FFFFFF", "#607D8B", "#607D8B", "#607D8B" },   // blue grey
    { "#FFFFFF", "#673AB7", "#673AB7", "#673AB7" },   // deep purple
    { "#FFFFFF", "#009688", "#009688", "#009688" },   // teal
    { "#FFFFFF", "#FF5722", "#FF5722", "#FF5722" },   // deep orange
    { "#FFFFFF", "#E91E63", "#E91E63", "#E91E63" },   // pink
    { "#FFFFFF", "#FF8F00", "#FF8F00", "#FF8F00" },   // amber
    { "#FFFFFF", "#795548", "#795548", "#795548" },   // brown
    { "#FFFFFF", "#388E3C", "#388E3C", "#388E3C" },   // green
};

dil::Color hex_color(const char* hex)
{
    const unsigned v = (unsigned)std::strtoul(hex + 1, nullptr, 16);
    return dil::Color::rgba((uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v, 255);
}

// The theme the
// stored theme_type and theme_preset say, published as App.theme.
void publish_theme()
{
    int preset = settings::int_value("theme_preset", 1);
    if (preset < 0)
        preset = 0;
    if (preset > 7)
        preset = 7;
    const bool     dark = settings::value("theme_type") != "light";
    const Preset&  p    = kPresets[preset];

    ui::ThemeValue t;
    t.type           = dark ? "dark" : "light";
    t.primaryColor   = hex_color(p.primary);
    t.primaryBgColor = hex_color(dark ? p.dark_bg : p.light_bg);
    t.materialAccent = hex_color(p.accent);
    ui::App::set_theme(t);
    ui::App::set_themePresetIndex(preset);
}

} // namespace

void ensure()
{
    if (g_ensured)
        return;
    g_ensured = true;

    database::open();
    settings::ensure_loaded();
    publish_theme();

    // The app font: the face the build bundled (FONTS), at the stored size, for
    // every plain Text.
    dil::font::set_app_font("Open Sans", (float)settings::int_value("app_font_size", 17));
    ui::UI::set_fontSize(settings::int_value("app_font_size", 17));
}

std::string setting(const std::string& name)
{
    ensure();
    return settings::value(name);
}

bool setting_is_true(const std::string& name)
{
    ensure();
    return settings::is_true(name);
}

int setting_int(const std::string& name)
{
    ensure();
    return settings::int_value(name, 0);
}

int save_setting(const std::string& name, const std::string& value)
{
    ensure();
    const bool saved = settings::save(name, value);
    if (saved)
        ui::App::set_settingsRevision(settings::revision());
    return saved ? 1 : 0;
}

void set_theme_type(const std::string& type)
{
    save_setting("theme_type", type == "light" ? "light" : "dark");
    publish_theme();
}

void apply_theme_preset(int index)
{
    if (index < 0 || index > 7)
        return;
    save_setting("theme_preset", std::to_string(index));
    publish_theme();
}

std::string version_number() { return SKELETON_VERSION_NUMBER; }
std::string version_full() { return SKELETON_VERSION_FULL; }

std::string writable_path() { return app_paths::data_dir(); }

// `to` may be a file:// URL, and a file already there is replaced.
bool copy_file_to(const std::string& from, const std::string& to)
{
    std::string dest = to;
#ifdef _WIN32
    const char* prefix = "file:///";
#else
    const char* prefix = "file://";
#endif
    const size_t at = dest.find(prefix);
    if (at != std::string::npos)
        dest.erase(at, std::string(prefix).size());

    FILE* in = std::fopen(from.c_str(), "rb");
    if (!in)
        return false;
    std::remove(dest.c_str());
    FILE* out = std::fopen(dest.c_str(), "wb");
    if (!out)
    {
        std::fclose(in);
        return false;
    }
    char   buf[16384];
    size_t n  = 0;
    bool   ok = true;
    while ((n = std::fread(buf, 1, sizeof(buf), in)) > 0)
        if (std::fwrite(buf, 1, n, out) != n)
        {
            ok = false;
            break;
        }
    std::fclose(in);
    ok = (std::fclose(out) == 0) && ok;
    return ok;
}

} // namespace skeleton::bridge
