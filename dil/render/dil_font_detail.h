// DIL - what dil_font.cpp lends the complex-text path (dil_textcx.cpp): the face
// internals it must not duplicate, and the glyph-id half of the atlas.
//
// Not part of the font API: only dil/render and dil/doc include it.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "dil/render/dil_font.h"

namespace dil {
namespace font {
namespace detail {

// A code point's UTF-8 decoding, as lay_out() does it: bytes consumed, at least 1.
int utf8_next(const char* s, const char* end, char32_t* out);

// A style as it applies at one byte: the face, size, thickening and slant.
struct Res
{
    Face* face  = nullptr;
    float px    = 0.0f;
    int   bold  = 0;
    bool  slant = false;
};
Res resolve_at(const Style& st, const Span* spans, int n, size_t byte);

// The colour a span gives the run at `byte`, or `base`.
uint32_t colour_at(const Span* spans, int n, size_t byte, uint32_t base);

// The face a code point is drawn from: `f`, or another loaded face that has it.
Face* face_for_cp(Face* f, char32_t cp);

// The glyph `f` has for a code point; 0 when it has none (no fallback).
int glyph_of(Face* f, char32_t cp);

// px per font unit at this size, the scale every metric below is made with.
float unit_scale(Face* f, float px);
int   units_per_em(Face* f);

// A glyph's advance in px, by glyph index.
float glyph_advance_px(Face* f, int gid, float px);

// The font file as loaded, for a shaper: bytes, length and the offset of the font in it.
const uint8_t* file_bytes(Face* f, size_t* size, int* offset);

// A unique small number for a face, to key caches by.
uint32_t face_id(Face* f);

// A glyph's outline in font units, y up, as the font has it (
// PathText). `op` is 0 move, 1 line, 2 quadratic (one control, cx/cy), 3
// cubic (cx/cy then cx1/cy1). Returns how many points.
struct OutlinePt
{
    uint8_t op;
    float   x, y, cx, cy, cx1, cy1;
};
int glyph_outline(Face* f, int gid, std::vector<OutlinePt>& out);

// The kerning between two glyphs, in px; and the face's ascent in px.
float kern_px(Face* f, int g1, int g2, float px);
// Whether the face's pairs are in its old kern table rather than GPOS: what
// DIL's HarfBuzz, built without legacy kern (HB_NO_LEGACY), does not apply.
// False when GPOS has pairs of its own, even ones only HarfBuzz reads.
bool kerns_by_table(Face* f);
// How many pairs past ASCII the face remembers (kern()'s map), for the tests.
size_t kern_pairs_held(Face* f);
float ascent_px(Face* f, float px);

// The decoration of the span at `byte`; 0 for none.
uint8_t deco_at(const Span* spans, int n, size_t byte);

// The first span over `byte` (-1: none), found by halving while an
// OrderedSpans for these spans is alive and they are in order; `next` gets the
// first span ending after `byte` then, and -1 otherwise. See dil_font.cpp.
int span_at(const Span* spans, int n, size_t byte, int* next);

// Says, for as long as it lives, which spans the calling thread is laying out
// or drawing, so that span_at() need not walk them when they are in order.
class OrderedSpans
{
public:
    OrderedSpans(const Span* spans, int n);
    ~OrderedSpans();
    OrderedSpans(const OrderedSpans&)            = delete;
    OrderedSpans& operator=(const OrderedSpans&) = delete;

private:
    const Span* was_spans_;
    int         was_n_;
};

// Lets a Style with `sdf` draw distance-field glyphs: what use_sdf_text()
// (dil_text_sdf.cpp) calls, and the only way stbtt_GetGlyphSDF is reached.
void enable_sdf();

// The system rasteriser behind set_raster() (dil_font_dwrite.cpp): one glyph
// of a face's bytes (`face_index` within a collection, `bold` the synthetic
// weight: 0 none, 1 a medium, 2 a bold, as stb's) at an em size in px, as coverage -- 1 byte a pixel, or 3 (R, G, B)
// when `lcd` -- with its box relative to the pen on the baseline.
struct SysGlyph
{
    std::vector<uint8_t> px;
    int w = 0, h = 0, left = 0, top = 0;
};
struct SysRaster
{
    bool (*glyph)(uint32_t face_id, const uint8_t* data, size_t size, int face_index, int gi, float em_px,
                  int bold, bool lcd, SysGlyph& out) = nullptr;
    // ClearType can be drawn now: the backend has the blend it needs.
    bool (*lcd_ok)() = nullptr;
};
// Installed (non-null) or taken away (null, back to stb), with the mode.
void set_sys_raster(const SysRaster* r, Raster mode);

// Draws one glyph by index at the pen (x, y = top of the line). Returns false when
// the atlas has no room this frame.
bool put_gid(DrawList* dl, Face* f, float px, int gid, int bold, bool slant, float x, float y,
             uint32_t col, bool* is_colour_unused = nullptr);

} // namespace detail
} // namespace font
} // namespace dil
