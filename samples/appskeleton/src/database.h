#pragma once

// The app's SQLite file: appskeleton.db in the app's data directory, with a `setting`
// table (name, value, timestamp) and a schema_version table, stamped at 1.
//
// On dil::sql. One connection, opened on the frame thread, which is the only
// thread that reads or writes it.

#include <string>
#include <unordered_map>

namespace skeleton::database {

// Opens the file (once) and creates what is missing. False when it could not
// be opened; every call below then fails quietly, and
// the settings run on their defaults.
bool open();

// A private file instead of the data directory's -- for tests. ":memory:" is
// an in-memory database.
bool open_at(const std::string& path);

/* settings */
bool save_setting(const std::string& name, const std::string& value);
bool setting(const std::string& name, std::string& out_value);
std::unordered_map<std::string, std::string> settings_current_values();

// The schema version this build migrates databases to, and the one recorded in
// the file (0: none, from before versioning). Stamped at the end of the
// create/migrate pass, so a migration interrupted midway is retried.
constexpr int kCurrentSchemaVersion = 1;
int schema_version();

} // namespace skeleton::database
