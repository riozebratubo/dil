// DIL - fonts and the glyph atlas. See dil_font.h.
//
// A glyph is rasterised the first time a (face, size, code point) is asked for
// and packed into an atlas page; pages are 1024x1024 single-channel textures,
// sampled as white with the byte as the alpha, so glyphs and solid geometry
// come out of the same texture and a whole screen is usually one draw call.
//
// The numbers here are deliberately the ones DIL's screens were measured
// against: the ascent is truncated away from zero, a line advances by the pixel
// size rather than by ascent + descent + gap, a line wraps where UAX #14 lets
// it (dil_linebreak.h) or, when one word cannot fit, mid-word, and glyphs are
// rasterised with 2x horizontal oversampling. Every layout DIL was measured
// with on a device went through those rules.
//
// What is new here: a size is rasterised at the size it is drawn at, rather
// than one baked size scaled to it. A TrueType advance is linear in the pixel
// size, so the metrics come out the same anyway -- the glyphs are simply sharp
// at every size.

#include "dil/render/dil_font.h"
#include "dil/render/dil_linebreak.h"

#include "dil/render/dil_gpu.h"
#ifdef DIL_SOFT
#include "dil/render/dil_soft.h"
#include "dil/runtime/dil_log.h"
#endif
#if defined(DIL_FONT_BAKED) && !defined(DIL_SOFT)
#error "DIL_FONT_BAKED is a software build's: the baked page is drawn from where the program carries it"
#endif
#include "dil/render/dil_font_detail.h"
#include "dil/render/dil_textcx.h"
#include "dil/render/dil_textcolor.h"
#include "dil/render/dil_hyphen.h"
#include "dil/runtime/dil_case.h"
#include "dil/runtime/dil_local_path.h"

#include <algorithm>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <unordered_map>
#include <vector>

// The vendored headers are left exactly as they came, so their warnings are
// turned off here rather than edited out of them: they define more of stb than
// DIL calls, and fopen is deliberate -- the _s variants exist on one compiler.
#ifdef _MSC_VER
#pragma warning(disable : 4505)   // unreferenced static function removed
#pragma warning(disable : 4996)   // fopen
#endif

// The packer first: stb_truetype defines a stub packer of its own when it does
// not find a real one already included, and the two then collide.
#define STBRP_STATIC
#define STB_RECT_PACK_IMPLEMENTATION
#include "dil/third_party/stb_rect_pack.h"

#ifdef DIL_FONT_BAKED
// No font files and nothing that reads them: the same names, answered from
// the tables a run of the app wrote out.
#include "dil/render/dil_font_baked.h"
#else
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "dil/third_party/stb_truetype.h"
#ifdef DIL_SOFT
#include "dil/render/dil_font_baked.h"
#endif
#endif

namespace dil {
namespace font {

//-----------------------------------------------------------------------------
// A face
//-----------------------------------------------------------------------------

struct Face
{
    std::vector<uint8_t> owned;     // empty when the bytes are borrowed
    const uint8_t*       data = nullptr;
    size_t               size = 0;      // of the file, for a shaper
    stbtt_fontinfo       info{};

    int asc_u = 0, desc_u = 0, gap_u = 0;   // unscaled vertical metrics
    uint32_t id = 0;

    // Two lookups a run of text does per character, both of which cost a binary
    // search through the font's tables without them.
    std::unordered_map<uint32_t, int> gi;      // code point -> glyph index
    std::unordered_map<int, int>      adv;     // glyph index -> unscaled advance

    // ASCII skips both maps: its glyph index and unscaled advance, -1 until
    // first asked for. And the last scale worked out, since a run asks for the
    // same size over and over (stb divides by the font's height on every call).
    int   ascii_gi[128];
    int   ascii_adv[128];
    float scale_px = -1.0f, scale = 0.0f;
    bool  scale_em = false;

    // Pair kerning (kern()): the table that answers, found on load -- 0 none,
    // 1 GPOS, 2 kern -- and the answers, in font units, since stb walks every
    // GPOS lookup or bisects the kern table for each pair. Printable ASCII
    // pairs in a table made on first use (kKernUnknown until asked), the rest
    // by code point pair -- only for a first glyph some pair starts with
    // (`lefts`, a bit a glyph, made on first use), so CJK text, whose
    // ideographs start none, fills no map. `gpos_pairs`: GPOS has pairs that
    // HarfBuzz applies though stb cannot read them (GPOS 1.1, an Extension
    // lookup), so a shaped run must not add the kern table's on top.
    int                                   kern_src = 0;
    bool                                  gpos_pairs = false;
    std::vector<int16_t>                  ascii_kern;
    std::vector<uint8_t>                  lefts;
    std::unordered_map<uint64_t, int16_t> pair_kern;

    Face()
    {
        for (int i = 0; i < 128; ++i)
            ascii_gi[i] = ascii_adv[i] = -1;
    }
};

namespace {

// How a size becomes a scale. DIL's own is the pixel height of the line
// (stb's ScaleForPixelHeight: ascent - descent = px); `font.pixelSize`,
// CSS's `px` and Slint's are the em (ScaleForMappingEmToPixels), which for
// Roboto is a sixth smaller. A style that wants the em turns the second on
// once, before any text is measured (see set_em_sizes in dil_font.h).
bool g_em_sizes = false;

// set_kerning(): pair kerning between neighbours, on.
bool g_kerning = true;

float scale_for(Face* f, float px)
{
    if (px != f->scale_px || g_em_sizes != f->scale_em)
    {
        f->scale    = g_em_sizes ? stbtt_ScaleForMappingEmToPixels(&f->info, px)
                                 : stbtt_ScaleForPixelHeight(&f->info, px);
        f->scale_px = px;
        f->scale_em = g_em_sizes;
    }
    return f->scale;
}

// A page of the atlas, in pixels a side. A megabyte for the first glyph is
// nothing on a phone and everything on a small board: a build may say
// otherwise (DIL_FONT_PAGE_SIZE; dil_embedded_app() says 256, 64 KB). A page
// that fills is followed by another, and the one drawn from longest ago is
// wiped for reuse, so a smaller one costs glyphs rasterised again, not text.
#ifndef DIL_FONT_PAGE_SIZE
#define DIL_FONT_PAGE_SIZE 1024
#endif
constexpr int kPageW      = DIL_FONT_PAGE_SIZE;
constexpr int kPageH      = DIL_FONT_PAGE_SIZE;

// A page's texture. The software renderer reads the page where it is
// (dil_soft.h): a copy of it would be the atlas held twice.
inline TextureId page_texture(bool color, const void* pixels)
{
#ifdef DIL_SOFT
    return soft::create_texture_view(kPageW, kPageH, color ? gpu::Format::RGBA8 : gpu::Format::R8, pixels);
#else
    return gpu::create_texture(kPageW, kPageH, color ? gpu::Format::RGBA8 : gpu::Format::R8, pixels);
#endif
}
constexpr int kMaxPages   = 8;
constexpr int kMaxColorPages = 4;
constexpr int kOversample = 2;    // horizontal; vertical oversampling is 1
constexpr int kGutter     = 1;    // transparent pixels between packed glyphs

struct Rasterised
{
    int   page  = -1;             // index into State::pages
    float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;   // from the pen, line top
    bool  blank = true;           // a space: measured, never drawn
    // 0 a shape (R8 page, tinted by the text colour), 1 a colour glyph (RGBA page,
    // drawn as it is), 2 a glyph that has no colour form though its face does,
    // 3 a system-rasterised (hinted) shape on an R8 page, 4 a ClearType one on
    // an RGBA page (Variant::LcdText) -- both put on whole device pixels.
    uint8_t kind = 0;
};

struct Page
{
    TextureId               tex = 0;
    std::vector<uint8_t>    pix;             // kept, so a lost context re-uploads
    stbrp_context           rp{};
    std::vector<stbrp_node> nodes;
    uint64_t                last_used = 0;   // the frame a glyph on it was last drawn
    bool                    color = false;   // RGBA, for colour glyphs; else R8
    // The rows written since the texture last had them (flush_uploads()):
    // empty while dirty_y0 >= dirty_y1.
    int                     dirty_y0 = 0, dirty_y1 = 0;
    // Wiped since the texture last had its pixels (evict_page(), reset_atlas()):
    // glyphs drawn before now name other ink, so the upload moves the texture's
    // version. A glyph added where the page was empty changes nothing drawn
    // before, and its upload leaves the version alone (quiet_texture_notes()).
    bool                    wiped = false;
#ifdef DIL_SOFT
    // adopt_baked(): the page's pixels where the program carries them, and
    // `pix` empty. Nothing is added to such a page; thaw() makes it an
    // ordinary one for whatever has to write to it.
    const uint8_t*          baked = nullptr;
    const uint8_t* pixels() const { return baked ? baked : pix.data(); }
#else
    const uint8_t* pixels() const { return pix.data(); }
#endif

    void dirty(int y0, int y1)
    {
        if (dirty_y0 >= dirty_y1)
        {
            dirty_y0 = y0;
            dirty_y1 = y1;
            return;
        }
        dirty_y0 = y0 < dirty_y0 ? y0 : dirty_y0;
        dirty_y1 = y1 > dirty_y1 ? y1 : dirty_y1;
    }
};

// A pinned block of page 0 (pinned_block()): where it is.
struct Pinned
{
    int x = 0, y = 0, w = 0, h = 0;
    std::vector<uint8_t> px;   // kept, so reset_atlas() can pack it again
};

// One entry of the family registry: what was asked for and what answers it.
struct Registered
{
    std::string family;
    int         weight = 400;
    bool        italic = false;
    Face*       face   = nullptr;
    // Found by the host's resolver (a platform font, or a miss remembered),
    // rather than registered by the app: FONTS, a FontLoader.
    bool        platform = false;
};

struct State
{
    std::vector<Face*> faces;
    Face*              def    = nullptr;
    float              def_px = 16.0f;
    float              def_scale = 0.0f;   // set_default_scale(): the scale def_px is for; 0, def_px is pixels
    std::string        def_family;
    // set_style_family(): the style's face, used only once the app registered
    // it itself (FONTS, a FontLoader) -- a platform copy of the family does
    // not count, so a phone's own Roboto Flex does not opt an app in.
    std::string        style_family;

    // set_app_font(): the family and the size in dp, and the scale of the
    // frame being built, which turns that size into px.
    std::string app_family;
    float       app_dp      = 0.0f;
    float       frame_scale = 1.0f;

    std::vector<Registered> registry;
    Resolver                resolver = nullptr;
    FallbackLoader          fallback = nullptr;
    uint32_t                generation = 0;

    // Every file already read, so one face is one object however it was asked
    // for; select() leans on that.
    std::vector<std::pair<std::string, Face*>> by_path;

    // Pointers, not values: stbrp_context holds pointers into itself, so a page
    // must never be moved once it is packing.
    std::vector<Page*> pages;
    int  white_x = 0, white_y = 0;
    int  gen     = -1;            // the graphics generation the pages were made in

    std::unordered_map<uint64_t, Rasterised> glyphs;
    // The same by glyph index rather than code point, for what a shaper produced
    // (dil_textcx.cpp): there is no code point to key a ligature by.
    std::unordered_map<uint64_t, Rasterised> gglyphs;
    std::unordered_map<uint64_t, Rasterised> cglyphs;   // colour glyphs, by glyph index
    // Distance-field glyphs (Style::sdf), one size each: their boxes are kSdfPx's,
    // from the pen on the baseline rather than from the line's top.
    std::unordered_map<uint64_t, Rasterised> sglyphs;
    // ClearType glyphs (set_raster(DWriteClearType)), on RGBA pages: R, G, B
    // coverage and their most in A.
    std::unordered_map<uint64_t, Rasterised> lglyphs;
    std::vector<uint8_t>                     scratch;

    // Counted by frame_begin(): what a page's last_used is compared with, so
    // a page drawn from in this frame is never the one wiped to make room.
    uint64_t frame = 1;

    // atlas_epoch(): moved by every wipe.
    uint32_t epoch = 1;

