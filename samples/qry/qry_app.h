#pragma once

// The one thing the Queries sample writes in C++: where the database lives, and
// opening it. Everything it does with the database is in notes.qry.
//
// Defined in qry_app.cpp, which the app compiles as one of its SOURCES and the
// preview compiles as a harness -- see CMakeLists.txt.

#include <string>

namespace app {

// Where the database file lives. main.cpp points it at the app's internal
// storage; the preview leaves it at the desktop's temporary directory.
extern std::string dir;

// Opens the file and runs the migrations it lacks. Says how it went ("" when
// it went well), for the screen to show.
std::string open_notes();

} // namespace app
