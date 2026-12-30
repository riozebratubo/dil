// dilc - the file loader: reading a .dil with everything it imports, the controls a
// style ships, and a component based on another one. Shared by dilc and the converter
// (dilc_core), so what the converter's must-compile gate accepts is exactly what
// dilc accepts.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "dil_ast.h"
#include "dil_lexer.h"

namespace dilc::ld {

namespace fs = std::filesystem;

std::map<std::string, std::string>& overlays();
std::string overlay_key(const fs::path& p);
bool read_file(const fs::path& p, std::string& out);
bool write_if_changed(const fs::path& p, const std::string& content);

// Where the controls live, the style whose directory is searched first, and the
// app-wide switches that change how an app's own files are read.
extern std::string g_controls;
extern std::string g_style;
extern bool        g_no_app_font;
extern bool        g_argb_colors;
extern bool        g_em_font_sizes;
// --accessibility: the app asked for ACCESSIBILITY. Without it every
// `Accessible.*` is taken out as a file is parsed (strip_accessible()).
extern bool        g_accessibility;
// --no-tips: no file of the app writes ToolTip.*; the shipped windows' shared
// `ToolTip { shared: true }` are taken out as a control is parsed.
extern bool        g_no_tips;
// --bake-images: every PNG and JPEG a .dil names is carried as pixels (see
// dil_main.cpp's usage).
extern bool        g_bake_images;
// --image-formats webp,avif,heic: the picture formats past PNG, JPEG and GIF
// the app asked for (dil_app IMAGE_*). A packed asset in a format not listed
// is an error that names the word, not a surprise on the device.
extern std::vector<std::string> g_image_formats;
// Opt-in element sets an app asked for (`--module audio`): controls/<module>/
// is searched after common/. A module not asked for is never read.
extern std::vector<std::string> g_modules;
extern std::vector<fs::path> g_loaded_files;

// The style's directory and those of the styles it stands on, nearest first:
// controls/<style>/base.txt, when there is one, names the style whose art this
// one uses wherever it has none of its own (materialp stands on material2,
// with a Theme and a switch of its own). common/ comes after them all.
std::vector<std::string> style_dirs(const std::string& controls, const std::string& style);
fs::path                 find_control(const std::string& kind);
// What a run remembers about the files it read (find_control's answers, the
// names each import declares); load_file() calls it for each compiled file.
void                     forget_run_caches();
std::vector<std::string> control_names();
std::string              control_file(const std::string& kind);
bool                     under_controls(const fs::path& p);

// A file's declarations alone: no imports followed, nothing checked. `fid`
// stamps the tokens with that file id; -1 registers the path's own.
bool parse_only(const fs::path& path, dilc::File& out, std::vector<dilc::Token>& toks,
                dilc::Diags& diags, int fid = -1);

// Loads `path` and everything it imports into one File (see dil_loader.cpp).
bool load_file(const fs::path& path_as_written, dilc::File& out, dilc::Diags& diags,
               std::vector<fs::path>& stack, bool imported);

} // namespace dilc::ld
