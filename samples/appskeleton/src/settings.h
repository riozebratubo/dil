#pragma once

// The app's settings: a cache of defaults overlaid with what the `setting` table
// holds, every value a string, "true" meaning true.
//
// `revision()` moves on every save, which is what lets a .dil binding that
// reads a setting through a native function say what it depends on.

#include <string>

namespace skeleton::settings {

void ensure_loaded();

std::string value(const std::string& name);
bool        is_true(const std::string& name);
int         int_value(const std::string& name, int fallback = 0);

// Saved to the database and the cache. False when the database refused it;
// the cache keeps the old value then.
bool save(const std::string& name, const std::string& value);

int revision();

} // namespace skeleton::settings
