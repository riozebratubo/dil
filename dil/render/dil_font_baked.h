// DIL - baked faces: what font::write_baked() writes of a face, and what a
// build with no TrueType code in it (DIL_FONT_BAKED) reads in a font file's
// place.
//
// A device short of flash and of time carries no font files and nothing that
// reads them: a run of the app somewhere with both to spare (the simulator's
// --bake-glyphs) writes out the glyph atlas's first page and, for each face,
// the few numbers laying text out takes -- which characters it has, how far
// each moves the pen, its kerning pairs, its line metrics. That is all of a
// font the device ever asks for.
//
// Under DIL_FONT_BAKED this header also stands where stb_truetype.h does in
// dil_font.cpp: the same names, answered from those tables. A glyph index is
// then a place in the face's character table, from 1; 0 is still "not there".
// What cannot be answered -- an outline, a distance field, a glyph at a size
// that was not baked -- is nothing, and the font code draws a size that was
// not baked from the nearest that was (baked_scaled() there).
//
// Everything is in the byte order and layout of the machine that reads it,
// which is the one that wrote it or one like it: little-endian, 4-byte words.
#pragma once

#include <stdint.h>
#include <string.h>

namespace dil {
namespace font {

constexpr uint32_t kBakedMagic   = 0x474C4944u;   // "DILG"
constexpr uint32_t kBakedVersion = 2;

// The file: this, a block a face, one BakedGlyph a glyph, the page's pixels.
struct BakedHead
{
    uint32_t magic, version, page_w, page_h, white_x, white_y, faces, glyphs, gglyphs, pad;
};

// A face's block: this, `glyphs` BakedCp in code point order, `pairs`
// BakedPair in (g1, g2) order. `bytes` long, a multiple of four.
struct BakedFaceHead
{
    uint32_t bytes;
    uint32_t ttf_size;      // of the font file it was made from: to tell another's
    uint32_t weight;        // as it was registered (400 regular)
    uint32_t upem;
    int32_t  asc, desc, gap;            // unscaled, as stb's vertical metrics
    int32_t  under_pos, under_thick;    // the post table's, unscaled
    uint32_t has_post;
    uint32_t glyphs, pairs;
};

struct BakedCp
{
    uint32_t cp;
    uint16_t adv;   // unscaled
    uint16_t pad;
};

struct BakedPair
{
    uint16_t g1, g2;   // places in the character table, from 1
    int16_t  units;
    uint16_t pad;
};

struct BakedGlyph
{
    uint32_t key_lo, key_hi;
    float    u0, v0, u1, v1, x0, y0, x1, y1;
    uint32_t blank_kind;   // blank | kind << 8
};

} // namespace font
} // namespace dil

#ifdef DIL_FONT_BAKED

struct stbtt_fontinfo
{
    const unsigned char*     data = nullptr;   // the face's block
    int                      fontstart = 0, numGlyphs = 0, gpos = 0, kern = 0;
    dil::font::BakedFaceHead h{};
};

namespace dil_baked {

inline dil::font::BakedCp cp_at(const stbtt_fontinfo* f, uint32_t i)
{
    dil::font::BakedCp c;
    memcpy(&c, f->data + sizeof(dil::font::BakedFaceHead) + (size_t)i * sizeof c, sizeof c);
    return c;
}

inline dil::font::BakedPair pair_at(const stbtt_fontinfo* f, uint32_t i)
{
    dil::font::BakedPair p;
    memcpy(&p, f->data + sizeof(dil::font::BakedFaceHead) + (size_t)f->h.glyphs * sizeof(dil::font::BakedCp) +
                   (size_t)i * sizeof p,
           sizeof p);
    return p;
}

} // namespace dil_baked

// The block at `data`, `offset` 0. 0 when it is not one.
inline int stbtt_InitFont(stbtt_fontinfo* f, const unsigned char* data, int)
{
    memcpy(&f->h, data, sizeof f->h);
    const size_t need = sizeof f->h + (size_t)f->h.glyphs * sizeof(dil::font::BakedCp) +
                        (size_t)f->h.pairs * sizeof(dil::font::BakedPair);
    if (f->h.bytes < need || f->h.upem == 0 || f->h.asc == f->h.desc)
        return 0;
    f->data      = data;
    f->numGlyphs = (int)f->h.glyphs + 1;
    return 1;
}

inline int stbtt_GetNumberOfFonts(const unsigned char*) { return 1; }
inline int stbtt_GetFontOffsetForIndex(const unsigned char*, int i) { return i == 0 ? 0 : -1; }

inline int stbtt_FindGlyphIndex(const stbtt_fontinfo* f, int cp)
{
    uint32_t lo = 0, hi = f->h.glyphs;
    while (lo < hi)
    {
        const uint32_t mid = (lo + hi) / 2;
        const uint32_t at  = dil_baked::cp_at(f, mid).cp;
        if (at == (uint32_t)cp)
            return (int)mid + 1;
        if (at < (uint32_t)cp)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

inline void stbtt_GetGlyphHMetrics(const stbtt_fontinfo* f, int gi, int* adv, int* lsb)
{
    if (adv)
        *adv = gi >= 1 && (uint32_t)gi <= f->h.glyphs ? dil_baked::cp_at(f, (uint32_t)gi - 1).adv : 0;
    if (lsb)
        *lsb = 0;
}

inline void stbtt_GetFontVMetrics(const stbtt_fontinfo* f, int* asc, int* desc, int* gap)
{
    *asc  = f->h.asc;
    *desc = f->h.desc;
    *gap  = f->h.gap;
}

inline float stbtt_ScaleForPixelHeight(const stbtt_fontinfo* f, float px)
{
    return px / (float)(f->h.asc - f->h.desc);
}

inline float stbtt_ScaleForMappingEmToPixels(const stbtt_fontinfo* f, float px)
{
    return px / (float)f->h.upem;
}

// The pairs were written out whichever table they came from.
inline int stbtt__GetGlyphKernInfoAdvance(const stbtt_fontinfo* f, int g1, int g2)
{
    uint32_t       lo = 0, hi = f->h.pairs;
    const uint32_t want = ((uint32_t)g1 << 16) | (uint32_t)(g2 & 0xFFFF);
    while (lo < hi)
    {
        const uint32_t             mid = (lo + hi) / 2;
        const dil::font::BakedPair p   = dil_baked::pair_at(f, mid);
        const uint32_t             at  = ((uint32_t)p.g1 << 16) | p.g2;
        if (at == want)
            return p.units;
        if (at < want)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}
inline int stbtt__GetGlyphGPOSInfoAdvance(const stbtt_fontinfo*, int, int) { return 0; }

// No outlines here: nothing is rasterised.
inline void stbtt_GetGlyphBitmapBoxSubpixel(const stbtt_fontinfo*, int, float, float, float, float, int* x0, int* y0,
                                            int* x1, int* y1)
{
    *x0 = *y0 = *x1 = *y1 = 0;
}
inline void stbtt_MakeGlyphBitmapSubpixelPrefilter(const stbtt_fontinfo*, unsigned char*, int, int, int, float, float,
                                                   float, float, int, int, float*, float*, int)
{
}
inline unsigned char* stbtt_GetGlyphSDF(const stbtt_fontinfo*, float, int, int, unsigned char, float, int*, int*,
                                        int*, int*)
{
    return nullptr;
}
inline void stbtt_FreeSDF(unsigned char*, void*) {}

#endif   // DIL_FONT_BAKED
