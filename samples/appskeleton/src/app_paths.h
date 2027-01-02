#pragma once

// Where the app keeps its files: the app data folder, which on
// Android is the activity's internal files directory. main.cpp sets it from
// the NativeActivity; the preview, which has no main.cpp, gets a directory
// under the system's temporary one.

#include <string>

namespace skeleton::app_paths {

void set_data_dir(const std::string& dir);

// The directory, created if it was not there. Never empty.
const std::string& data_dir();

// data_dir() + "/" + name.
std::string in_data_dir(const std::string& name);

} // namespace skeleton::app_paths
