// The clipboard beyond text: a picture, and a list of files.
// DIL has no picture value, so pictures travel as files:
//
//     Image { source: Clipboard.image }               // "image://clipboard/<n>", "" when none
//     Button { enabled: Clipboard.hasImage
//              onClicked: { Clipboard.saveImage(docs + "/pasted.png") } }
//     Clipboard.setImage(path)                        // a PNG, JPEG or GIF file
//     Clipboard.files / Clipboard.setFiles(paths)     // Explorer's, Finder's, a file manager's
//
// Its own translation unit, and so are the platform halves it calls
// (dil/platform/dil_clipboard_<os>), so an app none of whose screens names
// these links none of it. Reads are as lazy as Clipboard.text's: the system is
// asked when something reads after dil::clipboard::poll() said it may have
// changed. Every call is on the frame thread.
#pragma once

#include "dil/runtime/dil_screen.h"   // the calls a .dil compiles to: dil::clipboard::has_image() ...

#include <cstdint>
#include <string>
#include <vector>

namespace dil {

// The platform half: each dil/platform/dil_clipboard_<os> file defines these.
// `read_image` hands back the picture as encoded bytes (PNG, JPEG or GIF), or
// as straight RGBA when the platform has only pixels (`rgba` true).
namespace platform {
namespace clip {

bool has_image();
bool read_image(std::vector<uint8_t>& bytes, bool& rgba, int& w, int& h);
// `file` is the picture's own bytes (PNG, JPEG or GIF) and `pixels` the same
// decoded, w x h straight RGBA: each platform puts what it takes.
bool write_image(const std::string& path, const std::vector<uint8_t>& file, const std::vector<uint8_t>& pixels, int w,
                 int h);
bool read_files(std::vector<std::string>& paths);
bool write_files(const std::vector<std::string>& paths);

// HTML, and any MIME type. `write_html` puts the plain text
// beside the markup, for whatever pastes text only; `formats` names what the
// clipboard offers as MIME types where the platform can say them (Windows'
// own formats as their MIME names, a registered one by its name); `write_data`
// puts one type and nothing else, as setting mime data of one format
// does. Bytes travel in a std::string.
bool read_html(std::string& html);
bool write_html(const std::string& html, const std::string& plain);
void formats(std::vector<std::string>& out);
bool read_data(const std::string& mime, std::string& out);
bool write_data(const std::string& mime, const std::string& bytes);

} // namespace clip
} // namespace platform
} // namespace dil
