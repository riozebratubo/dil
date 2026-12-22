// DIL's PNG decoder. See dil_png.h for what it reads and why it exists.
//
// The PNG container (RFC 2083). The deflate stream inside it is dil_inflate.cpp's,
// which dil/zip reads its archives with too.

#include "dil/runtime/dil_png.h"

#include "dil/runtime/dil_inflate.h"

#include <string.h>

namespace dil {
namespace {

// The most a decode may hold at once, as dil_jpeg.cpp's.
constexpr uint64_t kMaxDecodeBytes = (uint64_t)512 << 20;

//-----------------------------------------------------------------------------
// PNG
//-----------------------------------------------------------------------------

uint32_t be32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

int paeth(int a, int b, int c)
{
    const int p  = a + b - c;
    const int pa = p > a ? p - a : a - p;
    const int pb = p > b ? p - b : b - p;
    const int pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    return pb <= pc ? b : c;
}

// Undoes the per-scanline filter over `height` rows of `stride` bytes, each
// preceded by its filter byte, leaving the rows packed at the front of `base`.
// In place: row y goes to stride*y from (stride+1)*y+1, so each byte is
// written no later than it is read, and the row above -- which the filters
// read -- ends before it. `bpp` is the bytes a whole pixel takes, at least 1
// (a 1-bit pixel's filter looks one byte back, as the spec says).
bool unfilter(uint8_t* base, size_t stride, size_t height, size_t bpp)
{
    for (size_t y = 0; y < height; ++y)
    {
        const uint8_t  filter = base[(stride + 1) * y];
        const uint8_t* src    = base + (stride + 1) * y + 1;
        uint8_t*       row    = base + stride * y;
        const uint8_t* prev   = y ? base + stride * (y - 1) : nullptr;

        // One loop per filter rather than a switch per byte. On the first row
        // there is no row above: Up is None, and Paeth is Sub.
        switch (filter)
        {
        case 0:
            memmove(row, src, stride);
            break;
        case 1:
            for (size_t x = 0; x < stride; ++x)
                row[x] = (uint8_t)(src[x] + (x >= bpp ? row[x - bpp] : 0));
            break;
        case 2:
            if (!prev)
                memmove(row, src, stride);
            else
                for (size_t x = 0; x < stride; ++x)
                    row[x] = (uint8_t)(src[x] + prev[x]);
            break;
        case 3:
            for (size_t x = 0; x < stride; ++x)
            {
                const int a = x >= bpp ? row[x - bpp] : 0;
                const int b = prev ? prev[x] : 0;
                row[x] = (uint8_t)(src[x] + (a + b) / 2);
            }
            break;
        case 4:
            if (!prev)
            {
                for (size_t x = 0; x < stride; ++x)
                    row[x] = (uint8_t)(src[x] + (x >= bpp ? row[x - bpp] : 0));
                break;
            }
            for (size_t x = 0; x < bpp && x < stride; ++x)
                row[x] = (uint8_t)(src[x] + prev[x]);   // paeth(0, b, 0) is b
            for (size_t x = bpp; x < stride; ++x)
                row[x] = (uint8_t)(src[x] + paeth(row[x - bpp], prev[x], prev[x - bpp]));
            break;
        default:
            return false;
        }
    }
    return true;
}

// Adam7's seven passes: where each starts and how far apart its pixels are.
struct Pass
{
    int x0, y0, dx, dy;
};
const Pass kAdam7[7] = { { 0, 0, 8, 8 }, { 4, 0, 8, 8 }, { 0, 4, 4, 8 }, { 2, 0, 4, 4 },
                         { 0, 2, 2, 4 }, { 1, 0, 2, 2 }, { 0, 1, 1, 2 } };

// How a decoded row's samples become RGBA.
struct Format
{
    int     colour = 0, depth = 8, chans = 1;
    int     key[3] = { -1, -1, -1 };   // tRNS on grey or RGB: the transparent sample values
    uint8_t lut[256][4];               // palette: RGBA by index
    size_t  entries = 0;

    // Row bytes for `w` pixels.
    size_t row_bytes(size_t w) const { return (w * (size_t)(chans * depth) + 7) / 8; }

    // Sample `c` of pixel `x`, at the PNG's depth.
    unsigned sample(const uint8_t* row, size_t x, int c) const
    {
        switch (depth)
        {
        case 8: return row[x * (size_t)chans + (size_t)c];
        case 16:
        {
            const uint8_t* s = row + 2 * (x * (size_t)chans + (size_t)c);
            return ((unsigned)s[0] << 8) | s[1];
        }
        default:   // 1, 2 or 4 bits, one channel (grey or palette), first pixel in the high bits
        {
            const size_t bit = x * (size_t)depth;
            return (unsigned)(row[bit >> 3] >> (8 - depth - (int)(bit & 7))) & ((1u << depth) - 1);
        }
        }
    }

