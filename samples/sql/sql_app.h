#pragma once

// What sql.dil's `native { }` blocks reach for: the SQL sample's whole
// database side. Each function returns the text the screen shows, so the .dil
// has nothing to do but put it on the screen.
//
// Defined in sql_app.cpp, which the app compiles as one of its SOURCES and the
// preview compiles as a harness -- see CMakeLists.txt.

#include <string>

namespace app {

// Where the database file lives. main.cpp points it at the app's internal
// storage; the preview leaves it at the desktop's temporary directory.
extern std::string dir;

// What is in the database and how it is set up: the SQLite version, the
// journal mode, the row count, and how many times this app has been started
// (kept in the database, so it survives the process being killed).
std::string info();

// Insert `count` rows in one transaction and say how long it took.
std::string insert_rows(int count);

// Aggregates, a window function and a date function over what is there.
std::string summarize();

// Delete every row (the started-count stays) and reclaim the space.
std::string clear_rows();

} // namespace app
