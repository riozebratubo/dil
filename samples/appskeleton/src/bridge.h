#pragma once

// Between the C++ services and the screens: what the `App` global
// (ui/globals.dil) calls, and
// ensure(), which starts the settings, the database and the theme and sets
// the app font.
//
// main.cpp calls ensure() before the first frame; the preview, which has no
// main.cpp, reaches it through the first setting a screen reads.

#include <string>

namespace skeleton::bridge {

void ensure();

std::string setting(const std::string& name);
bool        setting_is_true(const std::string& name);
int         setting_int(const std::string& name);
int         save_setting(const std::string& name, const std::string& value);

void set_theme_type(const std::string& type);
void apply_theme_preset(int index);

std::string version_number();
std::string version_full();

std::string writable_path();
bool        copy_file_to(const std::string& from, const std::string& to);

} // namespace skeleton::bridge