    // A sample as 8 bits: a short one scaled up to fill them, a 16-bit one
    // rounded to the nearest (round(v / 257)).
    uint8_t eight(unsigned v) const
    {
        if (depth == 8)
            return (uint8_t)v;
        if (depth == 16)
            return (uint8_t)((v * 255u + 32767u) / 65535u);
        return (uint8_t)(v * 255u / ((1u << depth) - 1));
    }

    // Pixel `x` of `row` into `q`; false for a palette index past the palette.
    bool pixel(const uint8_t* row, size_t x, uint8_t* q) const
    {
        switch (colour)
        {
        case 0:
        {
            const unsigned g = sample(row, x, 0);
            q[0] = q[1] = q[2] = eight(g);
            q[3] = (int)g == key[0] ? 0 : 255;
            return true;
        }
        case 2:
        {
            const unsigned r = sample(row, x, 0), g = sample(row, x, 1), b = sample(row, x, 2);
            q[0] = eight(r);
            q[1] = eight(g);
            q[2] = eight(b);
            q[3] = ((int)r == key[0] && (int)g == key[1] && (int)b == key[2]) ? 0 : 255;
            return true;
        }
        case 3:
        {
            const unsigned i = sample(row, x, 0);
            if (i >= entries)
                return false;
            memcpy(q, lut[i], 4);
            return true;
        }
        case 4:
            q[0] = q[1] = q[2] = eight(sample(row, x, 0));
            q[3] = eight(sample(row, x, 1));
            return true;
        default:   // 6
            q[0] = eight(sample(row, x, 0));
            q[1] = eight(sample(row, x, 1));
            q[2] = eight(sample(row, x, 2));
            q[3] = eight(sample(row, x, 3));
            return true;
        }
    }
};

} // namespace

bool decode_png(const uint8_t* data, size_t size, std::vector<uint8_t>& out,
                int& width, int& height, std::string& error)
{
    out.clear();
    width  = 0;
    height = 0;

    static const uint8_t kSignature[8] = { 137, 'P', 'N', 'G', '\r', '\n', 26, '\n' };
    if (size < 8 || memcmp(data, kSignature, 8) != 0)
    {
        error = "not a PNG";
        return false;
    }

    int  bit_depth = 0, colour = 0, interlace = 0;
    bool have_header = false;
    bool have_end    = false;

    std::vector<uint8_t> idat;
    std::vector<uint8_t> palette;      // RGB triples
    std::vector<uint8_t> palette_a;    // one alpha per palette entry

    size_t at = 8;
    while (at + 8 <= size)
    {
        const uint32_t len  = be32(data + at);
        const uint8_t* type = data + at + 4;
        const uint8_t* body = data + at + 8;
        // Subtracted rather than added: on a 32-bit size_t a length near 4 GB
        // would wrap the sum round to something small and pass.
        if (size - at < 12 || (uint64_t)len > (uint64_t)(size - at - 12))
        {
            error = "the file ends in the middle of a chunk";
            return false;
        }

        if (memcmp(type, "IHDR", 4) == 0)
        {
            if (len < 13)
            {
                error = "its header is too short";
                return false;
            }
            width       = (int)be32(body);
            height      = (int)be32(body + 4);
            bit_depth   = body[8];
            colour      = body[9];
            interlace   = body[12];
            have_header = true;

            if (width <= 0 || height <= 0 || width > 16384 || height > 16384)
            {
                error = "its size is not one an image can have";
                return false;
            }
            if (interlace != 0 && interlace != 1)
            {
                error = "its interlace method is not one PNG has";
                return false;
            }
            if (colour != 0 && colour != 2 && colour != 3 && colour != 4 && colour != 6)
            {
                error = "its colour type is not one PNG has";
                return false;
            }
            // What PNG allows: grey at 1, 2, 4, 8 or 16 bits, a palette at 1 to
            // 8, and the other three at 8 or 16.
            const bool depth_ok =
                colour == 0   ? (bit_depth == 1 || bit_depth == 2 || bit_depth == 4 || bit_depth == 8 || bit_depth == 16)
                : colour == 3 ? (bit_depth == 1 || bit_depth == 2 || bit_depth == 4 || bit_depth == 8)
                              : (bit_depth == 8 || bit_depth == 16);
            if (!depth_ok)
            {
                error = "it is " + std::to_string(bit_depth) + " bits per sample, which its colour type cannot be";
                return false;
            }
        }
        else if (memcmp(type, "PLTE", 4) == 0)
        {
            palette.assign(body, body + len);
        }
        else if (memcmp(type, "tRNS", 4) == 0)
        {
            palette_a.assign(body, body + len);
        }
        else if (memcmp(type, "IDAT", 4) == 0)
        {
            idat.insert(idat.end(), body, body + len);
        }
        else if (memcmp(type, "IEND", 4) == 0)
        {
            have_end = true;
            break;
        }

        at += 12 + (size_t)len;
    }

    if (!have_header)
    {
        error = "it has no header chunk";
        return false;
    }
    if (idat.empty())
    {
        error = "it has no image data";
        return false;
    }
    // IEND is mandatory, so its absence means the file was cut short -- worth
    // saying plainly, rather than decoding whatever happens to have arrived.
    if (!have_end)
    {
        error = "it stops before the end of the file";
        return false;
    }

    // zlib: two header bytes, then the deflate stream.
    if (idat.size() < 2)
    {
        error = "its image data is too short";
        return false;
    }

    Format f;
    f.colour = colour;
    f.depth  = bit_depth;
    f.chans  = colour == 0 ? 1 : colour == 2 ? 3 : colour == 3 ? 1 : colour == 4 ? 2 : 4;
    const size_t bpp = (size_t)((f.chans * f.depth + 7) / 8);   // the filters' "byte to the left"

    // What the rows come to is known from the header -- per pass when it is
    // interlaced, a pass with no pixels having no rows at all -- so the stream
    // is given that as room and as its ceiling: a PNG that inflates to more is
    // not one.
    struct Span
    {
        size_t w = 0, h = 0, at = 0;   // the pass's size, and where its rows start in `raw`
        Pass   p{ 0, 0, 1, 1 };
    };
    std::vector<Span> spans;
    size_t            exact = 0;
    for (int k = 0; k < (interlace ? 7 : 1); ++k)
    {
        Span sp;
        sp.p = interlace ? kAdam7[k] : Pass{ 0, 0, 1, 1 };
        sp.w = width > sp.p.x0 ? (size_t)(width - sp.p.x0 + sp.p.dx - 1) / (size_t)sp.p.dx : 0;
        sp.h = height > sp.p.y0 ? (size_t)(height - sp.p.y0 + sp.p.dy - 1) / (size_t)sp.p.dy : 0;
        if (!sp.w || !sp.h)
            continue;
        sp.at = exact;
        exact += (f.row_bytes(sp.w) + 1) * sp.h;
        spans.push_back(sp);
    }

    // What decoding it would hold at once -- the inflated rows, and the RGBA
    // made from them unless they are that already -- under the ceiling the
    // JPEG decoder keeps: a 2 MB file of zeros that names 16384 x 16384 at 16
    // bits inflates to 2 GB, and the RGBA is 1 GB more (bad_alloc, with no
    // exceptions, ends the app).
    {
        const uint64_t rgba = (uint64_t)width * (uint64_t)height * 4u;
        const bool     same = colour == 6 && bit_depth == 8 && !interlace;
        if ((uint64_t)exact + (same ? 0u : rgba) > kMaxDecodeBytes)
        {
            error = "it is too large to decode";
            return false;
        }
    }

    std::vector<uint8_t> raw;
    if (!inflate(idat.data() + 2, idat.size() - 2, raw, exact, exact) || raw.size() < exact)
    {
        error = "its image data is damaged";
        return false;
    }
    for (const Span& sp : spans)
        if (!unfilter(raw.data() + sp.at, f.row_bytes(sp.w), sp.h, bpp))
        {
            error = "its rows do not decode";
            return false;
        }

    const size_t pixels = (size_t)width * (size_t)height;

    // 8-bit RGBA, not interlaced: the rows are the answer already.
    if (colour == 6 && bit_depth == 8 && !interlace)
    {
        raw.resize(pixels * 4);
        out.swap(raw);
        return true;
    }

    // tRNS on a grey or an RGB picture is not a table but one colour that is
    // transparent: a 16-bit value per channel, compared with the samples at
    // the picture's own depth.
    if (colour == 0 && palette_a.size() >= 2)
        f.key[0] = (palette_a[0] << 8) | palette_a[1];
    else if (colour == 2 && palette_a.size() >= 6)
        for (int c = 0; c < 3; ++c)
            f.key[c] = (palette_a[2 * c] << 8) | palette_a[2 * c + 1];
    if (colour == 3)
    {
        f.entries = palette.size() / 3;
        for (size_t k = 0; k < 256; ++k)
        {
            f.lut[k][0] = k < f.entries ? palette[k * 3] : 0;
            f.lut[k][1] = k < f.entries ? palette[k * 3 + 1] : 0;
            f.lut[k][2] = k < f.entries ? palette[k * 3 + 2] : 0;
            f.lut[k][3] = k < palette_a.size() ? palette_a[k] : 255;   // 255 past what tRNS gives
        }
    }

    out.resize(pixels * 4);
    for (const Span& sp : spans)
    {
        const size_t stride = f.row_bytes(sp.w);
        for (size_t y = 0; y < sp.h; ++y)
        {
            const uint8_t* row = raw.data() + sp.at + stride * y;
            const size_t   oy  = (size_t)sp.p.y0 + y * (size_t)sp.p.dy;
            for (size_t x = 0; x < sp.w; ++x)
            {
                const size_t ox = (size_t)sp.p.x0 + x * (size_t)sp.p.dx;
                if (!f.pixel(row, x, &out[(oy * (size_t)width + ox) * 4]))
                {
                    error = "one of its pixels names a colour its palette does not have";
                    out.clear();
                    return false;
                }
            }
        }
    }
    return true;
}

} // namespace dil
