// DIL - complex text: right-to-left and mixed-direction paragraphs, shaped scripts,
// colour emoji. What dil_font.cpp's lay_out(), draw() and hit() hand a paragraph to
// when it needs more than a glyph per character in a row.
//
// Opt-in, in three steps that each include the one before (dil/cmake/dil_text.cmake):
//
//     TEXT bidi      DIL_TEXT_BIDI      UAX #9 reordering, a glyph per character
//     TEXT shaping   DIL_TEXT_SHAPING   HarfBuzz: joining, ligatures, marks, Indic
//     TEXT emoji     DIL_TEXT_EMOJI     colour glyphs (CBDT bitmaps, COLR layers)
//
// Without DIL_TEXT_BIDI everything here is an inline no-op and none of it is
// compiled. With it, only a paragraph that needs it goes this way -- one with a
// right-to-left character, a script that needs shaping (shaping on), or an emoji
// (emoji on); plain Latin, Greek, Cyrillic and CJK text is laid out and drawn as
// it always was, so enabling the feature moves nothing on a screen without such
// text. Not part of the font API: dil_font.cpp is the only caller.
#pragma once

#include "dil/render/dil_font.h"

namespace dil {
namespace font {
namespace cx {

#ifdef DIL_TEXT_BIDI

inline constexpr bool enabled() { return true; }

// Whether [b, e) -- one paragraph, no newline -- needs the complex path.
bool needs_complex(const char* b, const char* e, const Style& st);

// Lays [from, to) of `base`, one paragraph, out as lines appended to `out`.
void layout_paragraph(Layout& out, const Style& st, const Span* spans, int span_count,
                      const char* base, size_t from, size_t to, float wrap_w, Wrap wrap);

// Lays [from, to) out as one line no wider than `limit`, ending in an ellipsis
// where it was cut, and appends it to `out`. Newlines in the range are skipped.
// `more`: text follows the range (a line limit cut it at a line break), so a
// Right elide ends in the ellipsis even when the range fits, as a line that is
// not complex does.
void layout_elided(Layout& out, const Style& st, const Span* spans, int span_count,
                   const char* base, size_t from, size_t to, float limit, Elide elide, bool more = false);

// Draws a complex line, its left edge at x and its top at y.
void draw_line(DrawList* dl, const Layout& lay, const Line& ln, const Span* spans, int span_count,
               float x, float y, uint32_t col);

// The byte offset of the character at `x` from the line's left edge, or kNoHit.
size_t hit_line(const Layout& lay, const Line& ln, float x);

#ifdef DIL_TEXT_SHAPING
// The HarfBuzz font (an hb_font_t*, scaled to the face's units) for a face, or
// null: what the colour painter and anything else built on HarfBuzz asks for.
void* hb_font_of(Face* f);
#endif

// Whether a line that is not complex reads right to left, for implicit
// alignment: it has no strong right-to-left character, so it does only when it
// has no strong character at all and the style says so.
bool plain_line_rtl(const Style& st, const char* base, const Line& ln);

#else

inline constexpr bool enabled() { return false; }
inline bool needs_complex(const char*, const char*, const Style&) { return false; }
inline void layout_paragraph(Layout&, const Style&, const Span*, int, const char*, size_t, size_t,
                             float, Wrap) {}
inline void layout_elided(Layout&, const Style&, const Span*, int, const char*, size_t, size_t,
                          float, Elide, bool = false) {}
inline void draw_line(DrawList*, const Layout&, const Line&, const Span*, int, float, float,
                      uint32_t) {}
inline size_t hit_line(const Layout&, const Line&, float) { return kNoHit; }
inline bool plain_line_rtl(const Style& st, const char*, const Line&) { return st.rtl_default; }

#endif

} // namespace cx
} // namespace font
} // namespace dil
