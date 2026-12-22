// dilc --subset-font: a bundled font cut down to the characters an app writes.
//
// FONTS ui/fonts/fa-solid.otf GLYPHS bundles the font with only the glyphs the
// app's DIL sources can draw from it (glyphs_written()). Meant for icon fonts,
// where an app draws a few dozen of thousands; a text font, whose characters
// come from data, is left whole.
//
// Glyph ids do not change -- the glyphs nobody draws are emptied, not removed
// -- so hmtx, kern, GPOS and GSUB stay right as they are. With `ligatures`, a
// glyph GSUB can put in place of a kept one (a ligature: Material Icons draws
// "home" as one) is kept too, so a font shaped by HarfBuzz still shapes. The cmap is rebuilt to the
// characters kept, so the rest fall back like any character a font lacks, and
// only the tables DIL reads are kept (it draws every bundled font itself;
// nothing hands one to the system's text stack).
#pragma once

#include <stdint.h>

#include <set>
#include <string>
#include <vector>

namespace dilc {

// Every character `source` (a .dil file's text) could draw: characters that are
// not ASCII, \uXXXX, \u{...} and \UXXXXXXXX escapes, &#...; entities, and the
// numbers String.fromCharCode() and fromCodePoint() are given. Comments count
// too: keeping a glyph too many costs little, and one too few shows nothing.
// A fromCharCode() of anything but a number is added to `unknown`, as
// "line <n>", for the caller to warn about.
void glyphs_written(const std::string& source, std::set<uint32_t>& out, std::vector<std::string>* unknown = nullptr);

// What every cut keeps, written or not: printable ASCII and the no-break space.
// An icon font maps ASCII too (Font Awesome draws "+" as its plus), and a
// screen writes those as plain text -- text: "+" -- which glyphs_written()
// cannot tell from any other text. All of it costs Font Awesome about 16 KB.
void glyphs_always_kept(std::set<uint32_t>& out);

// `font` (TrueType or CFF-flavoured OpenType) with only the glyphs of `keep`
// drawn; `kept` and `total` say how many glyphs that came to. False, with
// `error` said, for what it cannot cut: a collection, CFF2.
//
// `ligatures` (FONTS ... GLYPHS LIGATURES) also keeps what GSUB can make of
// the kept glyphs, and GSUB and GDEF: for a font drawn by ligature, Material
// Icons' "home". Without it both tables go and the ligatures are emptied --
// for Font Awesome, whose every icon also has a ligature of its ASCII name,
// keeping them kept every icon.
//
// Plain GLYPHS dropping GSUB is a design decision, not an oversight: GLYPHS is
// for icon fonts, which need no shaping. A text font for a script that cannot
// be written without GSUB -- Arabic's joining forms, Devanagari's conjuncts --
// would lose them, and is not one to cut: it is bundled whole, or cut with
// GLYPHS LIGATURES (dilc review 2026-10-28b, decided with the user).
bool subset_font(const std::vector<uint8_t>& font, const std::set<uint32_t>& keep, std::vector<uint8_t>& out,
                 int& kept, int& total, std::string& error, bool ligatures = false);

// dilc --subset-font <in> <out> <list> [--ligatures]: <list> names the .dil
// files, one a line.
int subset_font_main(const std::string& in, const std::string& out, const std::string& list, bool ligatures);

} // namespace dilc
