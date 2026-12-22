// What DILdbg needs from Windows that DIL does not offer.
#pragma once

#include <string>
#include <vector>

namespace dildbg {

// The shell's folder picker; "" when cancelled. Blocks while it is open (a
// modal dialog over the window, as the system's Open dialog is).
std::string pick_folder(const std::string& start_in);

// Starts a program and lets it go: "open in Zed" hands the file to the editor
// and the editor outlives DILdbg. False when it could not start.
bool start_detached(const std::string& program, const std::vector<std::string>& args);

// The folder the exe is in, with forward slashes.
std::string exe_dir();

// The exe's own arguments, after its name, in UTF-8.
std::vector<std::string> command_line();

// A program on PATH (with .exe/.cmd/.bat tried on Windows); "" when none.
std::string find_program(const std::string& name);

} // namespace dildbg