    std::vector<Pinned> pinned;
#ifdef DIL_FONT_BAKED
    // Face, weight and size of what was baked -- a glyph's key without its
    // code point -- in order: where baked_scaled() looks for the nearest size.
    std::vector<uint64_t> baked_sets;
#endif
};

State& st()
{
    static State s;
    return s;
}

//-- UTF-8 --------------------------------------------------------------------

// Bytes consumed, never 0 while there is input: a malformed byte is one
// replacement character, as every forgiving UTF-8 decoder does.
int utf8_raw(const char* s, const char* end, char32_t* out)
{
    const unsigned char c = (unsigned char)*s;
    if (c < 0x80)
    {
        *out = (char32_t)c;
        return 1;
    }

    int      n = 0;
    char32_t cp = 0;
    if ((c & 0xE0) == 0xC0)      { n = 2; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { n = 3; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { n = 4; cp = c & 0x07; }
    else                         { *out = 0xFFFD; return 1; }

    if (end - s < n)
    {
        *out = 0xFFFD;
        return 1;
    }
    for (int i = 1; i < n; ++i)
    {
        const unsigned char k = (unsigned char)s[i];
        if ((k & 0xC0) != 0x80)
        {
            *out = 0xFFFD;
            return 1;
        }
        cp = (cp << 6) | (k & 0x3F);
    }
    *out = cp;
    return n;
}

#ifdef __APPLE__
// A letter and the combining marks after it, read as the one letter they make
// where Unicode has it: a Mac's volumes (HFS+, FAT, a share) hand names over
// taken apart ("c" + U+0327 for "ç"), and this path, which places no mark by
// the font's own tables, drew each mark over the letter after it. Canonical
// pairs with a mark of U+0300..U+036F, from the UCD (python's unicodedata,
// NFC); the bytes consumed are the letter's and its marks'.
struct Composed
{
    uint32_t key;   // (letter << 8) | (mark - 0x300)
    uint16_t to;
};
const Composed kComposed[] = {
    {0x004100, 0x00C0}, {0x004101, 0x00C1}, {0x004102, 0x00C2}, {0x004103, 0x00C3}, {0x004104, 0x0100}, {0x004106, 0x0102},
    {0x004107, 0x0226}, {0x004108, 0x00C4}, {0x004109, 0x1EA2}, {0x00410A, 0x00C5}, {0x00410C, 0x01CD}, {0x00410F, 0x0200},
    {0x004111, 0x0202}, {0x004123, 0x1EA0}, {0x004125, 0x1E00}, {0x004128, 0x0104}, {0x004140, 0x00C0}, {0x004141, 0x00C1},
    {0x004207, 0x1E02}, {0x004223, 0x1E04}, {0x004231, 0x1E06}, {0x004301, 0x0106}, {0x004302, 0x0108}, {0x004307, 0x010A},
    {0x00430C, 0x010C}, {0x004327, 0x00C7}, {0x004341, 0x0106}, {0x004407, 0x1E0A}, {0x00440C, 0x010E}, {0x004423, 0x1E0C},
    {0x004427, 0x1E10}, {0x00442D, 0x1E12}, {0x004431, 0x1E0E}, {0x004500, 0x00C8}, {0x004501, 0x00C9}, {0x004502, 0x00CA},
    {0x004503, 0x1EBC}, {0x004504, 0x0112}, {0x004506, 0x0114}, {0x004507, 0x0116}, {0x004508, 0x00CB}, {0x004509, 0x1EBA},
    {0x00450C, 0x011A}, {0x00450F, 0x0204}, {0x004511, 0x0206}, {0x004523, 0x1EB8}, {0x004527, 0x0228}, {0x004528, 0x0118},
    {0x00452D, 0x1E18}, {0x004530, 0x1E1A}, {0x004540, 0x00C8}, {0x004541, 0x00C9}, {0x004607, 0x1E1E}, {0x004701, 0x01F4},
    {0x004702, 0x011C}, {0x004704, 0x1E20}, {0x004706, 0x011E}, {0x004707, 0x0120}, {0x00470C, 0x01E6}, {0x004727, 0x0122},
    {0x004741, 0x01F4}, {0x004802, 0x0124}, {0x004807, 0x1E22}, {0x004808, 0x1E26}, {0x00480C, 0x021E}, {0x004823, 0x1E24},
    {0x004827, 0x1E28}, {0x00482E, 0x1E2A}, {0x004900, 0x00CC}, {0x004901, 0x00CD}, {0x004902, 0x00CE}, {0x004903, 0x0128},
    {0x004904, 0x012A}, {0x004906, 0x012C}, {0x004907, 0x0130}, {0x004908, 0x00CF}, {0x004909, 0x1EC8}, {0x00490C, 0x01CF},
    {0x00490F, 0x0208}, {0x004911, 0x020A}, {0x004923, 0x1ECA}, {0x004928, 0x012E}, {0x004930, 0x1E2C}, {0x004940, 0x00CC},
    {0x004941, 0x00CD}, {0x004944, 0x1E2E}, {0x004A02, 0x0134}, {0x004B01, 0x1E30}, {0x004B0C, 0x01E8}, {0x004B23, 0x1E32},
    {0x004B27, 0x0136}, {0x004B31, 0x1E34}, {0x004B41, 0x1E30}, {0x004C01, 0x0139}, {0x004C0C, 0x013D}, {0x004C23, 0x1E36},
    {0x004C27, 0x013B}, {0x004C2D, 0x1E3C}, {0x004C31, 0x1E3A}, {0x004C41, 0x0139}, {0x004D01, 0x1E3E}, {0x004D07, 0x1E40},
    {0x004D23, 0x1E42}, {0x004D41, 0x1E3E}, {0x004E00, 0x01F8}, {0x004E01, 0x0143}, {0x004E03, 0x00D1}, {0x004E07, 0x1E44},
    {0x004E0C, 0x0147}, {0x004E23, 0x1E46}, {0x004E27, 0x0145}, {0x004E2D, 0x1E4A}, {0x004E31, 0x1E48}, {0x004E40, 0x01F8},
    {0x004E41, 0x0143}, {0x004F00, 0x00D2}, {0x004F01, 0x00D3}, {0x004F02, 0x00D4}, {0x004F03, 0x00D5}, {0x004F04, 0x014C},
    {0x004F06, 0x014E}, {0x004F07, 0x022E}, {0x004F08, 0x00D6}, {0x004F09, 0x1ECE}, {0x004F0B, 0x0150}, {0x004F0C, 0x01D1},
    {0x004F0F, 0x020C}, {0x004F11, 0x020E}, {0x004F1B, 0x01A0}, {0x004F23, 0x1ECC}, {0x004F28, 0x01EA}, {0x004F40, 0x00D2},
    {0x004F41, 0x00D3}, {0x005001, 0x1E54}, {0x005007, 0x1E56}, {0x005041, 0x1E54}, {0x005201, 0x0154}, {0x005207, 0x1E58},
    {0x00520C, 0x0158}, {0x00520F, 0x0210}, {0x005211, 0x0212}, {0x005223, 0x1E5A}, {0x005227, 0x0156}, {0x005231, 0x1E5E},
    {0x005241, 0x0154}, {0x005301, 0x015A}, {0x005302, 0x015C}, {0x005307, 0x1E60}, {0x00530C, 0x0160}, {0x005323, 0x1E62},
    {0x005326, 0x0218}, {0x005327, 0x015E}, {0x005341, 0x015A}, {0x005407, 0x1E6A}, {0x00540C, 0x0164}, {0x005423, 0x1E6C},
    {0x005426, 0x021A}, {0x005427, 0x0162}, {0x00542D, 0x1E70}, {0x005431, 0x1E6E}, {0x005500, 0x00D9}, {0x005501, 0x00DA},
    {0x005502, 0x00DB}, {0x005503, 0x0168}, {0x005504, 0x016A}, {0x005506, 0x016C}, {0x005508, 0x00DC}, {0x005509, 0x1EE6},
    {0x00550A, 0x016E}, {0x00550B, 0x0170}, {0x00550C, 0x01D3}, {0x00550F, 0x0214}, {0x005511, 0x0216}, {0x00551B, 0x01AF},
    {0x005523, 0x1EE4}, {0x005524, 0x1E72}, {0x005528, 0x0172}, {0x00552D, 0x1E76}, {0x005530, 0x1E74}, {0x005540, 0x00D9},
    {0x005541, 0x00DA}, {0x005544, 0x01D7}, {0x005603, 0x1E7C}, {0x005623, 0x1E7E}, {0x005700, 0x1E80}, {0x005701, 0x1E82},
    {0x005702, 0x0174}, {0x005707, 0x1E86}, {0x005708, 0x1E84}, {0x005723, 0x1E88}, {0x005740, 0x1E80}, {0x005741, 0x1E82},
    {0x005807, 0x1E8A}, {0x005808, 0x1E8C}, {0x005900, 0x1EF2}, {0x005901, 0x00DD}, {0x005902, 0x0176}, {0x005903, 0x1EF8},
    {0x005904, 0x0232}, {0x005907, 0x1E8E}, {0x005908, 0x0178}, {0x005909, 0x1EF6}, {0x005923, 0x1EF4}, {0x005940, 0x1EF2},
    {0x005941, 0x00DD}, {0x005A01, 0x0179}, {0x005A02, 0x1E90}, {0x005A07, 0x017B}, {0x005A0C, 0x017D}, {0x005A23, 0x1E92},
    {0x005A31, 0x1E94}, {0x005A41, 0x0179}, {0x006100, 0x00E0}, {0x006101, 0x00E1}, {0x006102, 0x00E2}, {0x006103, 0x00E3},
    {0x006104, 0x0101}, {0x006106, 0x0103}, {0x006107, 0x0227}, {0x006108, 0x00E4}, {0x006109, 0x1EA3}, {0x00610A, 0x00E5},
    {0x00610C, 0x01CE}, {0x00610F, 0x0201}, {0x006111, 0x0203}, {0x006123, 0x1EA1}, {0x006125, 0x1E01}, {0x006128, 0x0105},
    {0x006140, 0x00E0}, {0x006141, 0x00E1}, {0x006207, 0x1E03}, {0x006223, 0x1E05}, {0x006231, 0x1E07}, {0x006301, 0x0107},
    {0x006302, 0x0109}, {0x006307, 0x010B}, {0x00630C, 0x010D}, {0x006327, 0x00E7}, {0x006341, 0x0107}, {0x006407, 0x1E0B},
    {0x00640C, 0x010F}, {0x006423, 0x1E0D}, {0x006427, 0x1E11}, {0x00642D, 0x1E13}, {0x006431, 0x1E0F}, {0x006500, 0x00E8},
    {0x006501, 0x00E9}, {0x006502, 0x00EA}, {0x006503, 0x1EBD}, {0x006504, 0x0113}, {0x006506, 0x0115}, {0x006507, 0x0117},
    {0x006508, 0x00EB}, {0x006509, 0x1EBB}, {0x00650C, 0x011B}, {0x00650F, 0x0205}, {0x006511, 0x0207}, {0x006523, 0x1EB9},
    {0x006527, 0x0229}, {0x006528, 0x0119}, {0x00652D, 0x1E19}, {0x006530, 0x1E1B}, {0x006540, 0x00E8}, {0x006541, 0x00E9},
    {0x006607, 0x1E1F}, {0x006701, 0x01F5}, {0x006702, 0x011D}, {0x006704, 0x1E21}, {0x006706, 0x011F}, {0x006707, 0x0121},
    {0x00670C, 0x01E7}, {0x006727, 0x0123}, {0x006741, 0x01F5}, {0x006802, 0x0125}, {0x006807, 0x1E23}, {0x006808, 0x1E27},
    {0x00680C, 0x021F}, {0x006823, 0x1E25}, {0x006827, 0x1E29}, {0x00682E, 0x1E2B}, {0x006831, 0x1E96}, {0x006900, 0x00EC},
    {0x006901, 0x00ED}, {0x006902, 0x00EE}, {0x006903, 0x0129}, {0x006904, 0x012B}, {0x006906, 0x012D}, {0x006908, 0x00EF},
    {0x006909, 0x1EC9}, {0x00690C, 0x01D0}, {0x00690F, 0x0209}, {0x006911, 0x020B}, {0x006923, 0x1ECB}, {0x006928, 0x012F},
    {0x006930, 0x1E2D}, {0x006940, 0x00EC}, {0x006941, 0x00ED}, {0x006944, 0x1E2F}, {0x006A02, 0x0135}, {0x006A0C, 0x01F0},
    {0x006B01, 0x1E31}, {0x006B0C, 0x01E9}, {0x006B23, 0x1E33}, {0x006B27, 0x0137}, {0x006B31, 0x1E35}, {0x006B41, 0x1E31},
    {0x006C01, 0x013A}, {0x006C0C, 0x013E}, {0x006C23, 0x1E37}, {0x006C27, 0x013C}, {0x006C2D, 0x1E3D}, {0x006C31, 0x1E3B},
    {0x006C41, 0x013A}, {0x006D01, 0x1E3F}, {0x006D07, 0x1E41}, {0x006D23, 0x1E43}, {0x006D41, 0x1E3F}, {0x006E00, 0x01F9},
    {0x006E01, 0x0144}, {0x006E03, 0x00F1}, {0x006E07, 0x1E45}, {0x006E0C, 0x0148}, {0x006E23, 0x1E47}, {0x006E27, 0x0146},
    {0x006E2D, 0x1E4B}, {0x006E31, 0x1E49}, {0x006E40, 0x01F9}, {0x006E41, 0x0144}, {0x006F00, 0x00F2}, {0x006F01, 0x00F3},
    {0x006F02, 0x00F4}, {0x006F03, 0x00F5}, {0x006F04, 0x014D}, {0x006F06, 0x014F}, {0x006F07, 0x022F}, {0x006F08, 0x00F6},
    {0x006F09, 0x1ECF}, {0x006F0B, 0x0151}, {0x006F0C, 0x01D2}, {0x006F0F, 0x020D}, {0x006F11, 0x020F}, {0x006F1B, 0x01A1},
    {0x006F23, 0x1ECD}, {0x006F28, 0x01EB}, {0x006F40, 0x00F2}, {0x006F41, 0x00F3}, {0x007001, 0x1E55}, {0x007007, 0x1E57},
    {0x007041, 0x1E55}, {0x007201, 0x0155}, {0x007207, 0x1E59}, {0x00720C, 0x0159}, {0x00720F, 0x0211}, {0x007211, 0x0213},
    {0x007223, 0x1E5B}, {0x007227, 0x0157}, {0x007231, 0x1E5F}, {0x007241, 0x0155}, {0x007301, 0x015B}, {0x007302, 0x015D},
    {0x007307, 0x1E61}, {0x00730C, 0x0161}, {0x007323, 0x1E63}, {0x007326, 0x0219}, {0x007327, 0x015F}, {0x007341, 0x015B},
    {0x007407, 0x1E6B}, {0x007408, 0x1E97}, {0x00740C, 0x0165}, {0x007423, 0x1E6D}, {0x007426, 0x021B}, {0x007427, 0x0163},
    {0x00742D, 0x1E71}, {0x007431, 0x1E6F}, {0x007500, 0x00F9}, {0x007501, 0x00FA}, {0x007502, 0x00FB}, {0x007503, 0x0169},
    {0x007504, 0x016B}, {0x007506, 0x016D}, {0x007508, 0x00FC}, {0x007509, 0x1EE7}, {0x00750A, 0x016F}, {0x00750B, 0x0171},
    {0x00750C, 0x01D4}, {0x00750F, 0x0215}, {0x007511, 0x0217}, {0x00751B, 0x01B0}, {0x007523, 0x1EE5}, {0x007524, 0x1E73},
    {0x007528, 0x0173}, {0x00752D, 0x1E77}, {0x007530, 0x1E75}, {0x007540, 0x00F9}, {0x007541, 0x00FA}, {0x007544, 0x01D8},
    {0x007603, 0x1E7D}, {0x007623, 0x1E7F}, {0x007700, 0x1E81}, {0x007701, 0x1E83}, {0x007702, 0x0175}, {0x007707, 0x1E87},
    {0x007708, 0x1E85}, {0x00770A, 0x1E98}, {0x007723, 0x1E89}, {0x007740, 0x1E81}, {0x007741, 0x1E83}, {0x007807, 0x1E8B},
    {0x007808, 0x1E8D}, {0x007900, 0x1EF3}, {0x007901, 0x00FD}, {0x007902, 0x0177}, {0x007903, 0x1EF9}, {0x007904, 0x0233},
    {0x007907, 0x1E8F}, {0x007908, 0x00FF}, {0x007909, 0x1EF7}, {0x00790A, 0x1E99}, {0x007923, 0x1EF5}, {0x007940, 0x1EF3},
    {0x007941, 0x00FD}, {0x007A01, 0x017A}, {0x007A02, 0x1E91}, {0x007A07, 0x017C}, {0x007A0C, 0x017E}, {0x007A23, 0x1E93},
    {0x007A31, 0x1E95}, {0x007A41, 0x017A}, {0x00A800, 0x1FED}, {0x00A801, 0x0385}, {0x00A840, 0x1FED}, {0x00A841, 0x0385},
    {0x00A842, 0x1FC1}, {0x00C200, 0x1EA6}, {0x00C201, 0x1EA4}, {0x00C203, 0x1EAA}, {0x00C209, 0x1EA8}, {0x00C223, 0x1EAC},
    {0x00C240, 0x1EA6}, {0x00C241, 0x1EA4}, {0x00C404, 0x01DE}, {0x00C501, 0x01FA}, {0x00C541, 0x01FA}, {0x00C601, 0x01FC},
    {0x00C604, 0x01E2}, {0x00C641, 0x01FC}, {0x00C701, 0x1E08}, {0x00C741, 0x1E08}, {0x00CA00, 0x1EC0}, {0x00CA01, 0x1EBE},
    {0x00CA03, 0x1EC4}, {0x00CA09, 0x1EC2}, {0x00CA23, 0x1EC6}, {0x00CA40, 0x1EC0}, {0x00CA41, 0x1EBE}, {0x00CF01, 0x1E2E},
    {0x00CF41, 0x1E2E}, {0x00D21B, 0x1EDC}, {0x00D31B, 0x1EDA}, {0x00D400, 0x1ED2}, {0x00D401, 0x1ED0}, {0x00D403, 0x1ED6},
    {0x00D409, 0x1ED4}, {0x00D423, 0x1ED8}, {0x00D440, 0x1ED2}, {0x00D441, 0x1ED0}, {0x00D501, 0x1E4C}, {0x00D504, 0x022C},
    {0x00D508, 0x1E4E}, {0x00D51B, 0x1EE0}, {0x00D541, 0x1E4C}, {0x00D604, 0x022A}, {0x00D801, 0x01FE}, {0x00D841, 0x01FE},
    {0x00D91B, 0x1EEA}, {0x00DA1B, 0x1EE8}, {0x00DC00, 0x01DB}, {0x00DC01, 0x01D7}, {0x00DC04, 0x01D5}, {0x00DC0C, 0x01D9},
    {0x00DC40, 0x01DB}, {0x00DC41, 0x01D7}, {0x00E200, 0x1EA7}, {0x00E201, 0x1EA5}, {0x00E203, 0x1EAB}, {0x00E209, 0x1EA9},
    {0x00E223, 0x1EAD}, {0x00E240, 0x1EA7}, {0x00E241, 0x1EA5}, {0x00E404, 0x01DF}, {0x00E501, 0x01FB}, {0x00E541, 0x01FB},
    {0x00E601, 0x01FD}, {0x00E604, 0x01E3}, {0x00E641, 0x01FD}, {0x00E701, 0x1E09}, {0x00E741, 0x1E09}, {0x00EA00, 0x1EC1},
    {0x00EA01, 0x1EBF}, {0x00EA03, 0x1EC5}, {0x00EA09, 0x1EC3}, {0x00EA23, 0x1EC7}, {0x00EA40, 0x1EC1}, {0x00EA41, 0x1EBF},
    {0x00EF01, 0x1E2F}, {0x00EF41, 0x1E2F}, {0x00F21B, 0x1EDD}, {0x00F31B, 0x1EDB}, {0x00F400, 0x1ED3}, {0x00F401, 0x1ED1},
    {0x00F403, 0x1ED7}, {0x00F409, 0x1ED5}, {0x00F423, 0x1ED9}, {0x00F440, 0x1ED3}, {0x00F441, 0x1ED1}, {0x00F501, 0x1E4D},
    {0x00F504, 0x022D}, {0x00F508, 0x1E4F}, {0x00F51B, 0x1EE1}, {0x00F541, 0x1E4D}, {0x00F604, 0x022B}, {0x00F801, 0x01FF},
    {0x00F841, 0x01FF}, {0x00F91B, 0x1EEB}, {0x00FA1B, 0x1EE9}, {0x00FC00, 0x01DC}, {0x00FC01, 0x01D8}, {0x00FC04, 0x01D6},
    {0x00FC0C, 0x01DA}, {0x00FC40, 0x01DC}, {0x00FC41, 0x01D8}, {0x010200, 0x1EB0}, {0x010201, 0x1EAE}, {0x010203, 0x1EB4},
    {0x010209, 0x1EB2}, {0x010223, 0x1EB6}, {0x010240, 0x1EB0}, {0x010241, 0x1EAE}, {0x010300, 0x1EB1}, {0x010301, 0x1EAF},
    {0x010303, 0x1EB5}, {0x010309, 0x1EB3}, {0x010323, 0x1EB7}, {0x010340, 0x1EB1}, {0x010341, 0x1EAF}, {0x010627, 0x1E08},
    {0x010727, 0x1E09}, {0x011200, 0x1E14}, {0x011201, 0x1E16}, {0x011240, 0x1E14}, {0x011241, 0x1E16}, {0x011300, 0x1E15},
    {0x011301, 0x1E17}, {0x011340, 0x1E15}, {0x011341, 0x1E17}, {0x011427, 0x1E1C}, {0x011527, 0x1E1D}, {0x014C00, 0x1E50},
    {0x014C01, 0x1E52}, {0x014C28, 0x01EC}, {0x014C40, 0x1E50}, {0x014C41, 0x1E52}, {0x014D00, 0x1E51}, {0x014D01, 0x1E53},
    {0x014D28, 0x01ED}, {0x014D40, 0x1E51}, {0x014D41, 0x1E53}, {0x015A07, 0x1E64}, {0x015B07, 0x1E65}, {0x016007, 0x1E66},
    {0x016107, 0x1E67}, {0x016801, 0x1E78}, {0x01681B, 0x1EEE}, {0x016841, 0x1E78}, {0x016901, 0x1E79}, {0x01691B, 0x1EEF},
    {0x016941, 0x1E79}, {0x016A08, 0x1E7A}, {0x016B08, 0x1E7B}, {0x017F07, 0x1E9B}, {0x01A000, 0x1EDC}, {0x01A001, 0x1EDA},
    {0x01A003, 0x1EE0}, {0x01A009, 0x1EDE}, {0x01A023, 0x1EE2}, {0x01A040, 0x1EDC}, {0x01A041, 0x1EDA}, {0x01A100, 0x1EDD},
    {0x01A101, 0x1EDB}, {0x01A103, 0x1EE1}, {0x01A109, 0x1EDF}, {0x01A123, 0x1EE3}, {0x01A140, 0x1EDD}, {0x01A141, 0x1EDB},
    {0x01AF00, 0x1EEA}, {0x01AF01, 0x1EE8}, {0x01AF03, 0x1EEE}, {0x01AF09, 0x1EEC}, {0x01AF23, 0x1EF0}, {0x01AF40, 0x1EEA},
    {0x01AF41, 0x1EE8}, {0x01B000, 0x1EEB}, {0x01B001, 0x1EE9}, {0x01B003, 0x1EEF}, {0x01B009, 0x1EED}, {0x01B023, 0x1EF1},
    {0x01B040, 0x1EEB}, {0x01B041, 0x1EE9}, {0x01B70C, 0x01EE}, {0x01EA04, 0x01EC}, {0x01EB04, 0x01ED}, {0x022604, 0x01E0},
    {0x022704, 0x01E1}, {0x022806, 0x1E1C}, {0x022906, 0x1E1D}, {0x022E04, 0x0230}, {0x022F04, 0x0231}, {0x02920C, 0x01EF},
    {0x039100, 0x1FBA}, {0x039101, 0x0386}, {0x039104, 0x1FB9}, {0x039106, 0x1FB8}, {0x039113, 0x1F08}, {0x039114, 0x1F09},
    {0x039140, 0x1FBA}, {0x039141, 0x0386}, {0x039143, 0x1F08}, {0x039145, 0x1FBC}, {0x039500, 0x1FC8}, {0x039501, 0x0388},
    {0x039513, 0x1F18}, {0x039514, 0x1F19}, {0x039540, 0x1FC8}, {0x039541, 0x0388}, {0x039543, 0x1F18}, {0x039700, 0x1FCA},
    {0x039701, 0x0389}, {0x039713, 0x1F28}, {0x039714, 0x1F29}, {0x039740, 0x1FCA}, {0x039741, 0x0389}, {0x039743, 0x1F28},
    {0x039745, 0x1FCC}, {0x039900, 0x1FDA}, {0x039901, 0x038A}, {0x039904, 0x1FD9}, {0x039906, 0x1FD8}, {0x039908, 0x03AA},
    {0x039913, 0x1F38}, {0x039914, 0x1F39}, {0x039940, 0x1FDA}, {0x039941, 0x038A}, {0x039943, 0x1F38}, {0x039F00, 0x1FF8},
    {0x039F01, 0x038C}, {0x039F13, 0x1F48}, {0x039F14, 0x1F49}, {0x039F40, 0x1FF8}, {0x039F41, 0x038C}, {0x039F43, 0x1F48},
    {0x03A114, 0x1FEC}, {0x03A500, 0x1FEA}, {0x03A501, 0x038E}, {0x03A504, 0x1FE9}, {0x03A506, 0x1FE8}, {0x03A508, 0x03AB},
    {0x03A514, 0x1F59}, {0x03A540, 0x1FEA}, {0x03A541, 0x038E}, {0x03A900, 0x1FFA}, {0x03A901, 0x038F}, {0x03A913, 0x1F68},
    {0x03A914, 0x1F69}, {0x03A940, 0x1FFA}, {0x03A941, 0x038F}, {0x03A943, 0x1F68}, {0x03A945, 0x1FFC}, {0x03AC45, 0x1FB4},
    {0x03AE45, 0x1FC4}, {0x03B100, 0x1F70}, {0x03B101, 0x03AC}, {0x03B104, 0x1FB1}, {0x03B106, 0x1FB0}, {0x03B113, 0x1F00},
    {0x03B114, 0x1F01}, {0x03B140, 0x1F70}, {0x03B141, 0x03AC}, {0x03B142, 0x1FB6}, {0x03B143, 0x1F00}, {0x03B145, 0x1FB3},
    {0x03B500, 0x1F72}, {0x03B501, 0x03AD}, {0x03B513, 0x1F10}, {0x03B514, 0x1F11}, {0x03B540, 0x1F72}, {0x03B541, 0x03AD},
    {0x03B543, 0x1F10}, {0x03B700, 0x1F74}, {0x03B701, 0x03AE}, {0x03B713, 0x1F20}, {0x03B714, 0x1F21}, {0x03B740, 0x1F74},
    {0x03B741, 0x03AE}, {0x03B742, 0x1FC6}, {0x03B743, 0x1F20}, {0x03B745, 0x1FC3}, {0x03B900, 0x1F76}, {0x03B901, 0x03AF},
    {0x03B904, 0x1FD1}, {0x03B906, 0x1FD0}, {0x03B908, 0x03CA}, {0x03B913, 0x1F30}, {0x03B914, 0x1F31}, {0x03B940, 0x1F76},
    {0x03B941, 0x03AF}, {0x03B942, 0x1FD6}, {0x03B943, 0x1F30}, {0x03B944, 0x0390}, {0x03BF00, 0x1F78}, {0x03BF01, 0x03CC},
    {0x03BF13, 0x1F40}, {0x03BF14, 0x1F41}, {0x03BF40, 0x1F78}, {0x03BF41, 0x03CC}, {0x03BF43, 0x1F40}, {0x03C113, 0x1FE4},
    {0x03C114, 0x1FE5}, {0x03C143, 0x1FE4}, {0x03C500, 0x1F7A}, {0x03C501, 0x03CD}, {0x03C504, 0x1FE1}, {0x03C506, 0x1FE0},
    {0x03C508, 0x03CB}, {0x03C513, 0x1F50}, {0x03C514, 0x1F51}, {0x03C540, 0x1F7A}, {0x03C541, 0x03CD}, {0x03C542, 0x1FE6},
    {0x03C543, 0x1F50}, {0x03C544, 0x03B0}, {0x03C900, 0x1F7C}, {0x03C901, 0x03CE}, {0x03C913, 0x1F60}, {0x03C914, 0x1F61},
    {0x03C940, 0x1F7C}, {0x03C941, 0x03CE}, {0x03C942, 0x1FF6}, {0x03C943, 0x1F60}, {0x03C945, 0x1FF3}, {0x03CA00, 0x1FD2},
    {0x03CA01, 0x0390}, {0x03CA40, 0x1FD2}, {0x03CA41, 0x0390}, {0x03CA42, 0x1FD7}, {0x03CB00, 0x1FE2}, {0x03CB01, 0x03B0},
    {0x03CB40, 0x1FE2}, {0x03CB41, 0x03B0}, {0x03CB42, 0x1FE7}, {0x03CE45, 0x1FF4}, {0x03D201, 0x03D3}, {0x03D208, 0x03D4},
    {0x03D241, 0x03D3}, {0x040608, 0x0407}, {0x041006, 0x04D0}, {0x041008, 0x04D2}, {0x041301, 0x0403}, {0x041341, 0x0403},
    {0x041500, 0x0400}, {0x041506, 0x04D6}, {0x041508, 0x0401}, {0x041540, 0x0400}, {0x041606, 0x04C1}, {0x041608, 0x04DC},
    {0x041708, 0x04DE}, {0x041800, 0x040D}, {0x041804, 0x04E2}, {0x041806, 0x0419}, {0x041808, 0x04E4}, {0x041840, 0x040D},
    {0x041A01, 0x040C}, {0x041A41, 0x040C}, {0x041E08, 0x04E6}, {0x042304, 0x04EE}, {0x042306, 0x040E}, {0x042308, 0x04F0},
    {0x04230B, 0x04F2}, {0x042708, 0x04F4}, {0x042B08, 0x04F8}, {0x042D08, 0x04EC}, {0x043006, 0x04D1}, {0x043008, 0x04D3},
    {0x043301, 0x0453}, {0x043341, 0x0453}, {0x043500, 0x0450}, {0x043506, 0x04D7}, {0x043508, 0x0451}, {0x043540, 0x0450},
    {0x043606, 0x04C2}, {0x043608, 0x04DD}, {0x043708, 0x04DF}, {0x043800, 0x045D}, {0x043804, 0x04E3}, {0x043806, 0x0439},
    {0x043808, 0x04E5}, {0x043840, 0x045D}, {0x043A01, 0x045C}, {0x043A41, 0x045C}, {0x043E08, 0x04E7}, {0x044304, 0x04EF},
    {0x044306, 0x045E}, {0x044308, 0x04F1}, {0x04430B, 0x04F3}, {0x044708, 0x04F5}, {0x044B08, 0x04F9}, {0x044D08, 0x04ED},
    {0x045608, 0x0457}, {0x04740F, 0x0476}, {0x04750F, 0x0477}, {0x04D808, 0x04DA}, {0x04D908, 0x04DB}, {0x04E808, 0x04EA},
    {0x04E908, 0x04EB}, {0x1E3604, 0x1E38}, {0x1E3704, 0x1E39}, {0x1E5A04, 0x1E5C}, {0x1E5B04, 0x1E5D}, {0x1E6023, 0x1E68},
    {0x1E6123, 0x1E69}, {0x1E6207, 0x1E68}, {0x1E6307, 0x1E69}, {0x1EA002, 0x1EAC}, {0x1EA006, 0x1EB6}, {0x1EA102, 0x1EAD},
    {0x1EA106, 0x1EB7}, {0x1EB802, 0x1EC6}, {0x1EB902, 0x1EC7}, {0x1ECC02, 0x1ED8}, {0x1ECC1B, 0x1EE2}, {0x1ECD02, 0x1ED9},
    {0x1ECD1B, 0x1EE3}, {0x1ECE1B, 0x1EDE}, {0x1ECF1B, 0x1EDF}, {0x1EE41B, 0x1EF0}, {0x1EE51B, 0x1EF1}, {0x1EE61B, 0x1EEC},
    {0x1EE71B, 0x1EED}, {0x1F0000, 0x1F02}, {0x1F0001, 0x1F04}, {0x1F0040, 0x1F02}, {0x1F0041, 0x1F04}, {0x1F0042, 0x1F06},
    {0x1F0045, 0x1F80}, {0x1F0100, 0x1F03}, {0x1F0101, 0x1F05}, {0x1F0140, 0x1F03}, {0x1F0141, 0x1F05}, {0x1F0142, 0x1F07},
    {0x1F0145, 0x1F81}, {0x1F0245, 0x1F82}, {0x1F0345, 0x1F83}, {0x1F0445, 0x1F84}, {0x1F0545, 0x1F85}, {0x1F0645, 0x1F86},
    {0x1F0745, 0x1F87}, {0x1F0800, 0x1F0A}, {0x1F0801, 0x1F0C}, {0x1F0840, 0x1F0A}, {0x1F0841, 0x1F0C}, {0x1F0842, 0x1F0E},
    {0x1F0845, 0x1F88}, {0x1F0900, 0x1F0B}, {0x1F0901, 0x1F0D}, {0x1F0940, 0x1F0B}, {0x1F0941, 0x1F0D}, {0x1F0942, 0x1F0F},
    {0x1F0945, 0x1F89}, {0x1F0A45, 0x1F8A}, {0x1F0B45, 0x1F8B}, {0x1F0C45, 0x1F8C}, {0x1F0D45, 0x1F8D}, {0x1F0E45, 0x1F8E},
    {0x1F0F45, 0x1F8F}, {0x1F1000, 0x1F12}, {0x1F1001, 0x1F14}, {0x1F1040, 0x1F12}, {0x1F1041, 0x1F14}, {0x1F1100, 0x1F13},
    {0x1F1101, 0x1F15}, {0x1F1140, 0x1F13}, {0x1F1141, 0x1F15}, {0x1F1800, 0x1F1A}, {0x1F1801, 0x1F1C}, {0x1F1840, 0x1F1A},
    {0x1F1841, 0x1F1C}, {0x1F1900, 0x1F1B}, {0x1F1901, 0x1F1D}, {0x1F1940, 0x1F1B}, {0x1F1941, 0x1F1D}, {0x1F2000, 0x1F22},
    {0x1F2001, 0x1F24}, {0x1F2040, 0x1F22}, {0x1F2041, 0x1F24}, {0x1F2042, 0x1F26}, {0x1F2045, 0x1F90}, {0x1F2100, 0x1F23},
    {0x1F2101, 0x1F25}, {0x1F2140, 0x1F23}, {0x1F2141, 0x1F25}, {0x1F2142, 0x1F27}, {0x1F2145, 0x1F91}, {0x1F2245, 0x1F92},
    {0x1F2345, 0x1F93}, {0x1F2445, 0x1F94}, {0x1F2545, 0x1F95}, {0x1F2645, 0x1F96}, {0x1F2745, 0x1F97}, {0x1F2800, 0x1F2A},
    {0x1F2801, 0x1F2C}, {0x1F2840, 0x1F2A}, {0x1F2841, 0x1F2C}, {0x1F2842, 0x1F2E}, {0x1F2845, 0x1F98}, {0x1F2900, 0x1F2B},
    {0x1F2901, 0x1F2D}, {0x1F2940, 0x1F2B}, {0x1F2941, 0x1F2D}, {0x1F2942, 0x1F2F}, {0x1F2945, 0x1F99}, {0x1F2A45, 0x1F9A},
    {0x1F2B45, 0x1F9B}, {0x1F2C45, 0x1F9C}, {0x1F2D45, 0x1F9D}, {0x1F2E45, 0x1F9E}, {0x1F2F45, 0x1F9F}, {0x1F3000, 0x1F32},
    {0x1F3001, 0x1F34}, {0x1F3040, 0x1F32}, {0x1F3041, 0x1F34}, {0x1F3042, 0x1F36}, {0x1F3100, 0x1F33}, {0x1F3101, 0x1F35},
    {0x1F3140, 0x1F33}, {0x1F3141, 0x1F35}, {0x1F3142, 0x1F37}, {0x1F3800, 0x1F3A}, {0x1F3801, 0x1F3C}, {0x1F3840, 0x1F3A},
    {0x1F3841, 0x1F3C}, {0x1F3842, 0x1F3E}, {0x1F3900, 0x1F3B}, {0x1F3901, 0x1F3D}, {0x1F3940, 0x1F3B}, {0x1F3941, 0x1F3D},
    {0x1F3942, 0x1F3F}, {0x1F4000, 0x1F42}, {0x1F4001, 0x1F44}, {0x1F4040, 0x1F42}, {0x1F4041, 0x1F44}, {0x1F4100, 0x1F43},
    {0x1F4101, 0x1F45}, {0x1F4140, 0x1F43}, {0x1F4141, 0x1F45}, {0x1F4800, 0x1F4A}, {0x1F4801, 0x1F4C}, {0x1F4840, 0x1F4A},
    {0x1F4841, 0x1F4C}, {0x1F4900, 0x1F4B}, {0x1F4901, 0x1F4D}, {0x1F4940, 0x1F4B}, {0x1F4941, 0x1F4D}, {0x1F5000, 0x1F52},
    {0x1F5001, 0x1F54}, {0x1F5040, 0x1F52}, {0x1F5041, 0x1F54}, {0x1F5042, 0x1F56}, {0x1F5100, 0x1F53}, {0x1F5101, 0x1F55},
    {0x1F5140, 0x1F53}, {0x1F5141, 0x1F55}, {0x1F5142, 0x1F57}, {0x1F5900, 0x1F5B}, {0x1F5901, 0x1F5D}, {0x1F5940, 0x1F5B},
    {0x1F5941, 0x1F5D}, {0x1F5942, 0x1F5F}, {0x1F6000, 0x1F62}, {0x1F6001, 0x1F64}, {0x1F6040, 0x1F62}, {0x1F6041, 0x1F64},
    {0x1F6042, 0x1F66}, {0x1F6045, 0x1FA0}, {0x1F6100, 0x1F63}, {0x1F6101, 0x1F65}, {0x1F6140, 0x1F63}, {0x1F6141, 0x1F65},
    {0x1F6142, 0x1F67}, {0x1F6145, 0x1FA1}, {0x1F6245, 0x1FA2}, {0x1F6345, 0x1FA3}, {0x1F6445, 0x1FA4}, {0x1F6545, 0x1FA5},
    {0x1F6645, 0x1FA6}, {0x1F6745, 0x1FA7}, {0x1F6800, 0x1F6A}, {0x1F6801, 0x1F6C}, {0x1F6840, 0x1F6A}, {0x1F6841, 0x1F6C},
    {0x1F6842, 0x1F6E}, {0x1F6845, 0x1FA8}, {0x1F6900, 0x1F6B}, {0x1F6901, 0x1F6D}, {0x1F6940, 0x1F6B}, {0x1F6941, 0x1F6D},
    {0x1F6942, 0x1F6F}, {0x1F6945, 0x1FA9}, {0x1F6A45, 0x1FAA}, {0x1F6B45, 0x1FAB}, {0x1F6C45, 0x1FAC}, {0x1F6D45, 0x1FAD},
    {0x1F6E45, 0x1FAE}, {0x1F6F45, 0x1FAF}, {0x1F7045, 0x1FB2}, {0x1F7145, 0x1FB4}, {0x1F7445, 0x1FC2}, {0x1F7545, 0x1FC4},
    {0x1F7C45, 0x1FF2}, {0x1F7D45, 0x1FF4}, {0x1F8000, 0x1F82}, {0x1F8001, 0x1F84}, {0x1F8040, 0x1F82}, {0x1F8041, 0x1F84},
    {0x1F8042, 0x1F86}, {0x1F8100, 0x1F83}, {0x1F8101, 0x1F85}, {0x1F8140, 0x1F83}, {0x1F8141, 0x1F85}, {0x1F8142, 0x1F87},
    {0x1F8800, 0x1F8A}, {0x1F8801, 0x1F8C}, {0x1F8840, 0x1F8A}, {0x1F8841, 0x1F8C}, {0x1F8842, 0x1F8E}, {0x1F8900, 0x1F8B},
    {0x1F8901, 0x1F8D}, {0x1F8940, 0x1F8B}, {0x1F8941, 0x1F8D}, {0x1F8942, 0x1F8F}, {0x1F9000, 0x1F92}, {0x1F9001, 0x1F94},
    {0x1F9040, 0x1F92}, {0x1F9041, 0x1F94}, {0x1F9042, 0x1F96}, {0x1F9100, 0x1F93}, {0x1F9101, 0x1F95}, {0x1F9140, 0x1F93},
    {0x1F9141, 0x1F95}, {0x1F9142, 0x1F97}, {0x1F9800, 0x1F9A}, {0x1F9801, 0x1F9C}, {0x1F9840, 0x1F9A}, {0x1F9841, 0x1F9C},
    {0x1F9842, 0x1F9E}, {0x1F9900, 0x1F9B}, {0x1F9901, 0x1F9D}, {0x1F9940, 0x1F9B}, {0x1F9941, 0x1F9D}, {0x1F9942, 0x1F9F},
    {0x1FA000, 0x1FA2}, {0x1FA001, 0x1FA4}, {0x1FA040, 0x1FA2}, {0x1FA041, 0x1FA4}, {0x1FA042, 0x1FA6}, {0x1FA100, 0x1FA3},
    {0x1FA101, 0x1FA5}, {0x1FA140, 0x1FA3}, {0x1FA141, 0x1FA5}, {0x1FA142, 0x1FA7}, {0x1FA800, 0x1FAA}, {0x1FA801, 0x1FAC},
    {0x1FA840, 0x1FAA}, {0x1FA841, 0x1FAC}, {0x1FA842, 0x1FAE}, {0x1FA900, 0x1FAB}, {0x1FA901, 0x1FAD}, {0x1FA940, 0x1FAB},
    {0x1FA941, 0x1FAD}, {0x1FA942, 0x1FAF}, {0x1FB300, 0x1FB2}, {0x1FB301, 0x1FB4}, {0x1FB313, 0x1F80}, {0x1FB314, 0x1F81},
    {0x1FB340, 0x1FB2}, {0x1FB341, 0x1FB4}, {0x1FB342, 0x1FB7}, {0x1FB343, 0x1F80}, {0x1FB645, 0x1FB7}, {0x1FBC13, 0x1F88},
    {0x1FBC14, 0x1F89}, {0x1FBC43, 0x1F88}, {0x1FBE00, 0x1F76}, {0x1FBE01, 0x03AF}, {0x1FBE04, 0x1FD1}, {0x1FBE06, 0x1FD0},
    {0x1FBE08, 0x03CA}, {0x1FBE13, 0x1F30}, {0x1FBE14, 0x1F31}, {0x1FBE40, 0x1F76}, {0x1FBE41, 0x03AF}, {0x1FBE42, 0x1FD6},
    {0x1FBE43, 0x1F30}, {0x1FBE44, 0x0390}, {0x1FBF00, 0x1FCD}, {0x1FBF01, 0x1FCE}, {0x1FBF40, 0x1FCD}, {0x1FBF41, 0x1FCE},
    {0x1FBF42, 0x1FCF}, {0x1FC300, 0x1FC2}, {0x1FC301, 0x1FC4}, {0x1FC313, 0x1F90}, {0x1FC314, 0x1F91}, {0x1FC340, 0x1FC2},
    {0x1FC341, 0x1FC4}, {0x1FC342, 0x1FC7}, {0x1FC343, 0x1F90}, {0x1FC645, 0x1FC7}, {0x1FCC13, 0x1F98}, {0x1FCC14, 0x1F99},
    {0x1FCC43, 0x1F98}, {0x1FF300, 0x1FF2}, {0x1FF301, 0x1FF4}, {0x1FF313, 0x1FA0}, {0x1FF314, 0x1FA1}, {0x1FF340, 0x1FF2},
    {0x1FF341, 0x1FF4}, {0x1FF342, 0x1FF7}, {0x1FF343, 0x1FA0}, {0x1FF645, 0x1FF7}, {0x1FFC13, 0x1FA8}, {0x1FFC14, 0x1FA9},
    {0x1FFC43, 0x1FA8}, {0x1FFE00, 0x1FDD}, {0x1FFE01, 0x1FDE}, {0x1FFE40, 0x1FDD}, {0x1FFE41, 0x1FDE}, {0x1FFE42, 0x1FDF},
};

bool compose(char32_t letter, char32_t mark, char32_t& to)
{
    if (letter >= 0x2000 || mark < 0x300 || mark > 0x36F)
        return false;
    const uint32_t key = ((uint32_t)letter << 8) | (uint32_t)(mark - 0x300);
    size_t         lo = 0, hi = sizeof(kComposed) / sizeof(kComposed[0]);
    while (lo < hi)
    {
        const size_t mid = (lo + hi) / 2;
        if (kComposed[mid].key < key)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == sizeof(kComposed) / sizeof(kComposed[0]) || kComposed[lo].key != key)
        return false;
    to = kComposed[lo].to;
    return true;
}
#endif

int utf8_next(const char* s, const char* end, char32_t* out)
{
    int n = utf8_raw(s, end, out);
#ifdef __APPLE__
    // (U+0300..U+036F begin with the byte CC or CD.)
    while (end - (s + n) >= 2 && ((unsigned char)s[n] == 0xCC || (unsigned char)s[n] == 0xCD) && *out >= 0x41)
    {
        char32_t  mark = 0, to = 0;
        const int m    = utf8_raw(s + n, end, &mark);
        if (!compose(*out, mark, to))
            break;
        *out = to;
        n += m;
    }
#endif
    return n;
}

inline bool is_blank(char32_t c) { return c == ' ' || c == '\t' || c == 0x3000; }
// A hard line break inside a paragraph (UAX #14's BK and NL, but '\n', which
// ends the paragraph): it ends its line, and is dropped there as a blank is.
inline bool is_hard_break(char32_t c) { return c == 0x2028 || c == 0x2029 || c == 0x0B || c == 0x0C || c == 0x85; }

//-- faces --------------------------------------------------------------------

int glyph_index(Face* f, char32_t cp)
{
    int* ascii = cp < 0x80 ? &f->ascii_gi[cp] : nullptr;
    if (ascii && *ascii >= 0)
        return *ascii;
    auto it = f->gi.find((uint32_t)cp);
    if (it != f->gi.end())
        return it->second;

    int g = stbtt_FindGlyphIndex(&f->info, (int)cp);
    if (g == 0)
    {
        // The fallback order DIL's screens were measured with, so a missing
        // glyph is as wide as it was.
        g = stbtt_FindGlyphIndex(&f->info, 0xFFFD);
        if (g == 0)
            g = stbtt_FindGlyphIndex(&f->info, '?');
    }
    if (ascii)
        *ascii = g;
    else
        f->gi.emplace((uint32_t)cp, g);
    return g;
}

// The face a code point is drawn from: `f` when it has the glyph, otherwise
// the first other loaded face that does -- a Font Awesome icon written in a
// Text with no font.family, which is found in whatever font has it. `f`
// itself, with its missing-glyph mark, when none does. Remembered per face
// and code point.
Face* glyph_face(Face* f, char32_t cp)
{
    if (!f || cp < 0x80)
        return f;
    // Forgotten whenever a face is loaded: a FontLoader's face arriving later
    // can answer a code point an earlier look-up resolved to tofu.
    static std::unordered_map<uint64_t, Face*> chosen;
    static size_t                              seen_faces = 0;
    if (st().faces.size() != seen_faces)
    {
        seen_faces = st().faces.size();
        chosen.clear();
    }
    const uint64_t key = ((uint64_t)f->id << 32) | (uint64_t)cp;
    const auto     it  = chosen.find(key);
    if (it != chosen.end())
        return it->second;
    Face* use = f;
    if (stbtt_FindGlyphIndex(&f->info, (int)cp) == 0)
        for (Face* other : st().faces)
            if (other && other != f && stbtt_FindGlyphIndex(&other->info, (int)cp) != 0)
            {
                use = other;
                break;
            }
    if (use == f && st().fallback && stbtt_FindGlyphIndex(&f->info, (int)cp) == 0)
        if (Face* loaded = st().fallback(cp))
            if (stbtt_FindGlyphIndex(&loaded->info, (int)cp) != 0)
                use = loaded;
    chosen.emplace(key, use);
    return use;
}

int advance_unscaled(Face* f, int gi)
{
    auto it = f->adv.find(gi);
    if (it != f->adv.end())
        return it->second;
    int adv = 0, lsb = 0;
    stbtt_GetGlyphHMetrics(&f->info, gi, &adv, &lsb);
    f->adv.emplace(gi, adv);
    return adv;
}

//-- the atlas ----------------------------------------------------------------

Page* add_page(bool color = false)
{
    int have = 0;
    for (const Page* q : st().pages)
        if (q->color == color)
            ++have;
    if (have >= (color ? kMaxColorPages : kMaxPages))
        return nullptr;

    Page* p = new Page();
    p->color = color;
    p->pix.assign((size_t)kPageW * kPageH * (color ? 4 : 1), 0);
    p->nodes.resize(kPageW);
    stbrp_init_target(&p->rp, kPageW, kPageH, p->nodes.data(), (int)p->nodes.size());
    st().pages.push_back(p);

    if (st().pages.size() == 1 && !color)
    {
        // The white block every solid primitive samples. Four by four, so that
        // the middle of it is safe under bilinear filtering.
        stbrp_rect r{};
        r.w = 4 + kGutter;
        r.h = 4 + kGutter;
        stbrp_pack_rects(&p->rp, &r, 1);
        for (int y = 0; y < 4; ++y)
            memset(&p->pix[(size_t)(r.y + y) * kPageW + r.x], 255, 4);
        st().white_x = r.x;
        st().white_y = r.y;
    }

    // Straight away when there is a context, so a page added part-way through a
    // frame can still be drawn from in that frame; 0 if there is not, and
    // sync_pages() picks it up at the top of the next one.
    p->tex = page_texture(color, p->pix.data());
    return p;
}

// The atlas is full: the page drawn from longest ago -- never one drawn from in
// this frame, whose texture this frame's commands still sample, and never the
// first, which holds the white block every solid shape samples -- is wiped,
// and every glyph on it forgotten, to be rasterised again when next drawn.
// Null when there is no such page: this frame alone needs the whole atlas.
Page* evict_page(bool color = false)
{
    State& s = st();
    size_t victim = 0;
    for (size_t i = 1; i < s.pages.size(); ++i)
    {
        if (s.pages[i]->color != color)
            continue;
        if (s.pages[i]->last_used == s.frame)
            continue;
        if (victim == 0 || s.pages[i]->last_used < s.pages[victim]->last_used)
            victim = i;
    }
    if (victim == 0)
        return nullptr;

    for (auto it = s.glyphs.begin(); it != s.glyphs.end();)
    {
        if (it->second.page == (int)victim)
            it = s.glyphs.erase(it);
        else
            ++it;
    }
    for (auto it = s.gglyphs.begin(); it != s.gglyphs.end();)
    {
        if (it->second.page == (int)victim)
            it = s.gglyphs.erase(it);
        else
            ++it;
    }
    for (auto it = s.cglyphs.begin(); it != s.cglyphs.end();)
    {
        if (it->second.page == (int)victim)
            it = s.cglyphs.erase(it);
        else
            ++it;
    }
    for (auto it = s.sglyphs.begin(); it != s.sglyphs.end();)
    {
        if (it->second.page == (int)victim)
            it = s.sglyphs.erase(it);
        else
            ++it;
    }
    for (auto it = s.lglyphs.begin(); it != s.lglyphs.end();)
    {
        if (it->second.page == (int)victim)
            it = s.lglyphs.erase(it);
        else
            ++it;
    }

    Page* p = s.pages[victim];
    std::fill(p->pix.begin(), p->pix.end(), (uint8_t)0);
    stbrp_init_target(&p->rp, kPageW, kPageH, p->nodes.data(), (int)p->nodes.size());
    // Cleared on the GPU as well, with the next flush: a new glyph's gutter
    // would otherwise pick up the old ink under bilinear filtering.
    p->dirty(0, kPageH);
    p->wiped = true;
    // Whatever kept texture coordinates into this page now names other
    // glyphs: recordings key on the epoch.
    if (++s.epoch == 0)
        s.epoch = 1;
    return p;
}

// Makes sure every page has a texture, recreating them all after the graphics
// went away. Cached glyphs hold a page index rather than a texture, so none of
// them has to be found and fixed up.
void sync_pages()
{
    State& s = st();
    if (gpu::generation() != s.gen)
    {
        for (Page* p : s.pages)
            p->tex = 0;
        s.gen = gpu::generation();
    }
    if (s.pages.empty())
        add_page();
    for (Page* p : s.pages)
        if (p->tex == 0)
        {
            p->tex = page_texture(p->color, p->pixels());
            if (p->tex)
            {
                p->dirty_y0 = p->dirty_y1 = 0;   // made from the pixels as they are now
                p->wiped    = false;             // ...a new texture, a version of its own
            }
        }
}

// An eighth of a pixel: fine enough that no one can see the difference between
// the bucket and the size asked for, coarse enough that a size being animated
// cannot fill the atlas with a thousand near-identical sets.
inline uint32_t size_bucket(float px) { return (uint32_t)(px * 8.0f + 0.5f); }

// face (16) | thickened: none, medium, bold (2) | eighth-pixel size (25) |
// code point (21).
uint64_t glyph_key(const Face* f, uint32_t bucket, char32_t cp, int bold)
{
    return ((uint64_t)f->id << 48) | ((uint64_t)(bold & 3) << 46) |
           ((uint64_t)(bucket & 0x1FFFFFFu) << 21) | (uint64_t)(cp & 0x1FFFFFu);
}

// What rasterise() hands back for a glyph that has no room this frame.
Rasterised g_none;

// set_raster(): the system's rasteriser when not Stb (dil_font_dwrite.cpp).
const detail::SysRaster* g_sys    = nullptr;
Raster                   g_raster = Raster::Stb;

// A rectangle packed into a page of the kind asked for -- a new page, or the
// one drawn from longest ago wiped, when none has room. The page's index, or
// -1 when there is no room this frame.
int pack_rect(stbrp_rect& r, bool color)
{
    State& s = st();
    if (s.pages.empty())
        add_page(false);
    for (size_t i = 0; i < s.pages.size(); ++i)
    {
        if (s.pages[i]->color != color)
            continue;
#ifdef DIL_SOFT
        if (s.pages[i]->baked)
            continue;   // read where it lies: a new glyph goes on a page of its own
#endif
        stbrp_pack_rects(&s.pages[i]->rp, &r, 1);
        if (r.was_packed)
            return (int)i;
    }
    Page* p = add_page(color);
    if (!p)
        p = evict_page(color);
    if (!p)
        return -1;
    stbrp_pack_rects(&p->rp, &r, 1);
    if (!r.was_packed)
        return -1;
    for (size_t i = 0; i < s.pages.size(); ++i)
        if (s.pages[i] == p)
            return (int)i;
    return -1;
}

// Which face of its file a face is (a .ttc holds several).
int face_index_of(const Face* f)
{
    const int n = stbtt_GetNumberOfFonts(f->data);
    for (int i = 0; i < n; ++i)
        if (stbtt_GetFontOffsetForIndex(f->data, i) == f->info.fontstart)
            return i;
    return 0;
}

// A glyph from the system's rasteriser: hinted, greyscale (kind 3, an R8
// page) or ClearType (kind 4, an RGBA page). Null-like (g_none) when there is
// no room this frame; a blank one when the system had nothing (stb is not
// asked: the two would not match).
const Rasterised* rasterise_sys(Face* f, uint32_t bucket, int gi, int bold, uint64_t k, bool lcd,
                                std::unordered_map<uint64_t, Rasterised>& cache)
{
    auto it = cache.find(k);
    if (it != cache.end())
        return &it->second;
    State&      s     = st();
    const float px    = (float)bucket / 8.0f;
    const float scale = scale_for(f, px);
    // The em in font units, from 'head' (unitsPerEm at 18).
#ifdef DIL_FONT_BAKED
    const int upem = (int)f->info.h.upem;
#else
    const uint8_t* head = f->info.data + f->info.head;
    const int      upem = f->info.head ? (head[18] << 8) | head[19] : 2048;
#endif
    detail::SysGlyph sg;
    Rasterised       g;
    if (!g_sys->glyph(f->id, f->data, f->size, face_index_of(f), gi, scale * (float)upem, bold, lcd, sg) ||
        sg.w <= 0 || sg.h <= 0)
        return &cache.emplace(k, g).first->second;

    stbrp_rect r{};
    r.w = sg.w + kGutter;
    r.h = sg.h + kGutter;
    if (r.w > kPageW || r.h > kPageH)
        return &cache.emplace(k, g).first->second;
    const int page = pack_rect(r, lcd);
    if (page < 0)
    {
        g_none = Rasterised{};
        return &g_none;
    }
    Page* p      = s.pages[(size_t)page];
    p->last_used = s.frame;
    for (int y = 0; y < sg.h; ++y)
    {
        if (!lcd)
        {
            memcpy(&p->pix[(size_t)(r.y + y) * kPageW + r.x], &sg.px[(size_t)y * sg.w], (size_t)sg.w);
            continue;
        }
        const uint8_t* src = &sg.px[(size_t)y * sg.w * 3];
        uint8_t*       dst = &p->pix[((size_t)(r.y + y) * kPageW + (size_t)r.x) * 4];
        for (int x = 0; x < sg.w; ++x, src += 3, dst += 4)
        {
            dst[0] = src[0];
            dst[1] = src[1];
            dst[2] = src[2];
            dst[3] = std::max(src[0], std::max(src[1], src[2]));
        }
    }
    p->dirty(r.y, r.y + sg.h);

    const float baseline = floorf(ascent(f, px) + 0.5f);
    g.page  = page;
    g.blank = false;
    g.kind  = lcd ? 4 : 3;
    g.x0    = (float)sg.left;
    g.x1    = (float)(sg.left + sg.w);
    g.y0    = baseline + (float)sg.top;
    g.y1    = g.y0 + (float)sg.h;
    g.u0    = (float)r.x / (float)kPageW;
    g.v0    = (float)r.y / (float)kPageH;
    g.u1    = (float)(r.x + sg.w) / (float)kPageW;
    g.v1    = (float)(r.y + sg.h) / (float)kPageH;
    return &cache.emplace(k, g).first->second;
}

const Rasterised* rasterise_gi(Face* f, uint32_t bucket, int gi, int bold, uint64_t k,
                               std::unordered_map<uint64_t, Rasterised>& cache)
{
    State& s = st();

    if (g_sys && g_raster != Raster::Stb)
        return rasterise_sys(f, bucket, gi, bold, k, false, cache);

    auto it = cache.find(k);
    if (it != cache.end())
        return &it->second;

#ifdef DIL_FONT_BAKED
    // Nothing is rasterised here: a size that was not baked is the nearest
    // that was -- the next one up, or failing that the biggest -- drawn
    // smaller or bigger; in the weight asked for, or failing that the plain
    // one. A character that was baked at no size is nothing.
    if (gi != 0)
    {
        const uint64_t face = k >> 48, rest = k & 0x1FFFFFu;
        for (const uint64_t weight : { (uint64_t)(bold & 3), (uint64_t)0 })
        {
            const uint64_t lo = (face << 27) | (weight << 25);
            auto from = std::lower_bound(s.baked_sets.begin(), s.baked_sets.end(), lo | bucket);
            if (from == s.baked_sets.end() || (*from >> 25) != (lo >> 25))
            {
                if (from == s.baked_sets.begin())
                    continue;
                --from;   // none as big: the biggest
                if ((*from >> 25) != (lo >> 25))
                    continue;
            }
            // Up from there, then down: the first size that has this character.
            auto found = cache.end();
            for (auto at = from; found == cache.end() && at != s.baked_sets.end() && (*at >> 25) == (lo >> 25); ++at)
            {
                auto hit = cache.find((*at << 21) | rest);
                if (hit != cache.end() && !hit->second.blank)
                    found = hit;
            }
            for (auto at = from; found == cache.end() && at != s.baked_sets.begin();)
            {
                --at;
                if ((*at >> 25) != (lo >> 25))
                    break;
                auto hit = cache.find((*at << 21) | rest);
                if (hit != cache.end() && !hit->second.blank)
                    found = hit;
            }
            if (found == cache.end())
                continue;
            Rasterised     g  = found->second;
            const float    by = (float)bucket / (float)((found->first >> 21) & 0x1FFFFFFu);
            g.x0 *= by;
            g.y0 *= by;
            g.x1 *= by;
            g.y1 *= by;
            return &cache.emplace(k, g).first->second;
        }
    }
    return &cache.emplace(k, Rasterised{}).first->second;
#else
    const float px    = (float)bucket / 8.0f;
    const float scale = scale_for(f, px);

    Rasterised g;

    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    stbtt_GetGlyphBitmapBoxSubpixel(&f->info, gi, scale * kOversample, scale,
                                    0.0f, 0.0f, &x0, &y0, &x1, &y1);

    // Thickening is a horizontal smear over the oversampled bitmap, so the box
    // has to be that much wider before anything is rasterised into it.
    // A medium weight is one step, and only as much of it as a medium is thicker
    // than a regular: its neighbour's ink is taken at `partial`, not in full.
    const float partial = bold == 1 ? std::min(1.0f, px * 0.06f * (float)kOversample) : 1.0f;
    const int   smear   = bold == 1 ? 1
                        : bold      ? (int)(embolden_by(px, bold) * (float)kOversample + 0.5f) : 0;
    const int w = (x1 - x0) + kOversample - 1 + smear;
    const int h = (y1 - y0);
    if (w - smear <= 0 || h <= 0)
    {
        // A space, or anything else with no ink.
        return &cache.emplace(k, g).first->second;
    }

    stbrp_rect r{};
    r.w = w + kGutter;
    r.h = h + kGutter;

    // One glyph bigger than a page can never be drawn from the atlas: noted
    // as blank once, without making pages it would not fit on either.
    if (r.w > kPageW || r.h > kPageH)
        return &cache.emplace(k, g).first->second;

    int page = -1;
    for (size_t i = 0; i < s.pages.size(); ++i)
    {
        if (s.pages[i]->color)
            continue;
        stbrp_pack_rects(&s.pages[i]->rp, &r, 1);
        if (r.was_packed)
        {
            page = (int)i;
            break;
        }
    }
    if (page < 0)
    {
        Page* p = add_page();
        if (!p)
            p = evict_page();
        if (!p)
        {
            // Everything is in use by this very frame. Nothing is drawn now,
            // and nothing is remembered, so the next frame tries again.
            g_none = Rasterised{};
            return &g_none;
        }
        stbrp_pack_rects(&p->rp, &r, 1);
        if (!r.was_packed)
            return &cache.emplace(k, g).first->second;
        page = -1;
        for (size_t i = 0; i < s.pages.size(); ++i)
            if (s.pages[i] == p)
                page = (int)i;
    }
    s.pages[(size_t)page]->last_used = s.frame;

    if (s.scratch.size() < (size_t)w * h)
        s.scratch.resize((size_t)w * h);
    memset(s.scratch.data(), 0, (size_t)w * h);

    float sub_x = 0.0f, sub_y = 0.0f;
    stbtt_MakeGlyphBitmapSubpixelPrefilter(&f->info, s.scratch.data(), w - smear, h, w,
                                           scale * kOversample, scale, 0.0f, 0.0f,
                                           kOversample, 1, &sub_x, &sub_y, gi);

    if (smear > 0)
    {
        // The darkest the glyph is anywhere within `smear` to the left, which
        // is what a bold face looks like when there is not one to use.
        for (int y = 0; y < h; ++y)
        {
            uint8_t* row = &s.scratch[(size_t)y * w];
            for (int x = w - 1; x >= 0; --x)
            {
                int v = row[x];
                for (int k2 = 1; k2 <= smear && x - k2 >= 0; ++k2)
                {
                    const int n = k2 == smear && partial < 1.0f ? (int)((float)row[x - k2] * partial + 0.5f)
                                                                : row[x - k2];
                    if (n > v)
                        v = n;
                }
                row[x] = (uint8_t)v;
            }
        }
    }

    Page* p = s.pages[(size_t)page];
    for (int y = 0; y < h; ++y)
        memcpy(&p->pix[(size_t)(r.y + y) * kPageW + r.x], &s.scratch[(size_t)y * w], (size_t)w);
    p->dirty(r.y, r.y + h);

    // Glyph boxes are relative to the top of the line, which is what a Text's
    // frame gives; the ascent is rounded before it is used, for the same reason.
    const float recip   = 1.0f / (float)kOversample;
    const float baseline = floorf(ascent(f, px) + 0.5f);

    g.page  = page;
    g.blank = false;
    g.x0    = (float)x0 * recip + sub_x;
    g.y0    = (float)y0 + sub_y + baseline;
    g.x1    = (float)(x0 + w) * recip + sub_x;
    g.y1    = (float)(y0 + h) + sub_y + baseline;
    g.u0    = (float)r.x / (float)kPageW;
    g.v0    = (float)r.y / (float)kPageH;
    g.u1    = (float)(r.x + w) / (float)kPageW;
    g.v1    = (float)(r.y + h) / (float)kPageH;

    return &cache.emplace(k, g).first->second;
#endif   // DIL_FONT_BAKED
}

const Rasterised* rasterise(Face* f, uint32_t bucket, char32_t cp, int bold)
{
    f = glyph_face(f, cp);
    return rasterise_gi(f, bucket, glyph_index(f, cp), bold, glyph_key(f, bucket, cp, bold), st().glyphs);
}

// The same glyph as ClearType (kind 4), for draw() under Variant::LcdText.
const Rasterised* rasterise_lcd(Face* f, uint32_t bucket, char32_t cp, int bold)
{
    f = glyph_face(f, cp);
    return rasterise_sys(f, bucket, glyph_index(f, cp), bold, glyph_key(f, bucket, cp, bold), true, st().lglyphs);
}

//-- distance-field glyphs ----------------------------------------------------
//
// One picture of a glyph at kSdfPx, whatever size it is drawn at: each texel
// how far it is from the outline, 128 on it and kSdfScale more a pixel further
// in, out to kSdfPad pixels either side. On the ordinary pages, so it is
// uploaded, wiped and given back after a lost context as every glyph is, and
// drawn through the SdfText variant, which turns distance into coverage a
// device pixel wide at whatever size it lands (dil_variant_glsl.h). Made by
// stb_truetype's own stbtt_GetGlyphSDF, reached only through g_sdf, which
// enable_sdf() sets: an app with no distance-field Text links none of it.

constexpr float kSdfPx    = 48.0f;
constexpr int   kSdfPad   = 6;
constexpr float kSdfScale = 128.0f / (float)kSdfPad;

using SdfMaker = unsigned char* (*)(const stbtt_fontinfo* info, float scale, int glyph, int* w, int* h,
                                    int* xoff, int* yoff);
SdfMaker g_sdf = nullptr;

unsigned char* make_sdf(const stbtt_fontinfo* info, float scale, int glyph, int* w, int* h, int* xoff, int* yoff)
{
    return stbtt_GetGlyphSDF(info, scale, glyph, kSdfPad, 128, kSdfScale, w, h, xoff, yoff);
}

const Rasterised* rasterise_sdf(Face* f, char32_t cp, int bold)
{
    State& s = st();
    f = glyph_face(f, cp);
    const uint64_t k = glyph_key(f, 0, cp, bold);
    auto it = s.sglyphs.find(k);
    if (it != s.sglyphs.end())
        return &it->second;

    Rasterised g;
    int w = 0, h = 0, xoff = 0, yoff = 0;
    unsigned char* bm = g_sdf(&f->info, scale_for(f, kSdfPx), glyph_index(f, cp), &w, &h, &xoff, &yoff);
    stbrp_rect r{};
    r.w = w + kGutter;
    r.h = h + kGutter;
    if (!bm || w <= 0 || h <= 0 || r.w > kPageW || r.h > kPageH)
    {
        if (bm)
            stbtt_FreeSDF(bm, nullptr);
        return &s.sglyphs.emplace(k, g).first->second;   // no ink: a space
    }

    int page = -1;
    for (size_t i = 0; i < s.pages.size() && page < 0; ++i)
    {
        if (s.pages[i]->color)
            continue;
        stbrp_pack_rects(&s.pages[i]->rp, &r, 1);
        if (r.was_packed)
            page = (int)i;
    }
    if (page < 0)
    {
        Page* p = add_page();
        if (!p)
            p = evict_page();
        if (p)
            stbrp_pack_rects(&p->rp, &r, 1);
        if (!p || !r.was_packed)
        {
            // No room this frame: nothing drawn, and asked again next frame.
            stbtt_FreeSDF(bm, nullptr);
            g_none = Rasterised{};
            return &g_none;
        }
        for (size_t i = 0; i < s.pages.size(); ++i)
            if (s.pages[i] == p)
                page = (int)i;
    }
    Page* p = s.pages[(size_t)page];
    p->last_used = s.frame;

    // A face with no bold of its own is thickened by moving its outline out:
    // every distance less by half the width the ordinary glyphs smear by.
    const int grow = bold ? (int)(embolden_by(kSdfPx, bold) * 0.5f * kSdfScale + 0.5f) : 0;
    for (int y = 0; y < h; ++y)
    {
        uint8_t*             dst = &p->pix[(size_t)(r.y + y) * kPageW + r.x];
        const unsigned char* src = bm + (size_t)y * (size_t)w;
        for (int x = 0; x < w; ++x)
        {
            const int v = src[x] + grow;
            dst[x]      = (uint8_t)(v > 255 ? 255 : v);
        }
    }
    p->dirty(r.y, r.y + h);
    stbtt_FreeSDF(bm, nullptr);

    g.page  = page;
    g.blank = false;
    g.x0    = (float)xoff;
    g.y0    = (float)yoff;
    g.x1    = (float)(xoff + w);
    g.y1    = (float)(yoff + h);
    g.u0    = (float)r.x / (float)kPageW;
    g.v0    = (float)r.y / (float)kPageH;
    g.u1    = (float)(r.x + w) / (float)kPageW;
    g.v1    = (float)(r.y + h) / (float)kPageH;
    return &s.sglyphs.emplace(k, g).first->second;
}

#if defined(DIL_TEXT_EMOJI) && defined(DIL_TEXT_SHAPING)
// A colour glyph of a face that has colour tables: painted to a bitmap and packed
// into an RGBA page. kind 2 when this glyph has no colour form (it is drawn as a
// shape then); null when there is no room this frame.
const Rasterised* rasterise_colour(Face* f, uint32_t bucket, int gid)
{
    State&         s = st();
    const uint64_t k = glyph_key(f, bucket, (char32_t)gid, 0);
    auto it = s.cglyphs.find(k);
    if (it != s.cglyphs.end())
        return &it->second;

    const float px = (float)bucket / 8.0f;
    cx::colour::Bitmap bm;
    Rasterised g;
    if (!cx::colour::render(f, gid, px, bm))
    {
        g.kind = 2;
        return &s.cglyphs.emplace(k, g).first->second;
    }

    stbrp_rect r{};
    r.w = bm.w + kGutter;
    r.h = bm.h + kGutter;
    if (r.w > kPageW || r.h > kPageH)
    {
        g.kind = 2;
        return &s.cglyphs.emplace(k, g).first->second;
    }
    if (s.pages.empty())
        add_page(false);
    int page = -1;
    for (size_t i = 0; i < s.pages.size(); ++i)
    {
        if (!s.pages[i]->color)
            continue;
        stbrp_pack_rects(&s.pages[i]->rp, &r, 1);
        if (r.was_packed)
        {
            page = (int)i;
            break;
        }
    }
    if (page < 0)
    {
        Page* p = add_page(true);
        if (!p)
            p = evict_page(true);
        if (!p)
            return nullptr;
        stbrp_pack_rects(&p->rp, &r, 1);
        if (!r.was_packed)
        {
            g.kind = 2;
            return &s.cglyphs.emplace(k, g).first->second;
        }
        for (size_t i = 0; i < s.pages.size(); ++i)
            if (s.pages[i] == p)
                page = (int)i;
    }
    Page* p = s.pages[(size_t)page];
    p->last_used = s.frame;
    // Premultiplied on the page, as every texture is sampled.
    for (int y = 0; y < bm.h; ++y)
        premultiply_rgba(&bm.rgba[(size_t)y * (size_t)bm.w * 4],
                         (size_t)bm.w, &p->pix[((size_t)(r.y + y) * kPageW + (size_t)r.x) * 4]);
    p->dirty(r.y, r.y + bm.h);

    const float baseline = floorf(ascent(f, px) + 0.5f);
    g.page  = page;
    g.blank = false;
    g.kind  = 1;
    g.x0    = bm.left;
    g.y0    = baseline + bm.top;
    g.x1    = bm.left + (float)bm.w;
    g.y1    = g.y0 + (float)bm.h;
    g.u0    = (float)r.x / (float)kPageW;
    g.v0    = (float)r.y / (float)kPageH;
    g.u1    = (float)(r.x + bm.w) / (float)kPageW;
    g.v1    = (float)(r.y + bm.h) / (float)kPageH;
    return &s.cglyphs.emplace(k, g).first->second;
}
#endif

} // namespace

//-----------------------------------------------------------------------------
// Loading
//-----------------------------------------------------------------------------

namespace {

// Whether the tables stb_truetype walks without a bounds check of its own lie
// inside the file: the table directory, every table it lists, and in the ones
// stb reads by count -- cmap's encoding records and subtables, hmtx, loca and
// where loca points into glyf -- the counts the file gives. stb does no range
// checking at all (its banner says not to hand it untrusted files), so a font
// cut short on its way (a FontLoader's download, a file copied half way) read
// past the end of its buffer, and with a table directory intact it even
// loaded. This refuses those; a font made to lie inside its glyph outlines is
// beyond it. `off` is the font's own start, inside a collection or 0.
bool tables_inside(const uint8_t* d, size_t n, size_t off)
{
    auto u16 = [&](size_t at) -> uint32_t { return at + 2 <= n ? ((uint32_t)d[at] << 8) | d[at + 1] : 0u; };
    auto u32 = [&](size_t at) -> uint32_t { return (u16(at) << 16) | u16(at + 2); };
    if (off > n || n - off < 12)
        return false;
    const uint32_t tables = u16(off + 4);
    if ((uint64_t)off + 12 + 16ull * tables > n)
        return false;
    struct Span { uint32_t at = 0, len = 0; bool has = false; };
    Span cmap, head, hhea, hmtx, maxp, loca, glyf;
    for (uint32_t i = 0; i < tables; ++i)
    {
        const size_t   rec = off + 12 + 16 * (size_t)i;
        const uint32_t at = u32(rec + 8), len = u32(rec + 12);
        if ((uint64_t)at + len > n)
            return false;
        const Span s{ at, len, true };
        if (!memcmp(d + rec, "cmap", 4)) cmap = s;
        else if (!memcmp(d + rec, "head", 4)) head = s;
        else if (!memcmp(d + rec, "hhea", 4)) hhea = s;
        else if (!memcmp(d + rec, "hmtx", 4)) hmtx = s;
        else if (!memcmp(d + rec, "maxp", 4)) maxp = s;
        else if (!memcmp(d + rec, "loca", 4)) loca = s;
        else if (!memcmp(d + rec, "glyf", 4)) glyf = s;
    }
    // What stb reads at fixed places in each (stbtt_InitFont and the metrics).
    if (!cmap.has || cmap.len < 4 || !head.has || head.len < 54 || !hhea.has || hhea.len < 36 || !hmtx.has ||
        (maxp.has && maxp.len < 6))
        return false;
    const uint32_t glyphs = maxp.has ? u16(maxp.at + 4) : 0xFFFFu;
    // hmtx: numberOfHMetrics long metrics, then a side bearing for each glyph after them.
    const uint32_t longs = u16(hhea.at + 34);
    if (longs == 0 || (uint64_t)longs * 4 > hmtx.len ||
        (maxp.has && glyphs > longs && (uint64_t)longs * 4 + 2ull * (glyphs - longs) > hmtx.len))
        return false;
    // cmap: its encoding records inside it, and the arrays of each subtable of
    // a format stb reads (0, 4, 6, 12, 13) -- by its counts, not its length
    // field, which some shipping fonts have wrong for format 4.
    const uint32_t subs = u16(cmap.at + 2);
    if (4ull + 8ull * subs > cmap.len)
        return false;
    for (uint32_t i = 0; i < subs; ++i)
    {
        const uint32_t sub = u32(cmap.at + 4 + 8 * (size_t)i + 4);
        if ((uint64_t)sub + 4 > cmap.len)
            return false;
        const size_t   at   = (size_t)cmap.at + sub;
        const uint32_t fmt  = u16(at);
        uint64_t       need = 4;
        if (fmt == 0)
            need = 6 + 256;
        else if (fmt == 4)
            need = sub + 14 <= cmap.len ? 16 + 4ull * u16(at + 6) : 14;
        else if (fmt == 6)
            need = sub + 10 <= cmap.len ? 10 + 2ull * u16(at + 8) : 10;
        else if (fmt == 12 || fmt == 13)
            need = sub + 16 <= cmap.len ? 16 + 12ull * u32(at + 12) : 16;
        if (sub + need > cmap.len)
            return false;
    }
    // TrueType outlines: loca's offsets inside glyf.
    if (loca.has && glyf.has && maxp.has)
    {
        const bool     longs_ = u16(head.at + 50) != 0;
        const uint64_t want   = ((uint64_t)glyphs + 1) * (longs_ ? 4 : 2);
        if (want > loca.len)
            return false;
        for (uint32_t g = 0; g <= glyphs; ++g)
        {
            const uint32_t at = longs_ ? u32(loca.at + 4 * (size_t)g) : u16(loca.at + 2 * (size_t)g) * 2u;
            if (at > glyf.len)
                return false;
        }
    }
    return true;
}

// Which table a face's pair kerning comes from: GPOS when it has a pair
// adjustment lookup stb reads (version 1.0, lookup type 2), else a horizontal
// kern table, else none. stb itself asks GPOS whenever there is one, so a font
// that keeps its pairs in kern and ships an empty GPOS (Open Sans) got none.
// Also sets gpos_pairs: whether GPOS has a pair lookup of any kind HarfBuzz
// applies -- Arial and Calibri wrap theirs in Extension lookups (type 9), which
// stb skips, and keep a kern table as well.
int kern_source(Face* f)
{
#ifdef DIL_FONT_BAKED
    return f->info.h.pairs ? 2 : 0;   // written out whichever table they came from
#endif
    const uint8_t* d = f->data;
    const size_t   n = f->size;
    auto u16 = [&](size_t at) -> unsigned { return at + 2 <= n ? ((unsigned)d[at] << 8) | d[at + 1] : 0u; };
    auto u32 = [&](size_t at) -> size_t { return ((size_t)u16(at) << 16) | u16(at + 2); };
    const size_t g = (size_t)f->info.gpos;
    bool stb_reads = false;
    if (g && u16(g) == 1 && u16(g + 2) <= 1 && u16(g + 8) != 0)
    {
        const size_t   list  = g + u16(g + 8);
        const unsigned count = u16(list);
        for (unsigned i = 0; i < count; ++i)
        {
            const size_t   lookup = list + u16(list + 2 + 2 * i);
            const unsigned type   = u16(lookup);
            if (type == 2)
            {
                f->gpos_pairs = true;
                stb_reads |= u16(g + 2) == 0;
            }
            else if (type == 9 && u16(lookup + 4) != 0)
            {
                const size_t ext = lookup + u16(lookup + 6);   // its first subtable says for all
                f->gpos_pairs |= u16(ext) == 1 && u16(ext + 2) == 2 && u32(ext + 4) != 0;
            }
        }
    }
    if (stb_reads)
        return 1;
    const size_t k = (size_t)f->info.kern;
    if (k && u16(k) == 0 && u16(k + 2) >= 1 && u16(k + 8) == 1 && u16(k + 10) > 0)   // Microsoft's, format 0
        return 2;
    return 0;
}

Face* make_face(std::vector<uint8_t>&& owned, const void* borrowed, size_t size)
{
    Face* f = new Face();
    if (!owned.empty())
    {
        f->owned = std::move(owned);
        f->data  = f->owned.data();
    }
    else
    {
        f->data = (const uint8_t*)borrowed;
    }
    f->size = !f->owned.empty() ? f->owned.size() : size;

    // A collection's header, before stb reads the first font's offset from it.
#ifdef DIL_FONT_BAKED
    // A face's block of a baked file (dil_font_baked.h), not a font file.
    BakedFaceHead bh{};
    if (f->size >= sizeof bh)
        memcpy(&bh, f->data, sizeof bh);
    if (f->size < sizeof bh || bh.bytes > f->size || !stbtt_InitFont(&f->info, f->data, 0))
#else
    const bool collection = f->size >= 4 && !memcmp(f->data, "ttcf", 4);
    const int  off        = f->size < 12 || (collection && f->size < 16) ? -1 : stbtt_GetFontOffsetForIndex(f->data, 0);
    if (off < 0 || !tables_inside(f->data, f->size, (size_t)off) || !stbtt_InitFont(&f->info, f->data, off))
#endif
    {
        delete f;
        return nullptr;
    }
    stbtt_GetFontVMetrics(&f->info, &f->asc_u, &f->desc_u, &f->gap_u);
    f->kern_src = kern_source(f);
    // A pair past ASCII remembers which face draws it, and this one may now.
    for (Face* other : st().faces)
        other->pair_kern.clear();

    f->id = (uint32_t)st().faces.size() + 1;
    st().faces.push_back(f);
    return f;
}

} // namespace

Face* load_memory(const void* data, size_t size, bool copy)
{
    if (!data || size < 4)
        return nullptr;
    std::vector<uint8_t> owned;
    if (copy)
        owned.assign((const uint8_t*)data, (const uint8_t*)data + size);
    return make_face(std::move(owned), data, size);
}

Face* load_file(const char* path)
{
    if (!path || !*path)
        return nullptr;

    // One Face per file, however many families ask for it: a resolver that
    // falls back to the same regular face four times should not read it four
    // times, and select() compares faces by pointer.
    for (const auto& kv : st().by_path)
        if (kv.first == path)
            return kv.second;

    FILE* fp = open_local(path, "rb");
    if (!fp)
        return nullptr;
    fseek(fp, 0, SEEK_END);
    const long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (n <= 0)
    {
        fclose(fp);
        return nullptr;
    }
    std::vector<uint8_t> bytes((size_t)n);
    const size_t got = fread(bytes.data(), 1, (size_t)n, fp);
    fclose(fp);
    if (got != (size_t)n)
        return nullptr;
    Face* f = make_face(std::move(bytes), nullptr, (size_t)n);
    st().by_path.emplace_back(path, f);
    return f;
}

Face* find_named(const char* name)
{
    if (!name || !*name)
        return nullptr;
    for (const auto& kv : st().by_path)
        if (kv.first == name)
            return kv.second;
    return nullptr;
}

Face* load_named(const char* name, const void* data, size_t size, bool copy)
{
    if (Face* known = find_named(name))
        return known;
    Face* f = load_memory(data, size, copy);
    if (f && name && *name)
        st().by_path.emplace_back(name, f);
    return f;
}

Face* load_first(const char* const* paths, int count)
{
    for (int i = 0; i < count; ++i)
        if (Face* f = load_file(paths[i]))
            return f;
    return nullptr;
}

void set_default(Face* f, float px)
{
    // The preview sets it every frame; only a change is news to what keeps an
    // answer (the layout measures everything again when this moves).
    const float want = px > 0.0f ? px : 16.0f;
    if (st().def == f && st().def_px == want)
        return;
    ++st().generation;
    st().def       = f;
    st().def_px    = want;
    st().def_scale = 0.0f;
}

void set_default_scale(float scale)
{
    st().def_scale = scale > 0.0f ? scale : 0.0f;
}

//-----------------------------------------------------------------------------
// Families
//-----------------------------------------------------------------------------

uint32_t generation() { return st().generation; }

void register_face(const char* family, int weight, bool italic, Face* f)
{
    ++st().generation;
    if (!family || !*family || !f)
        return;
    for (Registered& r : st().registry)
        if (r.family == family && r.weight == weight && r.italic == italic)
        {
            r.face = f;
            return;
        }
    Registered r;
    r.family = family;
    r.weight = weight;
    r.italic = italic;
    r.face   = f;
    st().registry.push_back(r);
}

Selected select(const char* family, int weight, bool italic)
{
    // face_for() is just below; the pair reads better in this order.
    Selected sel;
    sel.face = face_for(family, weight, italic);
    if (!sel.face)
        return sel;

    // Whether there is a face of its own for this, decided by asking for the
    // plainer one and seeing whether the same file comes back. That is the only
    // answer that holds however the faces were found -- registered up front, or
    // fetched by a resolver that quietly fell back to the regular file, which
    // is what a phone shipping one Roboto does.
    // ...and never for a face that is already as heavy as what was asked:
    // Font Awesome's one Black face answers every weight of its family.
    int face_weight = WeightNormal;
    bool face_italic = false;
    face_style(sel.face, &face_weight, &face_italic);
    if (weight >= WeightMedium - 50 && face_weight < weight - 50 &&
        face_for(family, WeightNormal, italic) == sel.face)
        sel.fake_bold = weight >= WeightDemiBold ? 2 : 1;
    if (italic)
        sel.fake_italic = face_for(family, weight, false) == sel.face;
    return sel;
}

Face* face_for(const char* family, int weight, bool italic)
{
    State& s = st();
    if (weight <= 0)
        weight = WeightNormal;
    if (!family || !*family)
        family = default_family();
    if (!family || !*family)
        return s.def;

    // Exactly this, then the nearest weight in the family with the right slant,
    // then the family upright, then whatever the host can find, then the
    // default family, then the default face.
    Face* best        = nullptr;
    int   best_dist   = 1 << 20;
    Face* best_either = nullptr;
    int   either_dist = 1 << 20;
    bool  seen_family = false;

    for (const Registered& r : s.registry)
    {
        if (r.family != family)
            continue;
        // A remembered miss -- the resolver found nothing for that weight --
        // is not a face to pick. Taken as one, it sat at distance 0 from the
        // weight it was asked for and hid the family's real faces: a bold
        // asked of an app's own regular face (FontLoader) came back as the
        // default face, unbolded, instead of that face made bold.
        if (!r.face)
            continue;
        seen_family = true;
        const int d = r.weight > weight ? r.weight - weight : weight - r.weight;
        if (r.italic == italic && d < best_dist)
        {
            best      = r.face;
            best_dist = d;
        }
        if (d < either_dist)
        {
            best_either = r.face;
            either_dist = d;
        }
    }
    if (best && best_dist == 0)
        return best;

    // A family the app brought itself (FONTS, a FontLoader) is matched within
    // itself, as CSS matches: the nearest weight it has. The platform is
    // not asked for the weight it lacks -- it has none of that family, and
    // what it answers with would be some other face entirely (the preview's
    // fallback is Segoe): a Font Awesome glyph asked for at Medium would come
    // back as a box.
    bool app_family = false;
    for (const Registered& r : s.registry)
        if (r.family == family && r.face && !r.platform)
            app_family = true;
    if (app_family)
        return best ? best : best_either;

    // Asked for once per combination, remembered whatever it answers -- a null
    // is registered too, so a family the platform does not have is not looked
    // for again on every frame.
    if (s.resolver && !(best && best_dist == 0))
    {
        bool asked = false;
        for (const Registered& r : s.registry)
            if (r.family == family && r.weight == weight && r.italic == italic)
                asked = true;
        if (!asked)
        {
            Face* found = s.resolver(family, weight, italic);
            Registered r;
            r.family = family;
            r.weight   = weight;
            r.italic   = italic;
            r.face     = found;
            r.platform = true;
            s.registry.push_back(r);
            ++s.generation;   // the family is known now, which changes other answers
            if (found)
                return found;
        }
    }

    if (best)
        return best;
    if (best_either)
        return best_either;
    if (!seen_family && !s.def_family.empty() && s.def_family != family)
        return face_for(s.def_family.c_str(), weight, italic);
    return s.def;
}

void set_fallback_loader(FallbackLoader fn)
{
    st().fallback = fn;
    ++st().generation;
}

void set_resolver(Resolver r)
{
    st().resolver = r;
    ++st().generation;
}

void set_default_family(const char* family)
{
    st().def_family = family ? family : "";
    ++st().generation;
}

const char* default_family()
{
    const State& s = st();
    if (!s.style_family.empty())
        for (const Registered& r : s.registry)
            if (!r.platform && r.face && r.family == s.style_family)
                return s.style_family.c_str();
    return s.def_family.c_str();
}

void set_style_family(const char* family)
{
    st().style_family = family ? family : "";
    ++st().generation;
}

const char* style_family() { return st().style_family.c_str(); }
Face* default_face() { return st().def; }
namespace {

// The default size at the scale of the frame being built.
float default_px_now()
{
    const State& s = st();
    if (s.def_scale > 0.0f && s.frame_scale > 0.0f && s.frame_scale != s.def_scale)
        return s.def_px * (s.frame_scale / s.def_scale);
    return s.def_px;
}

} // namespace

float default_size() { return default_px_now(); }

float size_px(float pixel_size)
{
    return pixel_size > 0.0f ? pixel_size : default_px_now();
}

void set_app_font(const char* family, float size_dp)
{
    State& s     = st();
    s.app_family = family ? family : "";
    s.app_dp     = size_dp > 0.0f ? size_dp : 0.0f;
    ++s.generation;
}

const char* app_family() { return st().app_family.c_str(); }
float app_size() { return st().app_dp; }

const char* text_family(const std::string& family, bool app)
{
    if (!family.empty())
        return family.c_str();
    const State& s = st();
    if (app && !s.app_family.empty())
        return s.app_family.c_str();
    return nullptr;
}

float text_px(float pixel_size, bool app)
{
    if (pixel_size > 0.0f)
        return pixel_size;
    const State& s = st();
    if (app && s.app_dp > 0.0f)
        return s.app_dp * s.frame_scale;
    return default_px_now();
}

void set_frame_scale(float scale)
{
    State& s = st();
    if (scale <= 0.0f || scale == s.frame_scale)
        return;
    s.frame_scale = scale;
    // No new generation: what an app-font text measures to moves with the
    // scale, and everything that keeps a measurement keys on the scale
    // already -- a screen's layout (LayoutEnv), a Text's layout (its px), the
    // paint caches. Moving it here re-laid out every screen and threw every
    // recording away twice a frame in the preview, whose panel and device
    // are drawn at two scales.
}

float frame_scale() { return st().frame_scale; }

//-----------------------------------------------------------------------------
// Metrics
//-----------------------------------------------------------------------------

float ascent(Face* f, float px)
{
    if (!f)
        return px * 0.8f;
    const float s = scale_for(f, px);
    // Truncated away from zero, which is what every DIL baseline was measured
    // against.
    return truncf((float)f->asc_u * s + (f->asc_u > 0 ? 1.0f : -1.0f));
}

float descent(Face* f, float px)
{
    if (!f)
        return -px * 0.2f;
    const float s = scale_for(f, px);
    return truncf((float)f->desc_u * s + (f->desc_u > 0 ? 1.0f : -1.0f));
}

float line_gap(Face* f, float px)
{
    if (!f)
        return 0.0f;
    const float s = scale_for(f, px);
    return (float)f->gap_u * s;
}

float line_height(Face* f, float px)
{
    if (!g_em_sizes || !f)
        return px;
    // The face's own: what a line of text is tall here as in a browser.
    return ascent(f, px) - descent(f, px) + line_gap(f, px);
}

void set_em_sizes(bool on) { g_em_sizes = on; }
bool em_sizes() { return g_em_sizes; }
void set_kerning(bool on) { g_kerning = on; }
bool kerning() { return g_kerning; }

Raster raster() { return g_raster; }

float style_px(float px)
{
    Face* f = g_em_sizes ? face_for(nullptr, WeightNormal, false) : nullptr;
    if (!f)
        return px;
    // The em whose scale is the one the line height `px` would have had.
    return px * stbtt_ScaleForPixelHeight(&f->info, 1.0f) /
           stbtt_ScaleForMappingEmToPixels(&f->info, 1.0f);
}

float style_em_px(float em)
{
    Face* f = g_em_sizes ? nullptr : face_for(nullptr, WeightNormal, false);
    if (!f)
        return em;
    // The line height whose scale is the one the em `em` would have had.
    return em * stbtt_ScaleForMappingEmToPixels(&f->info, 1.0f) /
           stbtt_ScaleForPixelHeight(&f->info, 1.0f);
}

namespace {

// A string of the name table, by name id: Microsoft/Unicode first, which is
// what a modern TTF carries, then the Macintosh/Roman table older ones use.
std::string name_string(Face* f, int id)
{
#ifdef DIL_FONT_BAKED
    (void)f;
    (void)id;
    return std::string();   // a baked face has no names: it is known by how it was registered
#else
    int len = 0;
    const char* s = stbtt_GetFontNameString(&f->info, &len, STBTT_PLATFORM_ID_MICROSOFT,
                                            STBTT_MS_EID_UNICODE_BMP,
                                            STBTT_MS_LANG_ENGLISH, id);
    if (s && len > 0)
    {
        // UTF-16 big endian, which is what the table holds.
        std::string out;
        for (int i = 0; i + 1 < len; i += 2)
        {
            const char32_t cp = (char32_t)(((unsigned char)s[i] << 8) | (unsigned char)s[i + 1]);
            if (cp < 0x80)
            {
                out += (char)cp;
            }
            else if (cp < 0x800)
            {
                out += (char)(0xC0 | (cp >> 6));
                out += (char)(0x80 | (cp & 0x3F));
            }
            else
            {
                out += (char)(0xE0 | (cp >> 12));
                out += (char)(0x80 | ((cp >> 6) & 0x3F));
                out += (char)(0x80 | (cp & 0x3F));
            }
        }
        return out;
    }

    s = stbtt_GetFontNameString(&f->info, &len, STBTT_PLATFORM_ID_MAC,
                                STBTT_MAC_EID_ROMAN, STBTT_MAC_LANG_ENGLISH, id);
    return (s && len > 0) ? std::string(s, (size_t)len) : std::string();
#endif
}

inline unsigned be16(const unsigned char* p) { return ((unsigned)p[0] << 8) | p[1]; }

} // namespace

std::string family_name(Face* f)
{
    // Name id 1 is the family.
    return f ? name_string(f, 1) : std::string();
}

std::string typographic_family(Face* f)
{
    if (!f)
        return std::string();
    // Id 16, the typographic family, is what a family of more than four styles
    // calls all of them ("Open Sans" for Open Sans SemiBold, whose id 1 is
    // "Open Sans SemiBold"); a file without one has id 1 as its whole family.
    std::string n = name_string(f, 16);
    return n.empty() ? name_string(f, 1) : n;
}

namespace {

// Where the table `tag` starts in the file and how long it says it is, from
// the font's own table directory. stbtt__find_table() gives the start alone,
// and the fields read below at fixed offsets from it ran past the end of a
// table -- and of the file, for one that ends it -- that is shorter than
// they are far in (review 2026-11-05d). make_face()'s tables_inside() has
// seen to it that every table's start and length lie inside the file.
bool table_span(const Face* f, const char* tag, uint32_t& at, uint32_t& len)
{
#ifdef DIL_FONT_BAKED
    (void)f;
    (void)tag;
    (void)at;
    (void)len;
    return false;   // no tables: what was read from them was written out
#endif
    const uint8_t* d     = f->data;
    const size_t   n     = f->size;
    const size_t   start = (size_t)f->info.fontstart;
    if (!d || start > n || n - start < 12)
        return false;
    const unsigned tables = be16(d + start + 4);
    for (unsigned i = 0; i < tables; ++i)
    {
        const size_t rec = start + 12 + 16 * (size_t)i;
        if (rec + 16 > n)
            return false;
        if (memcmp(d + rec, tag, 4) != 0)
            continue;
        at  = ((uint32_t)be16(d + rec + 8) << 16) | be16(d + rec + 10);
        len = ((uint32_t)be16(d + rec + 12) << 16) | be16(d + rec + 14);
        return (uint64_t)at + len <= n;
    }
    return false;
}

} // namespace

void face_style(Face* f, int* weight, bool* italic)
{
    int  w  = WeightNormal;
    bool it = false;
#ifdef DIL_FONT_BAKED
    if (f)
        w = (int)f->info.h.weight;
#endif
    if (f)
    {
        const unsigned char* data = f->data;
        uint32_t             at = 0, len = 0;
        if (table_span(f, "OS/2", at, len))
        {
            // usWeightClass at 4; fsSelection at 62: bit 0 ITALIC, bit 9 OBLIQUE.
            if (len >= 6)
            {
                const unsigned wc = be16(data + at + 4);
                if (wc >= 1 && wc <= 1000)
                    w = (int)wc;
            }
            if (len >= 64)
            {
                const unsigned sel = be16(data + at + 62);
                it = (sel & 0x0001u) || (sel & 0x0200u);
            }
        }
        else if (table_span(f, "head", at, len) && len >= 46)
        {
            // macStyle at 44: bit 0 bold, bit 1 italic.
            const unsigned mac = be16(data + at + 44);
            if (mac & 0x0001u)
                w = WeightBold;
            it = (mac & 0x0002u) != 0;
        }
    }
    if (weight)
        *weight = w;
    if (italic)
        *italic = it;
}

void decoration_metrics(Face* f, float px, int weight, float& under, float& thick)
{
#ifdef DIL_FONT_BAKED
    if (f && f->info.h.has_post)
    {
        const float s   = scale_for(f, px);
        const float pos = (float)f->info.h.under_pos * s;
        const float th  = (float)f->info.h.under_thick * s;
        if (th > 0.0f)
        {
            thick = th < 1.0f ? 1.0f : th;
            under = -pos - th * 0.5f;
            return;
        }
    }
#endif
    uint32_t post = 0, post_len = 0;
    if (f && table_span(f, "post", post, post_len) && post_len >= 12)
    {
        const unsigned char* data = f->data;
        {
            // underlinePosition at 8 (an FWORD, up from the baseline),
            // underlineThickness at 10. The position is taken as the
            // line's middle, so its top is half the thickness above that.
            const float s   = scale_for(f, px);
            const float pos = (float)(int16_t)be16(data + post + 8) * s;
            const float th  = (float)(int16_t)be16(data + post + 10) * s;
            if (th > 0.0f)
            {
                thick = th < 1.0f ? 1.0f : th;
                under = -pos - th * 0.5f;
                return;
            }
        }
    }
    // No post table: a line a little under the baseline, thicker with the size
    // and the weight.
    const float th = px * (0.035f + 0.00005f * (float)weight);
    thick          = th < 1.0f ? 1.0f : th;
    under          = px * 0.1f;
}

void draw_decoration(DrawList* dl, Face* f, float px, int bold, uint8_t deco, float x0, float x1, float base,
                     uint32_t col)
{
    if (!dl || !deco || x1 <= x0)
        return;
    float under = 0.0f, thick = 0.0f;
    decoration_metrics(f, px, bold ? 700 : 400, under, thick);
    thick = fmaxf(thick, 1.0f);
    if (deco & kUnderline)
    {
        const float y = roundf(base + under);
        dl->add_rect_filled(Vec2(x0, y), Vec2(x1, y + thick), col);
    }
    if (deco & kStrikeOut)
    {
        const float y = roundf(base - ascent(f, px) / 3.0f);
        dl->add_rect_filled(Vec2(x0, y), Vec2(x1, y + thick), col);
    }
}

namespace detail {

namespace {

// The spans a lay_out(), draw() or hit() is working with, when they are in
// order and none over another -- what rich text's are, one per piece. The
// span over a byte is then found by halving. Looked for from the first span
// on, every character of a text of a thousand pieces was asked against a
// thousand spans, several times over as its lines were broken and measured:
// a third of a second for a page of mixed bold and plain, where the same
// words in one style took a millisecond (review 2026-11-13d).
struct Ordered
{
    const Span* spans = nullptr;
    int         n     = 0;
};
thread_local Ordered t_ordered;

}   // namespace

OrderedSpans::OrderedSpans(const Span* spans, int n)
    : was_spans_(t_ordered.spans), was_n_(t_ordered.n)
{
    // Worth it past a handful, and only the same spans as are already known
    // need no second look (draw() inside a hit(), a line inside a layout).
    if (t_ordered.spans == spans && t_ordered.n == n)
        return;
    bool ordered = spans && n > 8;
    for (int i = 0; ordered && i < n; ++i)
        ordered = spans[i].from <= spans[i].to && (i == 0 || spans[i - 1].to <= spans[i].from);
    t_ordered.spans = ordered ? spans : nullptr;
    t_ordered.n     = ordered ? n : 0;
}

OrderedSpans::~OrderedSpans()
{
    t_ordered.spans = was_spans_;
    t_ordered.n     = was_n_;
}

// The first span over `byte`, or -1: what a walk from the first span finds.
// `next`, when asked for, is the first span that ends after `byte` (n when
// none does) -- where the walk for a range of bytes starts -- or -1 when the
// spans are in no order that says.
int span_at(const Span* spans, int n, size_t byte, int* next)
{
    if (t_ordered.spans == spans && t_ordered.n == n && n > 0)
    {
        // In order, the ends only grow: the first that ends after the byte is
        // the only one that can be over it.
        int lo = 0, hi = n;
        while (lo < hi)
        {
            const int mid = lo + (hi - lo) / 2;
            if (spans[mid].to > byte)
                hi = mid;
            else
                lo = mid + 1;
        }
        if (next)
            *next = lo;
        return lo < n && spans[lo].from <= byte ? lo : -1;
    }
    if (next)
        *next = -1;
    for (int i = 0; i < n; ++i)
        if (byte >= spans[i].from && byte < spans[i].to)
            return i;
    return -1;
}

uint8_t deco_at(const Span* spans, int n, size_t byte)
{
    const int i = span_at(spans, n, byte, nullptr);
    return i >= 0 ? spans[i].deco : 0;
}

} // namespace detail

float embolden_by(float px, int level)
{
    // A twenty-fifth of the size: enough to read as bold, little enough that a
    // thickened glyph still fits the line it was measured for. A medium takes
    // hardly any more room than a regular one, Roboto's being a hair wider.
    return px * (level == 1 ? 0.008f : 0.04f);
}

bool has_glyph(Face* f, char32_t cp)
{
    return f && stbtt_FindGlyphIndex(&f->info, (int)cp) != 0;
}

float advance(Face* f, char32_t cp, float px)
{
    if (!f)
        return px * 0.5f;
    if (cp == U'\t')
        cp = U' ';   // drawn as a blank (Style::tab_stops)
    if (cp < 0x80)
    {
        int& a = f->ascii_adv[cp];
        if (a < 0)
            a = advance_unscaled(f, glyph_index(f, cp));
        return (float)a * scale_for(f, px);
    }
    f = glyph_face(f, cp);
    const float s = scale_for(f, px);
    return (float)advance_unscaled(f, glyph_index(f, cp)) * s;
}

namespace {

constexpr int16_t kKernUnknown   = INT16_MIN;       // not asked yet
constexpr int16_t kKernElsewhere = INT16_MIN + 1;   // both drawn from one fallback face
constexpr size_t  kMaxPairs    = 1u << 16;   // remembered pairs past ASCII, before starting over

int16_t kern_units(Face* f, int g1, int g2)
{
    int k = 0;
    if (f->kern_src == 1)
        k = stbtt__GetGlyphGPOSInfoAdvance(&f->info, g1, g2);
    else if (f->kern_src == 2)
        k = stbtt__GetGlyphKernInfoAdvance(&f->info, g1, g2);
    return (int16_t)(k < -32766 ? -32766 : k > 32767 ? 32767 : k);   // above the two markers
}

// Whether any of `f`'s pairs starts with glyph `g`: in the coverage of a pair
// lookup stb reads (it asks no pair whose first glyph is not), or first in a
// kern table pair. The set is made on first use, a bit a glyph.
bool starts_pair(Face* f, int g)
{
    if (f->lefts.empty())
    {
        const uint8_t* d = f->data;
        const size_t   n = f->size;
        auto u16 = [&](size_t at) -> unsigned { return at + 2 <= n ? ((unsigned)d[at] << 8) | d[at + 1] : 0u; };
        const unsigned glyphs = (unsigned)f->info.numGlyphs;
        f->lefts.assign(glyphs / 8 + 1, 0);
        auto mark = [&](unsigned from, unsigned to) {   // inclusive
            for (unsigned i = from; i <= to && i < glyphs; ++i)
                f->lefts[i >> 3] |= (uint8_t)(1u << (i & 7));
        };
#ifdef DIL_FONT_BAKED
        for (uint32_t i = 0; i < f->info.h.pairs; ++i)
        {
            const unsigned left = dil_baked::pair_at(&f->info, i).g1;
            mark(left, left);
        }
        (void)u16;
#else
        if (f->kern_src == 1)
        {
            const size_t   gpos  = (size_t)f->info.gpos;
            const size_t   list  = gpos + u16(gpos + 8);
            const unsigned count = u16(list);
            for (unsigned i = 0; i < count; ++i)
            {
                const size_t lookup = list + u16(list + 2 + 2 * i);
                if (u16(lookup) != 2)
                    continue;
                const unsigned subs = u16(lookup + 4);
                for (unsigned s = 0; s < subs; ++s)
                {
                    const size_t   cov    = lookup + u16(lookup + 6 + 2 * s);
                    const size_t   at     = cov + u16(cov + 2);
                    const unsigned format = u16(at), items = u16(at + 2);
                    for (unsigned j = 0; j < items; ++j)
                        if (format == 1)
                            mark(u16(at + 4 + 2 * j), u16(at + 4 + 2 * j));
                        else if (format == 2)
                            mark(u16(at + 4 + 6 * j), u16(at + 6 + 6 * j));
                }
            }
        }
        else if (f->kern_src == 2)
        {
            const size_t   k     = (size_t)f->info.kern;
            const unsigned pairs = u16(k + 10);
            for (unsigned i = 0; i < pairs; ++i)
            {
                const unsigned left = u16(k + 18 + 6 * (size_t)i);
                mark(left, left);
            }
        }
#endif
    }
    return g >= 0 && (size_t)(g >> 3) < f->lefts.size() && (f->lefts[(size_t)g >> 3] >> (g & 7)) & 1u;
}

} // namespace

float kern(Face* f, char32_t a, char32_t b, float px)
{
    if (!f || !g_kerning || a < 0x20 || b < 0x20 || a == 0x7F || b == 0x7F || a == 0xAD || b == 0xAD)
        return 0.0f;
    if (a < 0x80 && b < 0x80)
    {
        if (!f->kern_src)
            return 0.0f;
        if (f->ascii_kern.empty())
            f->ascii_kern.assign(95 * 95, kKernUnknown);
        int16_t& k = f->ascii_kern[(a - 0x20) * 95 + (b - 0x20)];
        if (k == kKernUnknown)
            k = kern_units(f, glyph_index(f, a), glyph_index(f, b));
        return k ? (float)k * scale_for(f, px) : 0.0f;
    }
    // A face with no pairs kerns nothing, whatever a fallback draws for it.
    if (!f->kern_src)
        return 0.0f;
    // By code point pair, so one look-up also stands for which faces draw them.
    const uint64_t key = ((uint64_t)a << 32) | (uint64_t)b;
    auto it = f->pair_kern.find(key);
    if (it == f->pair_kern.end())
    {
        Face* const fa = glyph_face(f, a);
        // Nothing starts with it -- an ideograph, most letters of most
        // scripts -- so 0, and not remembered: one map entry for each pair of
        // CJK text was megabytes a face.
        if (!fa->kern_src || !starts_pair(fa, glyph_index(fa, a)))
            return 0.0f;
        if (f->pair_kern.size() >= kMaxPairs)
            f->pair_kern.clear();
        int16_t k = 0;
        if (fa == glyph_face(f, b) && fa->kern_src)
            k = fa == f ? kern_units(f, glyph_index(f, a), glyph_index(f, b)) : kKernElsewhere;
        it = f->pair_kern.emplace(key, k).first;
    }
    if (it->second == kKernElsewhere)
    {
        // Both from one fallback face: its pairs, in its units. Rare enough to ask every time.
        Face* const fa = glyph_face(f, a);
        return (float)kern_units(fa, glyph_index(fa, a), glyph_index(fa, b)) * scale_for(fa, px);
    }
    return it->second ? (float)it->second * scale_for(f, px) : 0.0f;
}

//-----------------------------------------------------------------------------
// Laying text out
//-----------------------------------------------------------------------------
//
// One pass over the text, span by span: paragraphs split on newlines, each
// broken into lines by the wrap rule, then the last visible line elided when it
// has to be. Everything is byte offsets into the caller's buffer, so nothing is
// copied and a line can be drawn straight out of it.

namespace {

constexpr char32_t kEllipsis = 0x2026;

struct Resolved
{
    Face* face = nullptr;
    float px   = 0.0f;
    int   bold = 0;         // 0 none, 1 medium, 2 bold
    bool  slant = false;
    bool  sdf   = false;    // Style::sdf
    bool  tab_stops = true; // Style::tab_stops
    float letter = 0.0f, word = 0.0f;   // Style::letter_spacing, word_spacing
    bool  small_caps = false;           // Style::small_caps
};

Resolved resolve(const Style& st, const Span* spans, int n, size_t at)
{
    Resolved r{ st.face, st.px, st.fake_bold, st.fake_italic, st.sdf, st.tab_stops,
                st.letter_spacing, st.word_spacing, st.small_caps };
    const int i = detail::span_at(spans, n, at, nullptr);
    if (i >= 0)
    {
        if (spans[i].face)      r.face = spans[i].face;
        if (spans[i].px > 0.0f) r.px   = spans[i].px;
        if (spans[i].has_style)
        {
            r.bold  = spans[i].fake_bold;
            r.slant = spans[i].fake_italic;
        }
    }
    return r;
}

// Font.SmallCaps: a lowercase letter is its capital at this much of the size
// on the same baseline.
constexpr float kSmallCaps = 0.7f;

// `r` and `cp` as small capitals draw them: a lowercase letter becomes its
// capital, in a style that much smaller. Anything else is left as it is.
inline bool small_cap(Resolved& r, char32_t& cp)
{
    if (!r.small_caps || cp < U'a')
        return false;
    const char32_t up = (char32_t)ucase::to_upper((uint32_t)cp);
    if (up == cp)
        return false;
    cp = up;
    r.px *= kSmallCaps;
    return true;
}

// What one code point takes in this style. A thickened glyph is wider than the
// face it was made from, so the smear is part of the advance; and the letter
// spacing, and on a space the word spacing, come after it.
inline float glyph_advance(const Resolved& r_, char32_t cp)
{
#ifdef DIL_TEXT_HYPHEN
    if (cp == 0xAD)
        return 0.0f;          // a soft hyphen takes room only where a line breaks at it
#endif
    const float spacing = r_.letter + ((cp == U' ' || cp == 0xA0) ? r_.word : 0.0f);
    if (cp == U'\t')
        cp = U' ';            // no glyph of its own; a walk moves it to a stop (Pen::go)
    Resolved r = r_;
    small_cap(r, cp);
    return advance(r.face, cp, r.px) + (r.bold ? embolden_by(r.px, r.bold) : 0.0f) + spacing;
}

// Where a tab moves to: the next stop past `x`, 80 dp apart from the line's
// start -- The default tabStopDistance, which a Text's layout
// keeps. `x` already on a stop goes on to the next.
inline float tab_advance(float x)
{
    const float stop = 80.0f * st().frame_scale;
    return (floorf(x / stop) + 1.0f) * stop - x;
}

// What `b` moves by after `a`: their kerning, when one face and size draw both
// (kern() says 0 after nothing, across a line break or a soft hyphen). A pair of
// printable ASCII already asked for is answered here, as a line walk asks for
// nothing else nearly as often.
inline float pair_kern(Face* fa, float pa, char32_t a, Face* fb, float pb, char32_t b)
{
    if (!g_kerning || fa != fb || pa != pb || !fa || !fa->kern_src)
        return 0.0f;
    if (a - 0x20u < 95u && b - 0x20u < 95u && !fa->ascii_kern.empty())
    {
        const int16_t k = fa->ascii_kern[(a - 0x20u) * 95u + (b - 0x20u)];
        if (k != kKernUnknown)
            return k ? (float)k * scale_for(fa, pa) : 0.0f;
    }
    return kern(fa, a, b, pa);
}

// A walk along a line, which kerns each code point to the one before it. Every
// walk -- measuring, wrapping, eliding, drawing, hit-testing -- kerns the same
// way, so a line is cut where it is drawn. A run starts with nothing before it
// (an ellipsis or a hyphen is a run of its own).
struct Pen
{
    Face*    face = nullptr;
    float    px   = 0.0f;
    char32_t prev = 0;
    float    x    = 0.0f;   // how far go() has moved since the walk began, for tabs

    float kern_to(const Resolved& rc, char32_t cp)
    {
        const float k = pair_kern(face, px, prev, rc.face, rc.px, cp);
        face = rc.face;
        px   = rc.px;
        prev = cp;
        return k;
    }

    // What `cp` moves the pen by, its kerning to the one before included
    // (and given back in `kern`): a tab to the next stop from where the walk
    // began, which is where the line starts.
    float go(const Resolved& rc, char32_t cp, float* kern = nullptr)
    {
        // Kerned as it is drawn: a small capital to the one before it.
        Resolved rk = rc;
        char32_t ck = cp;
        small_cap(rk, ck);
        const float k = kern_to(rk, ck);
        const float a = cp == U'\t' && rc.tab_stops ? k + tab_advance(x + k) + rc.letter
                                                    : k + glyph_advance(rc, cp);
        if (kern)
            *kern = k;
        x += a;
        return a;
    }
};

// The advance of the code point starting at `s`, and how many bytes it took;
// with its kerning to what `pen` saw last.
float step(const Style& st, const Span* spans, int n, const char* base, const char* s,
           const char* end, int& bytes, Pen& pen)
{
    char32_t cp = 0;
    bytes = utf8_next(s, end, &cp);
    if (cp == U'\n' || cp == U'\r')
    {
        pen.prev = cp;
        return 0.0f;
    }
    const Resolved r = resolve(st, spans, n, (size_t)(s - base));
    return pen.go(r, cp);
}

float measure_range(const Style& st, const Span* spans, int n, const char* base,
                    const char* s, const char* e)
{
    float w = 0.0f;
    Pen   pen;
    while (s < e)
    {
        int bytes = 0;
        w += step(st, spans, n, base, s, e, bytes, pen);
        s += bytes;
    }
    return w;
}


#ifdef DIL_TEXT_HYPHEN
inline bool is_word_blank(char c) { return c == ' ' || c == '\t'; }

// wrap_word() has chosen where the line ends, `eol`. If the word that goes over
// the edge -- the one eol is inside, or the next after the blanks -- has a place
// to break it, with a hyphen, that leaves more of the line used, this moves eol
// there and says so. A soft hyphen in the word is the only break point it has;
// otherwise the language's patterns say.
const char* try_hyphenate(const Style& st, const Span* spans, int n, const char* base, const char* p,
                          const char* eol, const char* end, float wrap_w, const hyph::Patterns* pat,
                          bool& hyphen)
{
    hyphen = false;
    // Text.WordWrap lets a word wider than the line run past it (wrap_word()):
    // then the line is that word, and it is the one to break if it can be.
    const bool over = eol > p && measure_range(st, spans, n, base, p, eol) > wrap_w;
    if (eol >= end && !over)
        return eol;

    // The word.
    const char* ws = eol;
    const char* we;
    if (over)
    {
        we = eol;
        while (we > p && is_word_blank(we[-1]))
            --we;
        ws = we;
        while (ws > p && !is_word_blank(ws[-1]))
            --ws;
    }
    else
    {
        if (eol > p && !is_word_blank(eol[-1]) && !is_word_blank(*eol))
        {
            while (ws > p && !is_word_blank(ws[-1]))
                --ws;
        }
        else
        {
            while (ws < end && is_word_blank(*ws))
                ++ws;
        }
        we = ws;
        while (we < end && !is_word_blank(*we))
            ++we;
    }
    if (ws >= we)
        return eol;

    std::vector<char32_t> cps;
    std::vector<const char*> at;
    bool has_soft = false;
    for (const char* s = ws; s < we;)
    {
        char32_t cp = 0;
        const int used = utf8_next(s, we, &cp);
        cps.push_back(cp);
        at.push_back(s);
        has_soft |= cp == 0xAD;
        s += used;
    }
    at.push_back(we);

    // Candidate break points, as the byte offset a line would end at.
    std::vector<const char*> cand;
    if (has_soft)
    {
        for (size_t i = 0; i < cps.size(); ++i)
            if (cps[i] == 0xAD && i > 0 && i + 1 < cps.size())
                cand.push_back(at[i + 1]);
    }
    else if (pat)
    {
        // The letters only: what is round them (a bracket, a comma) is not hyphenated.
        size_t a = 0, b = cps.size();
        auto letter = [](char32_t c) { return c >= 0x80 || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
        while (a < b && !letter(cps[a]))
            ++a;
        while (b > a && !letter(cps[b - 1]))
            --b;
        if (b - a >= 4)
        {
            std::vector<uint8_t> allowed(b - a + 1);
            hyph::hyphenate(*pat, cps.data() + a, b - a, allowed.data());
            for (size_t i = 1; i < b - a; ++i)
                if (allowed[i])
                    cand.push_back(at[a + i]);
        }
    }
    if (cand.empty())
        return eol;

    // The longest piece that fits with its hyphen.
    for (size_t k = cand.size(); k-- > 0;)
    {
        const char* c = cand[k];
        if (c <= p)
            continue;
        const Resolved r = resolve(st, spans, n, (size_t)(c - 1 - base));
        const float hw = glyph_advance(r, U'-');
        if (measure_range(st, spans, n, base, p, c) + hw <= wrap_w)
        {
            hyphen = true;
            return c;
        }
    }
    return eol;
}
#endif

// Where a line has to break: at blanks,
// after punctuation, and mid-word only when one word cannot fit at all.
// Where a line may (1) or must (2) break before each byte of [para, end), by
// UAX #14 (dil_linebreak.h): at each character's first byte, 0 elsewhere, and
// 2 at `end`. '\r' is no character here, as it is none to the wrap.
void break_map(const char* para, const char* end, std::vector<uint8_t>& out)
{
    const size_t len = (size_t)(end - para);
    out.assign(len + 1, 0);
    std::vector<char32_t> cps;
    std::vector<size_t>   at;
    cps.reserve(len);
    at.reserve(len);
    for (const char* q = para; q < end;)
    {
        char32_t  cp   = 0;
        const int used = utf8_next(q, end, &cp);
        if (cp != U'\r')
        {
            cps.push_back(cp);
            at.push_back((size_t)(q - para));
        }
        q += used;
    }
    std::vector<uint8_t> b(cps.size() + 1);
    linebreak::breaks(cps.data(), cps.size(), b.data());
    for (size_t i = 0; i < cps.size(); ++i)
        out[at[i]] = b[i];
    out[len] = linebreak::kMandatory;
}

// Whether [s, end) holds a hard line break other than '\n'.
bool has_hard_break(const char* s, const char* end)
{
    for (const char* q = s; q < end; ++q)
    {
        const unsigned char c = (unsigned char)*q;
        if (c == 0x0B || c == 0x0C || (c == 0xC2 && q + 1 < end && (unsigned char)q[1] == 0x85) ||
            (c == 0xE2 && q + 2 < end && (unsigned char)q[1] == 0x80 &&
             ((unsigned char)q[2] == 0xA8 || (unsigned char)q[2] == 0xA9)))
            return true;
    }
    return false;
}

// Where the line that starts at `s` ends: the last place before the edge a
// line may break (UAX #14, `brk` from break_map() over the paragraph from
// `para`; worked out here when not given), its blanks left off -- they hang
// past the edge. `*resume` is where the next line starts. A word
// wider than the line breaks right there for Text.Wrap (`any_when_stuck`); for
// Text.WordWrap it runs on to the next place one may break. A hard
// line break ends the line whatever the width.
const char* wrap_word(const Style& st, const Span* spans, int n, const char* base,
                      const char* s, const char* end, float wrap_w, bool any_when_stuck,
                      const uint8_t* brk = nullptr, const char* para = nullptr,
                      const char** resume = nullptr)
{
    std::vector<uint8_t> own;
    if (!brk)
    {
        break_map(s, end, own);
        brk  = own.data();
        para = s;
    }
    const char* text        = s;
    const char* text_end    = s;        // after the last character that is not a blank
    const char* cand        = nullptr;  // the last place this line may end...
    const char* cand_end    = nullptr;  // ...and where its text ends then
    const char* next_line   = end;
    const char* result      = end;
    float       w           = 0.0f;
    float       w_text      = 0.0f;     // to the last character that is not a blank
    bool        overflowing = false;
    Pen         pen;

    while (s < end)
    {
        char32_t    cp   = 0;
        const char* next = s + utf8_next(s, end, &cp);
        if (cp == U'\r')
        {
            pen.prev = cp;
            s = next;
            continue;
        }
        const uint8_t b = brk[s - para];
        if (s > text && b != linebreak::kNone)
        {
            // A hard break, or the end of a word too wide for the line.
            if (b == linebreak::kMandatory || overflowing)
            {
                next_line = s;
                result    = text_end;
                break;
            }
            cand     = s;
            cand_end = text_end;
        }

        const Resolved r  = resolve(st, spans, n, (size_t)(s - base));
        const float    cw = pen.go(r, cp);
        w += cw;
        const bool blank = is_blank(cp) || is_hard_break(cp);
        if (!blank)
        {
            w_text   = w;
            text_end = next;
        }
        if (!blank && !overflowing && w_text > wrap_w && s > text)
        {
            if (cand)
            {
                next_line = cand;
                result    = cand_end;
                break;
            }
            // A word longer than the line. Text.Wrap breaks it right here;
            // Text.WordWrap lets it run on to its end.
            if (any_when_stuck)
            {
                next_line = result = s;
                break;
            }
            overflowing = true;
        }
        s = next;
    }

    // Always a character a line, however narrow.
    if (next_line <= text && text < end)
    {
        char32_t cp = 0;
        next_line = result = text + utf8_next(text, end, &cp);
    }
    if (resume)
        *resume = next_line;
    return result;
}

// Between any two characters, which is Text.WrapAnywhere.
const char* wrap_any(const Style& st, const Span* spans, int n, const char* base,
                     const char* s, const char* end, float wrap_w)
{
    const char* text = s;
    float w = 0.0f;
    Pen   pen;
    while (s < end)
    {
        int         bytes = 0;
        const float cw    = step(st, spans, n, base, s, end, bytes, pen);
        if (w + cw > wrap_w && s > text)
            break;
        w += cw;
        s += bytes;
    }
    if (s == text && text < end)
    {
        char32_t cp = 0;
        return text + utf8_next(text, end, &cp);
    }
    return s;
}

// The largest prefix of [s, e) no wider than `budget`.
const char* fit_head(const Style& st, const Span* spans, int n, const char* base,
                     const char* s, const char* e, float budget)
{
    float w = 0.0f;
    Pen   pen;
    while (s < e)
    {
        int         bytes = 0;
        const float cw    = step(st, spans, n, base, s, e, bytes, pen);
        if (w + cw > budget)
            break;
        w += cw;
        s += bytes;
    }
    return s;
}

// Where the smallest suffix of [s, e) no wider than `budget` starts. Walks back
// from the end a code point at a time.
const char* fit_tail(const Style& st, const Span* spans, int n, const char* base,
                     const char* s, const char* e, float budget)
{
    const char* at = e;
    float       w  = 0.0f;
    Resolved    after;           // ...and the code point at `at`, which the one before kerns to
    char32_t    after_cp = 0;
    while (at > s)
    {
        const char* prev = at - 1;
        while (prev > s && ((unsigned char)*prev & 0xC0) == 0x80)
            --prev;
        char32_t cp = 0;
        utf8_next(prev, e, &cp);
        float cw = 0.0f;
        if (cp != U'\n' && cp != U'\r')
        {
            const Resolved r = resolve(st, spans, n, (size_t)(prev - base));
            cw    = glyph_advance(r, cp) + pair_kern(r.face, r.px, cp, after.face, after.px, after_cp);
            after = r;
        }
        after_cp = cp;
        if (w + cw > budget)
            break;
        w += cw;
        at = prev;
    }
    return at;
}

// Every line's box (Line::top, base, h), and the layout's height. The text's
// own face and size count on every line, so a line is never shorter than
// `lh`; a span on it in a face or a size reaching further above its baseline,
// or below, makes it taller by that much. A line is otherwise exactly what it
// always was: `lh` tall, its top the rounded i x lh.
float line_boxes(Layout& out, const Style& st, const Span* spans, int n, float lh)
{
    const float a0 = st.face ? floorf(ascent(st.face, st.px) + 0.5f) : 0.0f;
    const float d0 = lh - a0;
    float extra = 0.0f;   // what the lines above grew by, together
    for (size_t i = 0; i < out.lines.size(); ++i)
    {
        Line& ln = out.lines[i];
        float A = a0, D = d0;
        if (ln.cx)
        {
            for (uint32_t g = ln.g_from; g < ln.g_to && g < out.glyphs.size(); ++g)
            {
                A = fmaxf(A, out.glyphs[g].asc);
                D = fmaxf(D, out.glyphs[g].below);
            }
        }
        else
        {
            // The spans over what the line draws, in their own face and size.
            auto over = [&](size_t from, size_t to) {
                // In order (span_at): from the first that ends after the
                // line's start to the first that starts past its end.
                int first = -1;
                detail::span_at(spans, n, from, &first);
                const bool in_order = first >= 0;
                for (int k = in_order ? first : 0; k < n; ++k)
                {
                    const Span& sp = spans[k];
                    if (in_order && sp.from >= to)
                        break;
                    if (sp.from >= to || sp.to <= from || (!sp.face && !(sp.px > 0.0f)))
                        continue;
                    Face* const f  = sp.face ? sp.face : st.face;
                    const float px = sp.px > 0.0f ? sp.px : st.px;
                    if (!f)
                        continue;
                    const float a = floorf(ascent(f, px) + 0.5f);
                    A = fmaxf(A, a);
                    D = fmaxf(D, line_height(f, px) - a);
                }
            };
            over(ln.from, ln.to);   // an ellipsis and a hyphen take a character's span
            if (ln.ellipsis == 2)
                over(ln.from2, ln.to2);
        }
        ln.top  = floorf((float)i * lh + extra + 0.5f);
        ln.base = A;
        ln.h    = lh;
        if (A > a0 || D > d0)
        {
            ln.h = A + D;
            extra += ln.h - lh;
        }
    }
    return (float)out.lines.size() * lh + extra;
}

// The last line laid out, which a newline ends: its width without the blanks
// before the break. A right-to-left line has them at its left end (UAX #9
// L1 puts them at the paragraph's level), so its glyphs move left by as much.
void drop_trailing_blanks(Layout& out, const Style& st, const Span* spans, int n, const char* base)
{
    Line&  ln = out.lines.back();
    size_t t  = ln.to;
    while (t > ln.from && (base[t - 1] == ' ' || base[t - 1] == '\t' || base[t - 1] == '\r'))
        --t;
    if (t == ln.to)
        return;
    if (!ln.cx)
    {
        ln.width = measure_range(st, spans, n, base, base + ln.from, base + t);
        return;
    }
    float tw = 0.0f;
    for (uint32_t i = ln.c_from; i < ln.c_to && i < out.clusters.size(); ++i)
    {
        const Cluster& c = out.clusters[i];
        if (c.byte_from >= t && c.byte_from < ln.to)
            tw += c.x1 - c.x0;
    }
    if (tw <= 0.0f)
        return;
    ln.width = fmaxf(0.0f, ln.width - tw);
    if (ln.rtl)
    {
        for (uint32_t i = ln.g_from; i < ln.g_to && i < out.glyphs.size(); ++i)
            out.glyphs[i].x -= tw;
        for (uint32_t i = ln.c_from; i < ln.c_to && i < out.clusters.size(); ++i)
        {
            out.clusters[i].x0 -= tw;
            out.clusters[i].x1 -= tw;
        }
    }
}

} // namespace

void lay_out(Layout& out, const Style& st, const char* begin, const char* end,
             const Span* spans, int span_count,
             float wrap_w, Wrap wrap, int max_lines, Elide elide)
{
    const detail::OrderedSpans in_order(spans, span_count);
    out.lines.clear();
    // The complex lines' glyphs and clusters too: a Text lays out into the
    // Layout it keeps, and these grew by a line's worth at every relayout
    // (review 2026-11-05c).
    out.glyphs.clear();
    out.clusters.clear();
    out.w = out.h = 0.0f;
    out.truncated = false;
    if (!begin || begin > end)
        return;

    const float lh = st.line_height > 0.0f ? st.line_height : line_height(st.face, st.px);
    const bool  breaking = wrap != Wrap::None && wrap_w > 0.0f;
#ifdef DIL_TEXT_HYPHEN
    // The patterns of the language, when the text asked for hyphenation; soft hyphens work without.
    const hyph::Patterns* pattern =
        st.hyphenate ? hyph::find(st.hyph_lang && *st.hyph_lang ? st.hyph_lang : st.lang) : nullptr;
#endif

    const char* s = begin;
    for (;;)
    {
        const char* para_end = s;
        while (para_end < end && *para_end != '\n')
            ++para_end;

        const char* p = s;
        if (cx::needs_complex(s, para_end, st))
        {
            // Right to left, shaped or emoji: laid out as a whole (dil_textcx.cpp).
            cx::layout_paragraph(out, st, spans, span_count, begin, (size_t)(s - begin),
                                 (size_t)(para_end - begin), breaking ? wrap_w : 0.0f,
                                 breaking ? wrap : Wrap::None);
            p = para_end;
        }
        else
        {
        // Where a line may and must break, once for the paragraph (UAX #14):
        // when it wraps, or holds a hard line break of its own.
        const bool  hard_breaks = has_hard_break(s, para_end);
        std::vector<uint8_t> brk;
        if ((breaking && wrap != Wrap::Anywhere) || hard_breaks)
            break_map(s, para_end, brk);
        do
        {
            const char* eol    = para_end;
            const char* resume = nullptr;
#ifdef DIL_TEXT_HYPHEN
            bool        hyphen = false;
#endif
            if (breaking)
            {
                if (wrap == Wrap::Anywhere)
                    eol = wrap_any(st, spans, span_count, begin, p, para_end, wrap_w);
                else
                {
                    eol = wrap_word(st, spans, span_count, begin, p, para_end, wrap_w,
                                    wrap == Wrap::WordOrAny, brk.data(), s, &resume);
#ifdef DIL_TEXT_HYPHEN
                    const char* was = eol;
                    eol = try_hyphenate(st, spans, span_count, begin, p, eol, para_end, wrap_w, pattern,
                                        hyphen);
                    if (eol != was)
                        resume = eol;
#endif
                }
            }
            else if (hard_breaks)
                eol = wrap_word(st, spans, span_count, begin, p, para_end, 1.0e30f, false, brk.data(), s,
                                &resume);

            Line ln;
            ln.from  = (size_t)(p - begin);
            ln.to    = (size_t)(eol - begin);
            ln.width = measure_range(st, spans, span_count, begin, p, eol);
#ifdef DIL_TEXT_HYPHEN
            if (hyphen)
            {
                ln.hyphen = true;
                ln.width += glyph_advance(resolve(st, spans, span_count, ln.to - 1), U'-');
            }
#endif
            out.lines.push_back(ln);
            // A line cut anywhere may end in a blank that still fitted: it
            // hangs like the ones after it, as a word-wrapped line's do, and
            // is no part of the line's width. Counted, such a line was a
            // space too wide -- contentWidth, and where a centred or
            // right-aligned line stood (review 2026-11-11g).
            if (breaking && wrap == Wrap::Anywhere && eol < para_end)
                drop_trailing_blanks(out, st, spans, span_count, begin);

            // After a hard break the next line starts with whatever follows
            // it, blanks and all; after any other, past the blanks dropped.
            const bool after_hard = resume && resume > p && resume < para_end && !brk.empty() &&
                                    brk[(size_t)(resume - s)] == linebreak::kMandatory;
            p = resume ? resume : eol;
            if (!after_hard)
                while (p < para_end && (*p == ' ' || *p == '\t'))
                    ++p;
        } while (p < para_end);
        }

        if (para_end >= end)
            break;
        // A line a newline ends is as wide as its last character that is not
        // a blank: the blanks before the break hang past the edge
        // an alignment lines it up by. (they are kept on the text's last line,
        // and so does this.)
        if (!out.lines.empty())
            drop_trailing_blanks(out, st, spans, span_count, begin);
        s = para_end + 1;
        if (s >= end)
            break;   // a trailing newline adds no line, as DIL has always had it
    }

    if (max_lines > 0 && (int)out.lines.size() > max_lines)
    {
        out.lines.resize((size_t)max_lines);
        out.truncated = true;
        // The last visible line never runs past its own paragraph: that is elided
        // line alone, so "a\nb\nc" at one line is "a...", and the paragraphs
        // after it are not joined onto it as "abc".
        const char* const last_from = begin + out.lines.back().from;
        const char* const para_stop = (const char*)memchr(last_from, '\n', (size_t)(end - last_from));
        const char* const last_end  = para_stop ? para_stop : end;
        // What is left of the text belongs on the last visible line, so that an
        // ellipsis lands after as much as fits rather than after a word break.
        // Only with an ellipsis to place: without one the lines past the
        // limit are simply not shown, rather than run together onto
        // the last one far past the width.
        if (elide == Elide::None || !(wrap_w > 0.0f))
        {
            // The glyphs and clusters of complex lines that were cut off.
            const Line& keep = out.lines.back();
            if (keep.cx)
            {
                out.glyphs.resize(keep.g_to);
                out.clusters.resize(keep.c_to);
            }
        }
        else if (cx::needs_complex(last_from, last_end, st))
        {
            // ...which is a complex line when any of that is complex text.
            const size_t from = out.lines.back().from;
            if (out.lines.back().cx)
            {
                out.glyphs.resize(out.lines.back().g_from);
                out.clusters.resize(out.lines.back().c_from);
            }
            out.lines.pop_back();
            cx::layout_elided(out, st, spans, span_count, begin, from, (size_t)(last_end - begin),
                              wrap_w > 0.0f ? wrap_w : 1.0e9f, elide, para_stop != nullptr);
        }
        else
        {
            Line& kept  = out.lines.back();
            kept.to     = (size_t)(last_end - begin);
            kept.hyphen = false;
            kept.width  = measure_range(st, spans, span_count, begin, last_from, last_end);
            // Cut at a line break the line is not over the width, but it is still
            // not the whole text: the ellipsis says so (a multiline elide,
            // Right only). Too wide with it, the elide below cuts as usual.
            if (para_stop && elide == Elide::Right)
            {
                kept.ellipsis = 3;
                kept.width += glyph_advance(resolve(st, spans, span_count, kept.from), kEllipsis);
            }
        }
    }

    if (elide != Elide::None && wrap_w > 0.0f && !out.lines.empty())
    {
        Line& ln = out.lines.back();
        // A box exactly as wide as the text (width: implicitWidth) is not
        // over it: the two sums of the same advances may differ in the last
        // float bits, which cut "November 2026" to "November 20..." in a
        // DatePicker whose 600 weight was a thickened regular face (review
        // 2026-11-23b).
        const float kTie = 1.0f / 64.0f;
        if (ln.width > wrap_w + kTie && ln.cx)
        {
            const size_t from = ln.from, to = ln.to;
            out.glyphs.resize(ln.g_from);
            out.clusters.resize(ln.c_from);
            out.lines.pop_back();
            out.truncated = true;
            cx::layout_elided(out, st, spans, span_count, begin, from, to, wrap_w, elide);
        }
        else if (ln.width > wrap_w + kTie)
        {
            ln.hyphen = false;
            const char*    from = begin + ln.from;
            const char*    to   = begin + ln.to;
            const Resolved r    = resolve(st, spans, span_count, ln.from);
            const float    ew   = glyph_advance(r, kEllipsis);

            out.truncated = true;
            if (elide == Elide::Right)
            {
                const char* cut = fit_head(st, spans, span_count, begin, from, to, wrap_w - ew);
                ln.to       = (size_t)(cut - begin);
                ln.ellipsis = 3;
            }
            else if (elide == Elide::Left)
            {
                const char* cut = fit_tail(st, spans, span_count, begin, from, to, wrap_w - ew);
                ln.from     = (size_t)(cut - begin);
                ln.ellipsis = 1;
            }
            else
            {
                const float budget = wrap_w - ew;
                const char* cut1 = fit_head(st, spans, span_count, begin, from, to,
                                            budget * elide_head_share(elide));
                const float used = measure_range(st, spans, span_count, begin, from, cut1);
                const char* cut2 = fit_tail(st, spans, span_count, begin, cut1, to,
                                            budget - used);
                ln.to       = (size_t)(cut1 - begin);
                ln.from2    = (size_t)(cut2 - begin);
                ln.to2      = (size_t)(to - begin);
                ln.ellipsis = 2;
            }

            ln.width = measure_range(st, spans, span_count, begin, begin + ln.from,
                                     begin + ln.to) + ew;
            if (ln.ellipsis == 2)
                ln.width += measure_range(st, spans, span_count, begin, begin + ln.from2,
                                          begin + ln.to2);
        }
    }

    for (const Line& ln : out.lines)
        if (ln.width > out.w)
            out.w = ln.width;
    out.h = line_boxes(out, st, spans, span_count, lh);
}

void lay_out(Layout& out, const Style& st, const char* begin, const char* end,
             float wrap_w, Wrap wrap, int max_lines, Elide elide)
{
    Span one;
    one.from = 0;
    one.to   = (size_t)(end - begin);
    lay_out(out, st, begin, end, &one, 1, wrap_w, wrap, max_lines, elide);
}

const char* wrap_position(Face* f, float px, const char* s, const char* end, float wrap_w)
{
    if (!f || s >= end)
        return s;
    Style st_;
    st_.face = f;
    st_.px   = px;
    Span one;
    one.from = 0;
    one.to   = (size_t)(end - s);
    return wrap_word(st_, &one, 1, s, s, end, wrap_w, false);
}

Measured measure(Face* f, float px, const char* begin, const char* end, float wrap_w)
{
    Measured m;
    if (!f || !begin)
        return m;

    Style st_;
    st_.face = f;
    st_.px   = px;

    Layout lay;
    lay_out(lay, st_, begin, end, wrap_w, wrap_w > 0.0f ? Wrap::Word : Wrap::None,
            0, Elide::None);
    m.w     = lay.w;
    m.h     = lay.h;
    m.lines = (int)lay.lines.size();
    return m;
}

//-----------------------------------------------------------------------------
// Drawing
//-----------------------------------------------------------------------------

namespace {

// How far a synthetic italic leans: the shift at the top of the line, as a
// fraction of the pixel size. A faux oblique is about the same.
constexpr float kSlant = 0.21f;

// One glyph, on whatever page it landed on. Returns the pen's new x.
void put_raster(DrawList* dl, const Resolved& r, const Rasterised* g, float x, float y, uint32_t col)
{
    if (g && !g->blank && g->page >= 0 && g->page < (int)st().pages.size())
    {
        // One command covers a whole run: consecutive glyphs from one page hand
        // add_image() the texture that is already current, so nothing splits.
        Page* const     pg  = st().pages[(size_t)g->page];
        pg->last_used       = st().frame;   // not the page to wipe this frame
        const TextureId tex = pg->tex;
        if (g->kind >= 3)
        {
            // A hinted glyph is ink on whole pixels: put on whole device
            // pixels, or the filtering spreads each stem over two again.
            float tx = 0.0f, ty = 0.0f;
            if (dl->transform_translation_only())
            {
                tx = dl->transform().tx;
                ty = dl->transform().ty;
            }
            x = floorf(x + tx + 0.5f) - tx;
            y = floorf(y + ty + 0.5f) - ty;
        }
        const Vec2 a(x + g->x0, y + g->y0), b(x + g->x1, y + g->y1);
        if (!r.slant)
        {
            dl->add_image(tex, a, b, Vec2(g->u0, g->v0), Vec2(g->u1, g->v1), col);
        }
        else
        {
            // Sheared about the baseline, so the foot stays where it is and the
            // head leans. The quad is textured, so it costs nothing extra.
            const float base = y + floorf(ascent(r.face, r.px) + 0.5f);
            const float ta = (base - a.y) * kSlant;
            const float tb = (base - b.y) * kSlant;
            const Vec2 p[4] = { Vec2(a.x + ta, a.y), Vec2(b.x + ta, a.y),
                                Vec2(b.x + tb, b.y), Vec2(a.x + tb, b.y) };
            const Vec2 uv[4] = { Vec2(g->u0, g->v0), Vec2(g->u1, g->v0),
                                 Vec2(g->u1, g->v1), Vec2(g->u0, g->v1) };
            dl->add_image_quad(tex, p, uv, col);
        }
    }
}

// A distance-field glyph, scaled from kSdfPx to the size it is drawn at.
void put_sdf(DrawList* dl, const Resolved& r, const Rasterised* g, float x, float y, uint32_t col)
{
    if (!g || g->blank || g->page < 0 || g->page >= (int)st().pages.size())
        return;
    Page* const pg = st().pages[(size_t)g->page];
    pg->last_used  = st().frame;
    const float k    = r.px / kSdfPx;
    const float base = y + floorf(ascent(r.face, r.px) + 0.5f);
    const Vec2  a(x + g->x0 * k, base + g->y0 * k), b(x + g->x1 * k, base + g->y1 * k);
    const float ta = r.slant ? (base - a.y) * kSlant : 0.0f;
    const float tb = r.slant ? (base - b.y) * kSlant : 0.0f;
    const Vec2  p[4]  = { Vec2(a.x + ta, a.y), Vec2(b.x + ta, a.y), Vec2(b.x + tb, b.y), Vec2(a.x + tb, b.y) };
    const Vec2  uv[4] = { Vec2(g->u0, g->v0), Vec2(g->u1, g->v0), Vec2(g->u1, g->v1), Vec2(g->u0, g->v1) };
    dl->add_image_quad(pg->tex, p, uv, col);
}

// `base`, when not below 0: the baseline of the line `y` is the top of
// (Line::base), which the glyph is put on rather than on its own face's.
float put(DrawList* dl, const Resolved& r_, uint32_t bucket, char32_t cp_,
          float x, float y, uint32_t col, float base = -1.0f)
{
    if (!r_.face)
        return x;
    // A small capital: its capital, smaller, with its baseline on the line's.
    Resolved r  = r_;
    char32_t cp = cp_;
    if (small_cap(r, cp))
    {
        bucket = size_bucket(r.px);
        if (base < 0.0f)
            y += floorf(ascent(r_.face, r_.px) + 0.5f) - floorf(ascent(r.face, r.px) + 0.5f);
    }
    if (base >= 0.0f)
        y += base - floorf(ascent(r.face, r.px) + 0.5f);
    // Only under the variant draw() set: a distance field drawn as coverage
    // is a blur.
    if (r.sdf && g_sdf && dl->variant() == Variant::SdfText)
        put_sdf(dl, r, rasterise_sdf(r.face, cp, r.bold), x, y, col);
    else if (dl->variant() == Variant::LcdText)
        put_raster(dl, r, rasterise_lcd(r.face, bucket, cp, r.bold), x, y, col);
    else
        put_raster(dl, r, rasterise(r.face, bucket, cp, r.bold), x, y, col);
    return x + glyph_advance(r_, cp_);
}

// A byte range of the text, in whatever spans cover it.
float put_range(DrawList* dl, const Style& st_, const Span* spans, int n, const char* base,
                size_t from, size_t to, float x, float y, uint32_t col, float line_base = -1.0f,
                float space_extra = 0.0f)
{
    const char* s = base + from;
    const char* e = base + to;
    // What the spans say holds from one span edge to the next, so it is
    // worked out once a run rather than once a glyph: a rich page with
    // hundreds of spans walked them all for every character.
    Resolved r;
    uint32_t c     = col;
    float    yr    = y;    // the run's top: its baseline on the line's (put())
    size_t   until = 0;    // the first byte past which it has to be asked again
    size_t   since = 1;    // ...and the first it holds from (none yet)
    Pen      pen;
    // The run's underline or strikeout (Span::deco), drawn from where it
    // started to where the pen is when it ends.
    uint8_t  dk = 0;
    float    dx0 = 0.0f, dbase = 0.0f;
    uint32_t dc = 0;
    Resolved dr;
    auto deco_end = [&]() {
        if (dk)
            draw_decoration(dl, dr.face, dr.px, dr.bold, dk, dx0, x, dbase, dc);
        dk = 0;
    };
    while (s < e)
    {
        char32_t    cp   = 0;
        const int   used = utf8_next(s, e, &cp);
        const size_t at  = (size_t)(s - base);

        if (at >= until || at < since)
        {
            deco_end();
            r     = resolve(st_, spans, n, at);
            c     = col;
            yr    = line_base >= 0.0f && r.face ? y + line_base - floorf(ascent(r.face, r.px) + 0.5f) : y;
            until = (size_t)-1;
            since = at;
            bool found = false;
            int  next  = -1;
            const int over = detail::span_at(spans, n, at, &next);
            if (next >= 0)
            {
                // In order: the span over it, which ends the run, or the next
                // one, which starts where the run ends.
                if (over >= 0)
                {
                    if (spans[over].has_col)
                        c = spans[over].col;
                    dk    = spans[over].deco;
                    found = true;
                    until = spans[over].to;
                }
                else if (next < n)
                    until = spans[next].from;
            }
            else
                for (int i = 0; i < n; ++i)
                {
                    if (!found && at >= spans[i].from && at < spans[i].to)
                    {
                        if (spans[i].has_col)
                            c = spans[i].col;
                        dk    = spans[i].deco;
                        found = true;
                    }
                    if (spans[i].from > at && spans[i].from < until)
                        until = spans[i].from;
                    if (spans[i].to > at && spans[i].to < until)
                        until = spans[i].to;
                }
            if (dk && r.face)
            {
                dr    = r;
                dc    = c;
                dx0   = x;
                dbase = yr + floorf(ascent(r.face, r.px) + 0.5f);
            }
            else
                dk = 0;
        }

        if (cp == U'\n' || cp == U'\r')
            pen.prev = cp;
        else
        {
            float       k   = 0.0f;
            const float adv = pen.go(r, cp, &k);
            x += k;
#ifdef DIL_TEXT_HYPHEN
            if (cp != 0xAD)
#endif
                if (cp != U'\t' && r.face)
                    put(dl, r, size_bucket(r.px), cp, x, yr, c);
            if (r.face)
                x += adv - k;
            // Justified: every space widened (justify_space()).
            if (cp == U' ' && space_extra != 0.0f)
            {
                x += space_extra;
                pen.x += space_extra;
            }
        }
        s += used;
    }
    deco_end();
    return x;
}

} // namespace

float line_offset(size_t i, float lh) { return floorf((float)i * lh + 0.5f); }

float line_left(const Style& st, const Layout& lay, const char* base, size_t i, float x, int align,
                float box_w)
{
    if (i >= lay.lines.size())
        return st.exact_x ? x : snap_down(x);
    const Line& ln = lay.lines[i];
    const float w  = box_w > 0.0f ? box_w : lay.w;
    if (align == kAlignAuto || align == kAlignJustify)
        align = (ln.cx ? ln.rtl : cx::plain_line_rtl(st, base, ln)) ? 2 : 0;
    if (align == 1)      x += (w - ln.width) * 0.5f;
    else if (align == 2) x += w - ln.width;
    return st.exact_x ? x : snap_down(x);
}

float justify_space(const Layout& lay, const char* base, size_t i, int align, float box_w)
{
    if (align != kAlignJustify || !base || i + 1 >= lay.lines.size())
        return 0.0f;
    const Line& ln = lay.lines[i];
    if (ln.cx || ln.ellipsis != 0 || ln.to <= ln.from)
        return 0.0f;
    // A paragraph's last line: a line break ends it, or comes before the next.
    const size_t next = lay.lines[i + 1].from;
    for (size_t k = ln.to - 1; k < next; ++k)
        if (base[k] == '\n' || base[k] == '\r')
            return 0.0f;
    size_t e = ln.to;
    while (e > ln.from && base[e - 1] == ' ')
        --e;
    int spaces = 0;
    for (size_t k = ln.from; k < e; ++k)
        spaces += base[k] == ' ';
    const float w = box_w > 0.0f ? box_w : lay.w;
    return spaces > 0 && w > ln.width ? (w - ln.width) / (float)spaces : 0.0f;
}

void draw(DrawList* dl, const Style& st_, const Layout& lay, const char* base,
          const Span* spans, int span_count, Vec2 at, uint32_t col, int align, float box_w)
{
    if (!dl || !base || lay.lines.empty() || (col & 0xFF000000u) == 0)
        return;
    const detail::OrderedSpans in_order(spans, span_count);

    const float lh = st_.line_height > 0.0f ? st_.line_height : line_height(st_.face, st_.px);
    const float w  = box_w > 0.0f ? box_w : lay.w;

    // Distance-field glyphs are drawn through their own variant, whose one
    // number is where the outline is.
    const bool    sdf = st_.sdf && g_sdf;
    VariantParams sdf_p;
    sdf_p.p[0] = 128.0f / 255.0f;
    if (sdf)
        dl->set_variant(Variant::SdfText, &sdf_p);
    // ClearType: under nothing but a translation, so each subpixel lands on
    // its own; else (and on a backend without the blend) greyscale.
    const bool lcd = !sdf && g_sys && g_raster == Raster::DWriteClearType && g_sys->lcd_ok && g_sys->lcd_ok() &&
                     dl->variant() == Variant::None && dl->transform_translation_only();
    VariantParams lcd_p;   // none it reads; set_variant() takes no params as None
    if (lcd)
        dl->set_variant(Variant::LcdText, &lcd_p);

    // A run starts on whole pixels, which keeps a glyph's oversampled
    // bitmap landing the same way from frame to frame -- whole units of the
    // coordinates it is drawn in, rounded down (towards -inf, so a line
    // crossing the top of the screen does not stall a pixel there). Not
    // device pixels under a translation: then what a subtree drew would
    // depend on the fraction of a pixel it was moved by, and a recording of
    // it replayed elsewhere would not be what painting it there draws.
    const bool  moved_only = dl->transform_translation_only();
    const float oy = moved_only ? dl->transform().ty : 0.0f;
    const float top = snap_down(at.y);

    // A line's top and height: its box (Line::top, h), or, with none, the
    // even lines it was before boxes.
    auto line_y = [&](size_t i) { return lay.lines[i].h > 0.0f ? lay.lines[i].top : line_offset(i, lh); };
    auto line_h = [&](size_t i) { return lay.lines[i].h > 0.0f ? lay.lines[i].h : lh; };

    // The lines inside the clip, give or take one for what leans out of its
    // line box: a long text in a scrolled view draws what shows. Only under a
    // translation, where the clip is a band of these coordinates. A recording
    // lifts the clip (record_begin), so what it keeps is every line.
    size_t first = 0, last = lay.lines.size();
    if (moved_only && lh > 0.0f && lay.lines.size() > 8)
    {
        const ClipRect cl = dl->clip();
        const float    y0 = cl.y0 - oy - lh, y1 = cl.y1 - oy + lh;
        // The tops run down the page: the first line ending below y0, and the
        // first starting at or past y1.
        size_t lo = 0, hi = lay.lines.size();
        while (lo < hi)
        {
            const size_t mid = (lo + hi) / 2;
            if (top + line_y(mid) + line_h(mid) <= y0) lo = mid + 1; else hi = mid;
        }
        first = lo;
        hi    = lay.lines.size();
        while (lo < hi)
        {
            const size_t mid = (lo + hi) / 2;
            if (top + line_y(mid) < y1) lo = mid + 1; else hi = mid;
        }
        last = lo;
    }

    for (size_t i = first; i < last; ++i)
    {
        const Line& ln = lay.lines[i];
        float       x  = line_left(st_, lay, base, i, at.x, align, w);
        const float y  = top + line_y(i);
        const float lb = ln.h > 0.0f ? ln.base : -1.0f;   // its baseline, for put()

        if (ln.cx)
        {
            // Shaped glyphs are ordinary ones.
            if (sdf || lcd)
                dl->set_variant(Variant::None);
            cx::draw_line(dl, lay, ln, spans, span_count, x, y, col);
            if (sdf)
                dl->set_variant(Variant::SdfText, &sdf_p);
            if (lcd)
                dl->set_variant(Variant::LcdText, &lcd_p);
            continue;
        }

        const Resolved r  = resolve(st_, spans, span_count, ln.from);
        const uint32_t ec = col;

        if (ln.ellipsis == 1)
            x = put(dl, r, size_bucket(r.px), kEllipsis, x, y, ec, lb);

        x = put_range(dl, st_, spans, span_count, base, ln.from, ln.to, x, y, col, lb,
                      justify_space(lay, base, i, align, w) + st_.space_extra);

        if (ln.ellipsis == 2)
        {
            x = put(dl, r, size_bucket(r.px), kEllipsis, x, y, ec, lb);
            x = put_range(dl, st_, spans, span_count, base, ln.from2, ln.to2, x, y, col, lb);
        }
        else if (ln.ellipsis == 3)
        {
            x = put(dl, r, size_bucket(r.px), kEllipsis, x, y, ec, lb);
        }
        if (ln.hyphen && ln.to > ln.from)
            put(dl, resolve(st_, spans, span_count, ln.to - 1), size_bucket(resolve(st_, spans, span_count, ln.to - 1).px),
                U'-', x, y, ec, lb);
    }
    if (sdf || lcd)
        dl->set_variant(Variant::None);
}

size_t hit(const Style& st_, const Layout& lay, const char* base, const Span* spans, int span_count,
           Vec2 at, int align, float box_w, Vec2 p)
{
    if (!base || lay.lines.empty())
        return kNoHit;
    const detail::OrderedSpans in_order(spans, span_count);

    const float lh  = st_.line_height > 0.0f ? st_.line_height : line_height(st_.face, st_.px);
    const float w   = box_w > 0.0f ? box_w : lay.w;
    const float top = snap_down(at.y);
    if (lh <= 0.0f || p.y < top)
        return kNoHit;
    // The line draw() puts there: the last whose top (Line::top, rounded as
    // line_offset() rounds) is at or above the point, and which reaches it.
    auto line_y = [&](size_t i) { return lay.lines[i].h > 0.0f ? lay.lines[i].top : line_offset(i, lh); };
    size_t lo = 0, hi = lay.lines.size();
    while (lo < hi)
    {
        const size_t mid = (lo + hi) / 2;
        if (line_y(mid) <= p.y - top) lo = mid + 1; else hi = mid;
    }
    if (lo == 0)
        return kNoHit;
    const size_t li = lo - 1;
    // Past the last line: below where a next one would start.
    if (li + 1 == lay.lines.size() && p.y - top >= floorf(lay.h + 0.5f))
        return kNoHit;

    // The line as draw() places it, glyph by glyph.
    const Line& ln = lay.lines[li];
    float       x  = line_left(st_, lay, base, li, at.x, align, w);
    if (p.x < x)
        return kNoHit;
    if (ln.cx)
        return cx::hit_line(lay, ln, p.x - x);
    const float js = justify_space(lay, base, li, align, w) + st_.space_extra;   // as draw() widens spaces

    // A character owns from where it is drawn to where the next one is, so a
    // pair kerned apart leaves no gap between them that hits neither.
    auto walk = [&](size_t from, size_t to) -> size_t {
        const char* s = base + from;
        const char* e = base + to;
        Pen    pen;
        size_t last = kNoHit;   // the character before, drawn from last_x
        float  last_x = 0.0f;
        while (s < e)
        {
            char32_t     cp   = 0;
            const int    used = utf8_next(s, e, &cp);
            const size_t here = (size_t)(s - base);
            if (cp == U'\n' || cp == U'\r')
                pen.prev = cp;
            else
            {
                const Resolved r = resolve(st_, spans, span_count, here);
                float          k = 0.0f;
                const float    a = pen.go(r, cp, &k);
                const float    adv = r.face ? a - k : 0.0f;
                x += k;
                if (last != kNoHit && p.x >= last_x && p.x < x)
                    return last;
                last   = here;
                last_x = x;
                x += adv;
                if (cp == U' ' && js != 0.0f)
                {
                    x += js;
                    pen.x += js;
                }
            }
            s += used;
        }
        if (last != kNoHit && p.x >= last_x && p.x < x)
            return last;
        return kNoHit;
    };
    auto skip_ellipsis = [&]() {
        const Resolved r = resolve(st_, spans, span_count, ln.from);
        if (r.face)
            x += glyph_advance(r, kEllipsis);
    };

    if (ln.ellipsis == 1)
        skip_ellipsis();
    size_t at_char = walk(ln.from, ln.to);
    if (at_char != kNoHit)
        return at_char;
    if (ln.ellipsis == 2)
    {
        skip_ellipsis();
        at_char = walk(ln.from2, ln.to2);
    }
    return at_char;
}

float advance(const Style& st, char32_t cp)
{
    return glyph_advance(resolve(st, nullptr, 0, 0), cp);
}

float kern(const Style& st, char32_t a, char32_t b)
{
    Resolved ra = resolve(st, nullptr, 0, 0), rb = ra;
    small_cap(ra, a);
    small_cap(rb, b);
    return pair_kern(ra.face, ra.px, a, rb.face, rb.px, b);
}

void draw(DrawList* dl, const Style& st, Vec2 at, uint32_t col, const std::u32string& s, size_t from,
          size_t to)
{
    if (!dl || !st.face || from >= to || to > s.size() || (col & 0xFF000000u) == 0)
        return;
    // As UTF-8, laid out as one line and drawn as a plain Text's is.
    std::string u8;
    u8.reserve((to - from) * 2);
    for (size_t i = from; i < to; ++i)
    {
        const char32_t c = s[i];
        if (c < 0x80)
            u8 += (char)c;
        else if (c < 0x800)
        {
            u8 += (char)(0xC0 | (c >> 6));
            u8 += (char)(0x80 | (c & 0x3F));
        }
        else if (c < 0x10000)
        {
            u8 += (char)(0xE0 | (c >> 12));
            u8 += (char)(0x80 | ((c >> 6) & 0x3F));
            u8 += (char)(0x80 | (c & 0x3F));
        }
        else
        {
            u8 += (char)(0xF0 | (c >> 18));
            u8 += (char)(0x80 | ((c >> 12) & 0x3F));
            u8 += (char)(0x80 | ((c >> 6) & 0x3F));
            u8 += (char)(0x80 | (c & 0x3F));
        }
    }
    Layout lay;
    lay_out(lay, st, u8.c_str(), u8.c_str() + u8.size(), 0.0f, Wrap::None, 0, Elide::None);
    draw(dl, st, lay, u8.c_str(), nullptr, 0, at, col, 0, 0.0f);
}

void draw(DrawList* dl, Face* f, float px, Vec2 at, uint32_t col,
          const char* begin, const char* end, float wrap_w)
{
    if (!dl || !f || !begin || begin >= end || (col & 0xFF000000u) == 0)
        return;

    Style st_;
    st_.face = f;
    st_.px   = px;

    Span one;
    one.from = 0;
    one.to   = (size_t)(end - begin);

    Layout lay;
    lay_out(lay, st_, begin, end, &one, 1, wrap_w,
            wrap_w > 0.0f ? Wrap::Word : Wrap::None, 0, Elide::None);
    draw(dl, st_, lay, begin, &one, 1, at, col, 0, 0.0f);
}

void draw(DrawList* dl, Face* f, float px, Vec2 at, uint32_t col,
          const std::u32string& s, size_t from, size_t to)
{
    if (!dl || !f || from >= to || from >= s.size() || (col & 0xFF000000u) == 0)
        return;
    if (to > s.size())
        to = s.size();

    Resolved r;
    r.face = f;
    r.px   = px;
    const uint32_t bucket = size_bucket(px);
    float x = snap_down(at.x);
    const float y = snap_down(at.y);
    Pen pen;
    for (size_t i = from; i < to; ++i)
    {
        float       k   = 0.0f;
        const float adv = pen.go(r, s[i], &k);
        x += k;
        if (s[i] != U'\t')
            put(dl, r, bucket, s[i], x, y, col);
        x += adv - k;
    }
}

//-----------------------------------------------------------------------------
// The atlas, per frame
//-----------------------------------------------------------------------------

uint32_t atlas_epoch() { return st().epoch; }

namespace {
// DrawShared::touch_texture: a replay drawing from a page keeps it this frame's.
void touch_page(TextureId t)
{
    State& s = st();
    if (!t)
        return;
    for (Page* p : s.pages)
        if (p->tex == t)
        {
            p->last_used = s.frame;
            return;
        }
}
} // namespace

void flush_uploads()
{
    for (Page* p : st().pages)
    {
        if (!p->tex || p->dirty_y0 >= p->dirty_y1)
            continue;
        // Whole rows: they are contiguous in `pix`, and one upload of a band
        // is cheaper than one per glyph however much of the band is new.
        const int    y0  = p->dirty_y0, h = p->dirty_y1 - p->dirty_y0;
        const size_t bpp = p->color ? 4 : 1;
        // Glyphs only added: every glyph has a clear gutter, so no texel a
        // glyph drawn before samples has changed (see Page::wiped).
        quiet_texture_notes(!p->wiped);
        gpu::update_texture(p->tex, 0, y0, kPageW, h, p->color ? gpu::Format::RGBA8 : gpu::Format::R8,
                            &p->pix[(size_t)y0 * kPageW * bpp]);
        quiet_texture_notes(false);
        p->dirty_y0 = p->dirty_y1 = 0;
        p->wiped    = false;
    }
}

bool pinned_block(int w, int h, const uint8_t* pixels, int& id)
{
    State& s = st();
    if (w <= 0 || h <= 0 || !pixels)
        return false;
    if (s.pages.empty())
        add_page();
    if (s.pages.empty() || s.pages[0]->color)
        return false;
    // Page 0 is never wiped (evict_page() starts at 1), which is what makes a
    // block on it safe to keep.
    Page*      p = s.pages[0];
#ifdef DIL_SOFT
    if (p->baked)
        return false;   // no room on a page that cannot be written to
#endif
    stbrp_rect r{};
    r.w = w + kGutter;
    r.h = h + kGutter;
    stbrp_pack_rects(&p->rp, &r, 1);
    if (!r.was_packed)
        return false;
    for (int y = 0; y < h; ++y)
        memcpy(&p->pix[(size_t)(r.y + y) * kPageW + r.x], pixels + (size_t)y * (size_t)w, (size_t)w);
    p->dirty(r.y, r.y + h);
    Pinned b;
    b.x = r.x;
    b.y = r.y;
    b.w = w;
    b.h = h;
    b.px.assign(pixels, pixels + (size_t)w * (size_t)h);
    s.pinned.push_back(std::move(b));
    id = (int)s.pinned.size() - 1;
    return true;
}

bool pinned_block_at(int id, AtlasBlock& out)
{
    State& s = st();
    if (id < 0 || (size_t)id >= s.pinned.size() || s.pages.empty() || !s.pages[0]->tex)
        return false;
    const Pinned& b = s.pinned[(size_t)id];
    if (b.x < 0 || b.y < 0)
        return false;   // reset_atlas() found it no room
    s.pages[0]->last_used = s.frame;
    out.tex = s.pages[0]->tex;
    out.u0  = (float)b.x / (float)kPageW;
    out.v0  = (float)b.y / (float)kPageH;
    out.du  = 1.0f / (float)kPageW;
    out.dv  = 1.0f / (float)kPageH;
    return true;
}

void frame_begin()
{
    ++st().frame;
    // Every backend hands over what was rasterised before it draws.
    draw_shared().before_render = &flush_uploads;
    draw_shared().touch_texture = &touch_page;
    sync_pages();
    flush_uploads();
    if (st().pages.empty())
        return;

    DrawShared& sh = draw_shared();
    sh.white_tex = st().pages[0]->tex;
    sh.white_uv  = Vec2(((float)st().white_x + 2.0f) / (float)kPageW,
                        ((float)st().white_y + 2.0f) / (float)kPageH);
}

void reset_atlas()
{
    State& s = st();
#ifdef DIL_FONT_BAKED
    // Nothing here can be made again: the baked page and its glyphs stay.
    for (const Page* p : s.pages)
        if (p->baked)
            return;
#endif
    s.glyphs.clear();
    s.gglyphs.clear();
    s.cglyphs.clear();
    s.sglyphs.clear();
    s.lglyphs.clear();
    for (size_t i = 0; i < s.pages.size(); ++i)
    {
        Page* p = s.pages[i];
#ifdef DIL_SOFT
        if (p->baked)
        {
            // Every glyph is to be made again, at another size perhaps: the
            // page becomes an ordinary one, in memory.
            p->baked = nullptr;
            p->pix.assign((size_t)kPageW * kPageH, 0);
            if (p->tex)
                gpu::destroy_texture(p->tex);
            p->tex = page_texture(false, p->pix.data());
        }
#endif
        std::fill(p->pix.begin(), p->pix.end(), (uint8_t)0);
        stbrp_init_target(&p->rp, kPageW, kPageH, p->nodes.data(), (int)p->nodes.size());
        p->dirty(0, kPageH);
        p->wiped = true;
        if (i != 0 || p->color)
            continue;
        // Page 0 as add_page() first made it -- the white block, packed into an
        // empty page so it lands where it always does -- then every pinned block
        // again, in the order they were asked for: their ids stay valid, only
        // where they sit may move (pinned_block_at() reads it each draw).
        stbrp_rect r{};
        r.w = 4 + kGutter;
        r.h = 4 + kGutter;
        stbrp_pack_rects(&p->rp, &r, 1);
        for (int y = 0; y < 4; ++y)
            memset(&p->pix[(size_t)(r.y + y) * kPageW + r.x], 255, 4);
        s.white_x = r.x;
        s.white_y = r.y;
        for (Pinned& b : s.pinned)
        {
            stbrp_rect q{};
            q.w = b.w + kGutter;
            q.h = b.h + kGutter;
            stbrp_pack_rects(&p->rp, &q, 1);
            if (!q.was_packed)
            {
                // Packed once beside glyphs, it fits an empty page in the same
                // order -- but were it ever not to, q.x/q.y are 0xFFFF and the
                // copy below would write past the page: the block is lost
                // instead (pinned_block_at() says so).
                b.x = b.y = -1;
                continue;
            }
            b.x = q.x;
            b.y = q.y;
            for (int y = 0; y < b.h; ++y)
                memcpy(&p->pix[(size_t)(q.y + y) * kPageW + q.x], b.px.data() + (size_t)y * (size_t)b.w,
                       (size_t)b.w);
        }
    }
    if (++s.epoch == 0)
        s.epoch = 1;
}

void graphics_lost()
{
    for (Page* p : st().pages)
        p->tex = 0;
    st().gen = -1;
    draw_shared().white_tex = 0;
}

#ifdef DIL_SOFT
// The file is dil_font_baked.h's: a header, a block a face, one entry a
// glyph, the page's pixels.
bool write_baked(const char* path, bool whole_sets)
{
#ifdef DIL_FONT_BAKED
    (void)path;
    (void)whole_sets;
    return false;   // made where there are font files to make it from
#else
    State& s = st();
    if (s.pages.empty() || s.pages[0]->color || !path)
        return false;
    if (whole_sets && !s.pages[0]->baked)
    {
        // face, weight and size of every glyph drawn: the key without its
        // code point
        std::vector<uint64_t> sets;
        for (const auto& kv : s.glyphs)
            if (kv.second.kind == 0)
                sets.push_back(kv.first >> 21);
        std::sort(sets.begin(), sets.end());
        sets.erase(std::unique(sets.begin(), sets.end()), sets.end());
        for (uint64_t set : sets)
        {
            Face* f = nullptr;
            for (Face* q : s.faces)
                if (q->id == (uint32_t)(set >> 27))
                    f = q;
            if (!f)
                continue;
            const uint32_t bucket = (uint32_t)(set & 0x1FFFFFFu);
            const int      bold   = (int)((set >> 25) & 3u);
            for (char32_t cp = 0x21; cp < 0x3000; ++cp)
                if (stbtt_FindGlyphIndex(&f->info, (int)cp) != 0)
                    rasterise(f, bucket, cp, bold);
        }
    }
    std::vector<uint8_t> out;
    auto put = [&](const void* p, size_t n) { out.insert(out.end(), (const uint8_t*)p, (const uint8_t*)p + n); };
    BakedHead h{};
    h.magic   = kBakedMagic;
    h.version = kBakedVersion;
    h.page_w  = (uint32_t)kPageW;
    h.page_h  = (uint32_t)kPageH;
    h.white_x = (uint32_t)s.white_x;
    h.white_y = (uint32_t)s.white_y;
    h.faces   = (uint32_t)s.faces.size();
    std::vector<BakedGlyph> rows;
    for (const auto& kv : s.glyphs)
    {
        const Rasterised& g = kv.second;
        if ((g.page != 0 && !g.blank) || g.kind != 0)
            continue;   // on a later page, or not a plain shape: made on the device, if it can
        BakedGlyph b{};
        b.key_lo = (uint32_t)kv.first;
        b.key_hi = (uint32_t)(kv.first >> 32);
        b.u0 = g.u0; b.v0 = g.v0; b.u1 = g.u1; b.v1 = g.v1;
        b.x0 = g.x0; b.y0 = g.y0; b.x1 = g.x1; b.y1 = g.y1;
        b.blank_kind = (g.blank ? 1u : 0u) | ((uint32_t)g.kind << 8);
        rows.push_back(b);
    }
    // (in the keys' order, so that the same run writes the same file)
    std::sort(rows.begin(), rows.end(), [](const BakedGlyph& a, const BakedGlyph& b) {
        return a.key_hi != b.key_hi ? a.key_hi < b.key_hi : a.key_lo < b.key_lo;
    });
    h.glyphs = (uint32_t)rows.size();
    put(&h, sizeof h);
    for (Face* f : s.faces)
    {
        // What laying text out asks of the face, for a build that carries no
        // font file: every character it has from the space up to the CJK
        // blocks, with its advance, and every pair among them that kerns.
        BakedFaceHead fh{};
        fh.ttf_size = (uint32_t)f->size;
        fh.weight   = WeightNormal;
        {
            bool found = false;
            for (const Registered& r : s.registry)
                if (r.face == f && !found)
                {
                    fh.weight = (uint32_t)r.weight;
                    found     = true;
                }
            if (!found)
            {
                int w = WeightNormal;
                face_style(f, &w, nullptr);
                fh.weight = (uint32_t)w;
            }
        }
        fh.upem = (uint32_t)(1.0f / stbtt_ScaleForMappingEmToPixels(&f->info, 1.0f) + 0.5f);
        fh.asc  = f->asc_u;
        fh.desc = f->desc_u;
        fh.gap  = f->gap_u;
        uint32_t post = 0, post_len = 0;
        if (table_span(f, "post", post, post_len) && post_len >= 12)
        {
            fh.has_post    = 1;
            fh.under_pos   = (int16_t)be16(f->data + post + 8);
            fh.under_thick = (int16_t)be16(f->data + post + 10);
        }
        std::vector<BakedCp> cps;
        std::vector<int>     gis;
        auto take = [&](char32_t cp) {
            const int gi = stbtt_FindGlyphIndex(&f->info, (int)cp);
            if (gi == 0)
                return;
            BakedCp c{};
            c.cp  = (uint32_t)cp;
            const int adv = advance_unscaled(f, gi);
            c.adv = (uint16_t)(adv < 0 ? 0 : (adv > 65535 ? 65535 : adv));
            cps.push_back(c);
            gis.push_back(gi);
        };
        for (char32_t cp = 0x20; cp < 0x3000; ++cp)
            take(cp);
        take(0xFFFD);
        std::vector<BakedPair> pairs;
        if (f->kern_src)
            for (size_t a = 0; a < gis.size(); ++a)
            {
                if (!starts_pair(f, gis[a]))
                    continue;
                for (size_t b = 0; b < gis.size(); ++b)
                {
                    const int16_t k = kern_units(f, gis[a], gis[b]);
                    if (!k)
                        continue;
                    BakedPair pr{};
                    pr.g1    = (uint16_t)(a + 1);
                    pr.g2    = (uint16_t)(b + 1);
                    pr.units = k;
                    pairs.push_back(pr);
                }
            }
        fh.glyphs = (uint32_t)cps.size();
        fh.pairs  = (uint32_t)pairs.size();
        fh.bytes  = (uint32_t)(sizeof fh + cps.size() * sizeof(BakedCp) + pairs.size() * sizeof(BakedPair));
        put(&fh, sizeof fh);
        if (!cps.empty())
            put(cps.data(), cps.size() * sizeof(BakedCp));
        if (!pairs.empty())
            put(pairs.data(), pairs.size() * sizeof(BakedPair));
    }
    if (!rows.empty())
        put(rows.data(), rows.size() * sizeof(BakedGlyph));
    put(s.pages[0]->pixels(), (size_t)kPageW * kPageH);
    FILE* f = fopen(path, "wb");
    if (!f)
        return false;
    const bool ok = fwrite(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
#endif
}

bool adopt_baked(const void* data, size_t size)
{
    State& s = st();
    BakedHead h{};
    if (!data || size < sizeof h)
        return false;
    memcpy(&h, data, sizeof h);
    if (h.magic != kBakedMagic || h.version != kBakedVersion)
    {
        log_error("dil", "baked glyphs: not a file this build reads; made again, it would be");
        return false;
    }
    if (h.page_w != (uint32_t)kPageW || h.page_h != (uint32_t)kPageH || !s.pages.empty())
    {
        log_error("dil", "baked glyphs: for a page of %u x %u, not this build's %d x %d, or adopted too late",
                  h.page_w, h.page_h, kPageW, kPageH);
        return false;
    }
    // The faces' blocks: every one inside the file, before any is believed.
    const uint8_t* const base = (const uint8_t*)data;
    size_t               at   = sizeof h;
    std::vector<size_t>  blocks;
    for (uint32_t i = 0; i < h.faces; ++i)
    {
        BakedFaceHead fh{};
        if (at + sizeof fh > size)
            return false;
        memcpy(&fh, base + at, sizeof fh);
        if (fh.bytes < sizeof fh || (fh.bytes & 3u) || fh.bytes > size - at)
            return false;
        blocks.push_back(at);
        at += fh.bytes;
    }
    const size_t page_bytes = (size_t)h.page_w * h.page_h;
    if ((size - at) / sizeof(BakedGlyph) < h.glyphs || size - at - (size_t)h.glyphs * sizeof(BakedGlyph) < page_bytes)
        return false;
#ifdef DIL_FONT_BAKED
    // The faces are the file's own.
    if (!s.faces.empty())
    {
        log_error("dil", "baked glyphs: faces were loaded before them");
        return false;
    }
    for (size_t b : blocks)
    {
        BakedFaceHead fh{};
        memcpy(&fh, base + b, sizeof fh);
        if (!make_face({}, base + b, fh.bytes))
        {
            log_error("dil", "baked glyphs: a face could not be read");
            return false;
        }
    }
#else
    // Made from the faces this program has, in this order?
    bool same = h.faces == (uint32_t)s.faces.size();
    for (size_t i = 0; same && i < blocks.size(); ++i)
    {
        BakedFaceHead fh{};
        memcpy(&fh, base + blocks[i], sizeof fh);
        same = fh.ttf_size == (uint32_t)s.faces[i]->size;
    }
    if (!same)
    {
        log_error("dil", "baked glyphs: made from other fonts than the program's; they are made here instead");
        return false;
    }
#endif
    Page* p  = new Page();
    p->baked = base + at + (size_t)h.glyphs * sizeof(BakedGlyph);
    p->nodes.resize(kPageW);
    stbrp_init_target(&p->rp, kPageW, kPageH, p->nodes.data(), (int)p->nodes.size());
    {
        // Full, to everything that packs: nothing can be written to it.
        stbrp_rect all{};
        all.w = kPageW;
        all.h = kPageH;
        stbrp_pack_rects(&p->rp, &all, 1);
    }
    s.pages.push_back(p);
    s.white_x = (int)h.white_x;
    s.white_y = (int)h.white_y;
    p->tex    = page_texture(false, p->baked);
    const uint8_t* row = base + at;
    for (uint32_t i = 0; i < h.glyphs; ++i, row += sizeof(BakedGlyph))
    {
        BakedGlyph b;
        memcpy(&b, row, sizeof b);
        Rasterised g;
        g.blank = (b.blank_kind & 1u) != 0;
        g.kind  = (uint8_t)(b.blank_kind >> 8);
        g.page  = g.blank ? -1 : 0;
        g.u0 = b.u0; g.v0 = b.v0; g.u1 = b.u1; g.v1 = b.v1;
        g.x0 = b.x0; g.y0 = b.y0; g.x1 = b.x1; g.y1 = b.y1;
        const uint64_t key = ((uint64_t)b.key_hi << 32) | b.key_lo;
        s.glyphs.emplace(key, g);
#ifdef DIL_FONT_BAKED
        if (!g.blank && (s.baked_sets.empty() || s.baked_sets.back() != (key >> 21)))
            s.baked_sets.push_back(key >> 21);   // (the file is in the keys' order)
#endif
    }
    return true;
}

int baked_pages()
{
    int n = 0;
    for (const Page* p : st().pages)
        if (p->baked)
            ++n;
    return n;
}

Face* baked_face(int index, int* weight)
{
#ifdef DIL_FONT_BAKED
    State& s = st();
    if (index < 0 || (size_t)index >= s.faces.size())
        return nullptr;
    if (weight)
        *weight = (int)s.faces[(size_t)index]->info.h.weight;
    return s.faces[(size_t)index];
#else
    (void)index;
    (void)weight;
    return nullptr;
#endif
}
#endif

AtlasStats atlas_stats()
{
    AtlasStats a;
    a.pages  = (int)st().pages.size();
    a.glyphs = (int)(st().glyphs.size() + st().gglyphs.size() + st().cglyphs.size());
    a.faces  = (int)st().faces.size();
    a.page_w = kPageW;
    a.page_h = kPageH;
    return a;
}

//-----------------------------------------------------------------------------
// A line of an editor
//-----------------------------------------------------------------------------

namespace {

std::string utf8_of_range(const std::u32string& s, size_t from, size_t to, std::vector<uint32_t>& cp_byte)
{
    std::string u8;
    u8.reserve((to - from) * 2);
    cp_byte.clear();
    for (size_t i = from; i < to; ++i)
    {
        cp_byte.push_back((uint32_t)u8.size());
        const char32_t c = s[i];
        if (c < 0x80)
            u8 += (char)c;
        else if (c < 0x800)
        {
            u8 += (char)(0xC0 | (c >> 6));
            u8 += (char)(0x80 | (c & 0x3F));
        }
        else if (c < 0x10000)
        {
            u8 += (char)(0xE0 | (c >> 12));
            u8 += (char)(0x80 | ((c >> 6) & 0x3F));
            u8 += (char)(0x80 | (c & 0x3F));
        }
        else
        {
            u8 += (char)(0xF0 | (c >> 18));
            u8 += (char)(0x80 | ((c >> 12) & 0x3F));
            u8 += (char)(0x80 | ((c >> 6) & 0x3F));
            u8 += (char)(0x80 | (c & 0x3F));
        }
    }
    cp_byte.push_back((uint32_t)u8.size());
    return u8;
}

// The index (0-based, in the range) of the code point that starts at byte `b`, or the
// first one after it.
size_t cp_index_of_byte(const EditLine& e, uint32_t b)
{
    return (size_t)(std::lower_bound(e.cp_byte.begin(), e.cp_byte.end(), b) - e.cp_byte.begin());
}

// A cluster's code points, as indexes into the range: [lo, hi).
void cluster_cps(const EditLine& e, const Cluster& c, size_t& lo, size_t& hi)
{
    lo = cp_index_of_byte(e, c.byte_from);
    hi = cp_index_of_byte(e, c.byte_to);
    if (hi < lo)
        hi = lo;
}

// The x of a position inside a cluster, p in [lo, hi].
float x_in_cluster(const Cluster& c, size_t lo, size_t hi, size_t p)
{
    const float f = hi > lo ? (float)(p - lo) / (float)(hi - lo) : 0.0f;
    return c.rtl ? c.x1 - f * (c.x1 - c.x0) : c.x0 + f * (c.x1 - c.x0);
}

} // namespace

bool edit_complex(const Style& st, const std::u32string& s, size_t from, size_t to)
{
    if (!cx::enabled() || from >= to || to > s.size())
        return false;
    std::vector<uint32_t> unused;
    const std::string u8 = utf8_of_range(s, from, to, unused);
    return cx::needs_complex(u8.c_str(), u8.c_str() + u8.size(), st);
}

void edit_layout(EditLine& e, const Style& st, const std::u32string& s, size_t from, size_t to)
{
    e.from = from;
    e.u8   = utf8_of_range(s, from, to, e.cp_byte);
    e.lay  = Layout();
    Span one;
    one.from = 0;
    one.to   = e.u8.size();
    lay_out(e.lay, st, e.u8.c_str(), e.u8.c_str() + e.u8.size(), &one, 1, 0.0f, Wrap::None, 0, Elide::None);
    e.cx  = !e.lay.lines.empty() && e.lay.lines[0].cx;
    e.rtl = e.cx && e.lay.lines[0].rtl;
}

float edit_width(const EditLine& e)
{
    return e.lay.lines.empty() ? 0.0f : e.lay.lines[0].width;
}

namespace {

// The caret's x at `pos`. `of_byte`, when given, is the cluster each byte of
// the line's text is in (cluster_map()): what is otherwise a walk over the
// line's clusters for every position asked.
float caret_x(const EditLine& e, size_t pos, const std::vector<int>* of_byte)
{
    if (!e.cx || e.lay.lines.empty() || pos < e.from)
        return 0.0f;
    const Line& ln  = e.lay.lines[0];
    const size_t idx = pos - e.from;
    const size_t n   = e.cp_byte.size() - 1;
    if (idx >= n)
    {
        // The end of the text: the trailing edge of the last character, logically.
        const Cluster* last = nullptr;
        for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
            if (!last || e.lay.clusters[i].byte_to > last->byte_to)
                last = &e.lay.clusters[i];
        if (!last)
            return e.rtl ? ln.width : 0.0f;
        return last->rtl ? last->x0 : last->x1;
    }
    // The cluster a character is in.
    auto cluster_of = [&](uint32_t b) -> const Cluster* {
        if (of_byte)
        {
            const int i = b < of_byte->size() ? (*of_byte)[b] : -1;
            return i >= 0 ? &e.lay.clusters[(size_t)i] : nullptr;
        }
        for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
        {
            const Cluster& c = e.lay.clusters[i];
            if (b >= c.byte_from && b < c.byte_to)
                return &c;
        }
        return nullptr;
    };
    const Cluster* next = cluster_of(e.cp_byte[idx]);
    const Cluster* prev = idx > 0 ? cluster_of(e.cp_byte[idx - 1]) : nullptr;
    // Between two runs of different direction there are two places a caret could be.
    // Leaving a deeper run, it is where that run ends; entering one, where it starts.
    const Cluster* use = next;
    if (prev && (!next || (prev != next && prev->level > next->level)))
        use = prev;
    if (!use)
        return e.rtl ? ln.width : 0.0f;
    size_t lo, hi;
    cluster_cps(e, *use, lo, hi);
    return x_in_cluster(*use, lo, hi, idx);
}

// For each byte of the line's text, the first of its clusters (in the order
// the line holds them) that covers it, or -1: what caret_x()'s walk finds.
void cluster_map(const EditLine& e, std::vector<int>& of_byte)
{
    of_byte.assign(e.u8.size() + 1, -1);
    const Line& ln = e.lay.lines[0];
    for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
    {
        const Cluster& c = e.lay.clusters[i];
        for (uint32_t b = c.byte_from; b < c.byte_to && b < of_byte.size(); ++b)
            if (of_byte[b] < 0)
                of_byte[b] = (int)i;
    }
}

} // namespace

float edit_caret_x(const EditLine& e, size_t pos)
{
    return caret_x(e, pos, nullptr);
}

size_t edit_position_at(const EditLine& e, float x)
{
    if (!e.cx || e.lay.lines.empty())
        return e.from;
    // The nearest of the line's positions, each by the x the caret has there: two can
    // share one where the direction turns, and either will do. The clusters
    // looked up through a map made once: a walk over them for every position
    // was quadratic, ~50M steps a pointer move over a TextField holding a few
    // thousand characters of Arabic (review 2026-11-06).
    std::vector<int> of_byte;
    cluster_map(e, of_byte);
    size_t best = e.from;
    float  best_d = 1e30f;
    for (size_t p = e.from; p + 1 <= e.from + e.cp_byte.size(); ++p)
    {
        const float d = fabsf(caret_x(e, p, &of_byte) - x);
        if (d < best_d)
        {
            best_d = d;
            best   = p;
        }
    }
    return best;
}

void edit_selection(const EditLine& e, size_t a, size_t b, std::vector<std::pair<float, float>>& out)
{
    out.clear();
    if (!e.cx || e.lay.lines.empty() || b <= a || a >= e.from + e.cp_byte.size() - 1 + 1)
        return;
    const Line& ln = e.lay.lines[0];
    const size_t ra = a > e.from ? a - e.from : 0, rb = b > e.from ? b - e.from : 0;
    for (uint32_t i = ln.c_from; i < ln.c_to; ++i)
    {
        const Cluster& c = e.lay.clusters[i];
        if (c.byte_from == c.byte_to)
            continue;
        size_t lo, hi;
        cluster_cps(e, c, lo, hi);
        const size_t from = std::max(lo, ra), to = std::min(hi, rb);
        if (from >= to)
            continue;
        float x0 = x_in_cluster(c, lo, hi, from), x1 = x_in_cluster(c, lo, hi, to);
        if (x0 > x1)
            std::swap(x0, x1);
        out.emplace_back(x0, x1);
    }
    std::sort(out.begin(), out.end());
    std::vector<std::pair<float, float>> merged;
    for (const auto& r : out)
    {
        if (!merged.empty() && r.first <= merged.back().second + 0.5f)
            merged.back().second = std::max(merged.back().second, r.second);
        else
            merged.push_back(r);
    }
    out.swap(merged);
}

void edit_draw(DrawList* dl, const Style& st, const EditLine& e, Vec2 at, uint32_t col, size_t sel_a,
               size_t sel_b, uint32_t sel_col)
{
    Span spans[3];
    int  n = 0;
    const size_t cps = e.cp_byte.size() - 1;
    size_t ra = sel_a > e.from ? sel_a - e.from : 0, rb = sel_b > e.from ? sel_b - e.from : 0;
    ra = std::min(ra, cps);
    rb = std::min(rb, cps);
    if (rb > ra)
    {
        spans[n].from = 0;
        spans[n].to   = e.cp_byte[ra];
        ++n;
        spans[n].from    = e.cp_byte[ra];
        spans[n].to      = e.cp_byte[rb];
        spans[n].col     = sel_col;
        spans[n].has_col = true;
        ++n;
        spans[n].from = e.cp_byte[rb];
        spans[n].to   = e.u8.size();
        ++n;
    }
    else
    {
        spans[n].from = 0;
        spans[n].to   = e.u8.size();
        ++n;
    }
    draw(dl, st, e.lay, e.u8.c_str(), spans, n, at, col, 0, 0.0f);
}

namespace detail {

int utf8_next(const char* s, const char* end, char32_t* out) { return font::utf8_raw(s, end, out); }

Res resolve_at(const Style& st, const Span* spans, int n, size_t byte)
{
    const Resolved r = font::resolve(st, spans, n, byte);
    Res out;
    out.face  = r.face;
    out.px    = r.px;
    out.bold  = r.bold;
    out.slant = r.slant;
    return out;
}

uint32_t colour_at(const Span* spans, int n, size_t at, uint32_t base)
{
    const int i = span_at(spans, n, at, nullptr);
    return i >= 0 && spans[i].has_col ? spans[i].col : base;
}

Face* face_for_cp(Face* f, char32_t cp) { return glyph_face(f, cp); }

int glyph_of(Face* f, char32_t cp)
{
    return f ? stbtt_FindGlyphIndex(&f->info, (int)cp) : 0;
}

float unit_scale(Face* f, float px) { return f ? scale_for(f, px) : 0.0f; }

int units_per_em(Face* f)
{
    return f ? (int)(1.0f / stbtt_ScaleForMappingEmToPixels(&f->info, 1.0f) + 0.5f) : 0;
}

float glyph_advance_px(Face* f, int gid, float px)
{
    return f ? (float)advance_unscaled(f, gid) * scale_for(f, px) : 0.0f;
}

const uint8_t* file_bytes(Face* f, size_t* size, int* offset)
{
    if (size)
        *size = f ? f->size : 0;
    if (offset)
        *offset = f ? f->info.fontstart : 0;
    return f ? f->data : nullptr;
}

uint32_t face_id(Face* f) { return f ? f->id : 0; }

int glyph_outline(Face* f, int gid, std::vector<OutlinePt>& out)
{
    out.clear();
    if (!f || gid < 0)
        return 0;
#ifdef DIL_FONT_BAKED
    return 0;   // no outlines on a device that carries no font files
#else
    stbtt_vertex* v = nullptr;
    const int     n = stbtt_GetGlyphShape(&f->info, gid, &v);
    out.reserve((size_t)(n > 0 ? n : 0));
    for (int i = 0; i < n; ++i)
    {
        OutlinePt p;
        p.op  = v[i].type == STBTT_vmove ? 0 : v[i].type == STBTT_vline ? 1
              : v[i].type == STBTT_vcurve ? 2 : 3;
        p.x   = v[i].x;   p.y   = v[i].y;
        p.cx  = v[i].cx;  p.cy  = v[i].cy;
        // stb_truetype sets the second control point of a cubic only: a TrueType glyph's
        // other vertices hold whatever the allocation had there.
        p.cx1 = (float)(v[i].type == STBTT_vcubic ? v[i].cx1 : 0);
        p.cy1 = (float)(v[i].type == STBTT_vcubic ? v[i].cy1 : 0);
        out.push_back(p);
    }
    stbtt_FreeShape(&f->info, v);
    return (int)out.size();
#endif
}

float kern_px(Face* f, int g1, int g2, float px)
{
    return f && f->kern_src ? (float)kern_units(f, g1, g2) * scale_for(f, px) : 0.0f;
}

bool kerns_by_table(Face* f) { return f && f->kern_src == 2 && !f->gpos_pairs; }
size_t kern_pairs_held(Face* f) { return f ? f->pair_kern.size() : 0; }

float ascent_px(Face* f, float px) { return f ? (float)f->asc_u * scale_for(f, px) : 0.0f; }

void enable_sdf() { g_sdf = &make_sdf; }

void set_sys_raster(const SysRaster* r, Raster mode)
{
    const Raster now = r ? mode : Raster::Stb;
    if (r == g_sys && now == g_raster)
        return;
    g_sys    = r;
    g_raster = now;
    reset_atlas();   // every glyph drawn the other way
}

bool put_gid(DrawList* dl, Face* f, float px, int gid, int bold, bool slant, float x, float y,
             uint32_t col, bool*)
{
    if (!f || gid < 0)
        return false;
    const uint32_t    bucket = size_bucket(px);
#if defined(DIL_TEXT_EMOJI) && defined(DIL_TEXT_SHAPING)
    if (cx::colour::is_colour_face(f))
    {
        const Rasterised* cg = rasterise_colour(f, bucket, gid);
        if (!cg)
            return false;
        if (cg->kind == 1)
        {
            // As it is, the text's own alpha over it.
            Resolved r;
            r.face = f;
            r.px   = px;
            put_raster(dl, r, cg, x, y, (col & 0xFF000000u) | 0x00FFFFFFu);
            return true;
        }
    }
#endif
    const Rasterised* g = rasterise_gi(f, bucket, gid, bold, glyph_key(f, bucket, (char32_t)gid, bold),
                                       st().gglyphs);
    Resolved r;
    r.face  = f;
    r.px    = px;
    r.bold  = bold;
    r.slant = slant;
    put_raster(dl, r, g, x, y, col);
    return g && (g->blank || g->page >= 0);
}

} // namespace detail

} // namespace font
} // namespace dil

// UAX #14 (dil_linebreak.h): compiled here, so whatever links the font engine
// has it -- the plain path below and dil_textcx.cpp both ask it.
#include "dil/render/dil_linebreak.inc"
