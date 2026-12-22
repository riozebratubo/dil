// DIL - colour glyphs: what makes an emoji a picture rather than a shape.
//
// Opt-in (`TEXT emoji`, DIL_TEXT_EMOJI, which needs DIL_TEXT_SHAPING): a face is
// asked whether it has colour tables, and a glyph of one is painted into a bitmap
// -- COLR v0 layers and v1 paint graphs through HarfBuzz's paint API onto a small
// software compositor (gradients, transforms, clips, blend modes), CBDT and sbix
// bitmaps by decoding the PNG and scaling it -- which dil_font.cpp then packs into
// an RGBA page of the atlas. Plain faces never get here.
#pragma once

#include <stdint.h>

#include <vector>

#include "dil/render/dil_font.h"

namespace dil {
namespace font {
namespace cx {
namespace colour {

#if defined(DIL_TEXT_EMOJI) && defined(DIL_TEXT_SHAPING)

struct Bitmap
{
    int                  w = 0, h = 0;
    float                left = 0.0f;   // of the bitmap's left edge from the pen, px
    float                top  = 0.0f;   // of its top edge from the face's baseline, px (up is negative)
    std::vector<uint8_t> rgba;          // straight alpha, top row first
};

// Whether the face has any colour table at all. Cached per face.
bool is_colour_face(Face* f);

// Paints glyph `gid` of `f` at `px` into `out`; false when this glyph has no
// colour form (a digit in an emoji font), which then draws as an ordinary shape.
bool render(Face* f, int gid, float px, Bitmap& out);

#else

inline bool is_colour_face(Face*) { return false; }

#endif

} // namespace colour
} // namespace cx
} // namespace font
} // namespace dil
