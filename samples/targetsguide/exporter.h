// The targets guide's C++ (docs/TARGETS.md): what the screen asks of the
// platform that a .dil has no builtin for -- writing a file where the app keeps
// its things, sharing it, keeping a token sealed by the platform's keystore,
// and hearing about files the system asks the app to open.
//
// Everything here is dil::platform / dil::secret, which have one spelling on
// every target; nothing names dil::android.
#pragma once

#include <functional>
#include <string>

namespace exporter {

// <files_dir()>/exports/<name>, written with `text`; the absolute path, or ""
// when it could not be written.
std::string write_export(const std::string& name, const std::string& text);

// A whole small file as text; "" when it cannot be read.
std::string read_text(const std::string& path);

// The system's share UI for the export `name` (written first), or for plain
// text. False when the platform showed nothing.
bool share_export(const std::string& name, const std::string& text);
bool share_text(const std::string& text);

// The API token, sealed with the platform's keystore and kept in
// <files_dir()>/token.sealed. save_token("") forgets it.
bool        secrets_available();
bool        save_token(const std::string& token);
std::string load_token();

// The files the system asks the app to open (a double-click on a .note, "Open
// with", a second launch). `fn` runs on the frame thread; a file that arrived
// before it was set is handed over at once.
void on_open_file(std::function<void(const std::string& path)> fn);

} // namespace exporter
