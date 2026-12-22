#pragma once

// Splitter's saved bills: one SQLite database, every statement declared in
// bills.qry. The screen calls these from native handlers; the tests call them
// directly, on ":memory:" (docs/TESTING.md, "The database").

#include <cstdint>
#include <string>

namespace app {

// Where the database file lives. main.cpp points it at the app's internal
// storage; the preview leaves it at the desktop's temporary directory.
extern std::string dir;

// Opens `path` (":memory:" for a database that lives only as long as the
// process) and runs the migrations it lacks. False with last_error() set.
bool open(const std::string& path);

// open(dir + "/splitter.db"), unless something is open already -- so a test
// that opened ":memory:" before making the screen keeps it.
bool ensure_open();

void close();

// Saves a bill the screen describes. Returns how many bills are saved now,
// or -1 with last_error() set.
int save_bill(const std::string& amount, int people, int tip_percent);

int     bill_count();
int64_t total_cents();

const std::string& last_error();

} // namespace app
