// DIL - a JPEG decoder. See dil_jpeg.h.
//
// The shape of it, in the order it runs:
//
//   markers     DQT quantisation tables, DHT Huffman tables, SOF0/1/2 the frame,
//               DRI the restart interval, SOS the scan, APP14 Adobe's colour
//               transform flag. Everything else is skipped by its length.
//   the scan    MCU by MCU: for each component, its sampling factors say how
//               many 8x8 blocks it contributes. Each block is a DC difference
//               and a run-length list of AC coefficients, Huffman coded, on a
//               bit reader that unstuffs the 0xFF 0x00 pairs.
//   each block  dequantised, inverse-transformed by the separable integer IDCT
//               below, and written into its component's plane.
//   the picture chroma upsampled to the luma's size, then YCbCr to RGB.
//
// A progressive file differs in one place: it sends the coefficients in several
// scans -- the DC terms first, then bands of AC terms, each refined a bit at a
// time -- so the blocks cannot be transformed as they are read. Each scan adds
// to a buffer of every coefficient of every block, and once the last one is in,
// the buffer is dequantised and transformed exactly as a baseline block is.
//
// The IDCT is the standard "islow" one: a 1-D pass down the columns and another
// across the rows, in fixed point with 13 fractional bits, rounded and clamped
// once at the end. Written out rather than looped so the constants are visible.
// A picture asked for at 1/2, 1/4 or 1/8 size gets the smaller transform of the
// same block instead: the N x N inverse DCT of its N x N lowest frequencies,
// which is the block low-passed and resampled at once, in integers, so every
// platform gets the same pixels.
//
// Compiled with -fno-exceptions: nothing here throws, and every failure is a
// false with a message.

#include "dil/runtime/dil_jpeg.h"
#include "dil/runtime/dil_jpeg_tables.h"

#include <algorithm>
#include <limits.h>
#include <string.h>

namespace dil {

namespace {

//-----------------------------------------------------------------------------
// Reading
//-----------------------------------------------------------------------------

struct Reader
{
    const uint8_t* p   = nullptr;
    const uint8_t* end = nullptr;
    bool           bad = false;

    bool has(size_t n) const { return (size_t)(end - p) >= n; }

    uint8_t u8()
    {
        if (p >= end) { bad = true; return 0; }
        return *p++;
    }
    uint16_t u16()
    {
        const uint8_t a = u8(), b = u8();
        return (uint16_t)((a << 8) | b);
    }
    void skip(size_t n)
    {
        if ((size_t)(end - p) < n) { bad = true; p = end; return; }
        p += n;
    }
};

//-----------------------------------------------------------------------------
// Huffman
//-----------------------------------------------------------------------------

constexpr int kFastBits = 9;

struct Huff
{
    int16_t  fast[1 << kFastBits];   // -1 = miss; a table may hold 256 codes
    uint8_t  values[256];
    uint8_t  size[257];
    uint16_t code[256];
    uint32_t maxcode[18];
    int      delta[17];              // value index = code - mincode + valptr
    bool     ready = false;

    bool build(const uint8_t counts[16])
    {
        int k = 0;
        for (int i = 0; i < 16; ++i)
            for (int j = 0; j < counts[i]; ++j)
            {
                if (k >= 256)
                    return false;
                size[k++] = (uint8_t)(i + 1);
            }
        size[k] = 0;
        const int total = k;

        uint32_t c = 0;
        int      j = 1;
        k = 0;
        for (;;)
        {
            while (size[k] == j)
            {
                if (c > 0xFFFFu)
                    return false;
                code[k++] = (uint16_t)c++;
            }
            // More codes of j bits than j bits can spell (counts[0] = 3: three
            // one-bit codes) is no prefix code. Let through, a code past 2^j
            // made the fast table below written past its end, into values[],
            // size[] and code[] (review 2026-11-03b) -- stb_image's test.
            if (c > (1u << j))
                return false;
            if (k >= total)
                break;
            // A code of j bits is followed by ones of j+1: shift and carry on.
            c <<= 1;
            ++j;
            if (j > 16)
                return false;
        }

        for (int16_t& f : fast)
            f = -1;
        c = 0;
        k = 0;
        for (int len = 1; len <= 16; ++len)
        {
            delta[len]   = k - (int)c;
            if (size[k] == len)
            {
                while (size[k] == len)
                {
                    // Every longer bit pattern starting with this code lands on
                    // it, which is what makes the fast table a plain lookup.
                    if (len <= kFastBits)
                    {
                        const uint32_t lo = (uint32_t)code[k] << (kFastBits - len);
                        for (uint32_t m = 0; m < (1u << (kFastBits - len)); ++m)
                            fast[lo + m] = (int16_t)k;
                    }
                    ++k;
                }
                c = (uint32_t)code[k - 1] + 1;
            }
            maxcode[len] = c;
            c <<= 1;
        }
        maxcode[17] = 0xFFFFFFFFu;
        ready = true;
        return true;
    }
};

// The bit reader over the entropy-coded segment: 0xFF 0x00 is a literal 0xFF,
// and any other 0xFF is a marker, which ends the data as far as this is
// concerned -- past it the reader feeds zeros, which the caller notices when it
// reaches the restart or the end.
struct Bits
{
    Reader*  r       = nullptr;
    uint32_t buf     = 0;
    int      count   = 0;
    bool     marker  = false;

    // Bytes the reader made up because the data ran out or a marker turned up.
    // A valid scan needs a few at the very end, where the encoder padded the
    // last byte; a truncated one needs them for every MCU it has left, which is
    // what tells the two apart. Counted from the last restart.
    int      padded = 0;

    void reset()
    {
        buf    = 0;
        count  = 0;
        marker = false;
        padded = 0;
    }

    void fill(int need)
    {
        while (count < need)
        {
            uint8_t b = 0;
            if (marker || r->p >= r->end)
                ++padded;
            else
            {
                b = *r->p++;
                if (b == 0xFF)
                {
                    const uint8_t next = (r->p < r->end) ? *r->p : 0xD9;
                    if (next == 0x00)
                    {
                        ++r->p;   // a stuffed zero: the 0xFF is data
                    }
                    else
                    {
                        marker = true;
                        --r->p;   // leave the 0xFF for the caller to read
                        b = 0;
                    }
                }
            }
            buf = (buf << 8) | b;
            count += 8;
        }
    }

    uint32_t peek(int n)
    {
        fill(n);
        return (buf >> (count - n)) & ((1u << n) - 1u);
    }
    void drop(int n) { count -= n; }

    uint32_t get(int n)
    {
        if (n == 0)
            return 0;
        const uint32_t v = peek(n);
        drop(n);
        return v;
    }
};

// A Huffman symbol.
int decode_huff(Bits& b, const Huff& h, bool& bad)
{
    const uint32_t look = b.peek(kFastBits);
    const int16_t  hit  = h.fast[look];
    if (hit >= 0)
    {
        b.drop(h.size[hit]);
        return h.values[hit];
    }

    // Longer than the fast table: walk the lengths.
    uint32_t c = b.peek(16);
    int      len = kFastBits + 1;
    while (len <= 16)
    {
        if ((c >> (16 - len)) < h.maxcode[len])
            break;
        ++len;
    }
    if (len > 16)
    {
        bad = true;
        b.drop(16);
        return 0;
    }
    b.drop(len);
    const int k = (int)((c >> (16 - len)) + (uint32_t)h.delta[len]);
    if (k < 0 || k > 255)
    {
        bad = true;
        return 0;
    }
    return h.values[k];
}

// The signed value a coefficient's `n` extra bits stand for.
inline int extend(uint32_t v, int n)
{
    if (n == 0)
        return 0;
    const int32_t s = 1 << (n - 1);
    return (int32_t)v < s ? (int32_t)v - (1 << n) + 1 : (int32_t)v;
}

// The DC predictor plus the next difference; false when that leaves an int.
// A valid stream keeps it inside 16 bits (11 for 8-bit samples); a crafted
// one -- every difference the largest there is, no restart to zero it -- ran
// it past an int after some 65,000 blocks, which is undefined, as its product
// with a 16-bit quantiser or a shift was long before that (those are worked
// in 64 bits below). Refused there, as libjpeg-turbo refuses it
// (JERR_BAD_DCT_COEF); what decoded before decodes to the same pixels.
inline bool add_dc(int& pred, int diff)
{
    if ((diff > 0 && pred > INT_MAX - diff) || (diff < 0 && pred < INT_MIN - diff))
        return false;
    pred += diff;
    return true;
}

const uint8_t kZigZag[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63,
};

//-----------------------------------------------------------------------------
// The inverse transform
//-----------------------------------------------------------------------------

inline uint8_t clamp_byte(int v)
{
    if ((unsigned)v <= 255u)
        return (uint8_t)v;
    return v < 0 ? 0 : 255;
}

// The constants of the "islow" IDCT, scaled by 4096.
#define JF(x) ((int)((x) * 4096 + 0.5))

// On ints for every block a real encoder writes, and on 64 bits for the ones a
// corrupt file can hand over, whose coefficients would overflow an int in the
// second pass -- undefined behaviour rather than merely a wrong picture.
template <typename T>
inline void idct_1d(T s0, T s1, T s2, T s3, T s4, T s5, T s6, T s7,
                    T& x0, T& x1, T& x2, T& x3,
                    T& t0, T& t1, T& t2, T& t3)
{
    T p1, p2, p3, p4, p5;

    // The even part.
    p2 = s2;
    p3 = s6;
    p1 = (p2 + p3) * JF(0.5411961f);
    t2 = p1 + p3 * JF(-1.847759065f);
    t3 = p1 + p2 * JF(0.765366865f);
    p2 = s0;
    p3 = s4;
    t0 = (p2 + p3) * 4096;
    t1 = (p2 - p3) * 4096;
    x0 = t0 + t3;
    x3 = t0 - t3;
    x1 = t1 + t2;
    x2 = t1 - t2;

    // The odd part.
    t0 = s7;
    t1 = s5;
    t2 = s3;
    t3 = s1;
    p3 = t0 + t2;
    p4 = t1 + t3;
    p1 = t0 + t3;
    p2 = t1 + t2;
    p5 = (p3 + p4) * JF(1.175875602f);
    t0 = t0 * JF(0.298631336f);
    t1 = t1 * JF(2.053119869f);
    t2 = t2 * JF(3.072711026f);
    t3 = t3 * JF(1.501321110f);
    p1 = p5 + p1 * JF(-0.899976223f);
    p2 = p5 + p2 * JF(-2.562915447f);
    p3 = p3 * JF(-1.961570560f);
    p4 = p4 * JF(-0.390180644f);
    t3 += p1 + p4;
    t2 += p2 + p3;
    t1 += p2 + p4;
    t0 += p1 + p3;
}

// One 8x8 block, dequantised coefficients in, eight-bit samples out.
void idct_block(uint8_t* out, int out_stride, const short data[64])
{
    int val[64];

    // Down the columns.
    for (int i = 0; i < 8; ++i)
    {
        const short* d = data + i;
        if (d[8] == 0 && d[16] == 0 && d[24] == 0 && d[32] == 0 && d[40] == 0 &&
            d[48] == 0 && d[56] == 0)
        {
            // Only the DC: every row of this column is the same.
            const int dc = d[0] * 4;
            for (int j = 0; j < 8; ++j)
                val[i + j * 8] = dc;
            continue;
        }

        int x0, x1, x2, x3, t0, t1, t2, t3;
        idct_1d<int>(d[0], d[8], d[16], d[24], d[32], d[40], d[48], d[56],
                     x0, x1, x2, x3, t0, t1, t2, t3);

        // Rounded so that the row pass has 17 bits of headroom.
        x0 += 512; x1 += 512; x2 += 512; x3 += 512;
        val[i +  0] = (x0 + t3) >> 10;
        val[i + 56] = (x0 - t3) >> 10;
        val[i +  8] = (x1 + t2) >> 10;
        val[i + 48] = (x1 - t2) >> 10;
        val[i + 16] = (x2 + t1) >> 10;
        val[i + 40] = (x2 - t1) >> 10;
        val[i + 24] = (x3 + t0) >> 10;
        val[i + 32] = (x3 - t0) >> 10;
    }

    // Past this the row pass could overflow an int: nothing an encoder makes,
    // only a damaged file, which then takes the 64-bit pass.
    bool wide = false;
    for (int k = 0; k < 64 && !wide; ++k)
        wide = val[k] > (1 << 15) || val[k] < -(1 << 15);
    if (wide)
    {
        for (int i = 0; i < 8; ++i)
        {
            const int* v = val + i * 8;
            int64_t x0, x1, x2, x3, t0, t1, t2, t3;
            idct_1d<int64_t>(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7],
                             x0, x1, x2, x3, t0, t1, t2, t3);
            const int64_t bias = 65536 + ((int64_t)128 << 17);
            x0 += bias; x1 += bias; x2 += bias; x3 += bias;
            auto put = [](int64_t v64) -> uint8_t {
                const int64_t r = v64 >> 17;
                return (uint8_t)(r < 0 ? 0 : (r > 255 ? 255 : r));
            };
            uint8_t* o = out + i * out_stride;
            o[0] = put(x0 + t3); o[7] = put(x0 - t3);
            o[1] = put(x1 + t2); o[6] = put(x1 - t2);
            o[2] = put(x2 + t1); o[5] = put(x2 - t1);
            o[3] = put(x3 + t0); o[4] = put(x3 - t0);
        }
        return;
    }

    // Across the rows, and out as bytes with the level shift put back.
    for (int i = 0; i < 8; ++i)
    {
        const int* v = val + i * 8;
        int x0, x1, x2, x3, t0, t1, t2, t3;
        idct_1d<int>(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7],
                     x0, x1, x2, x3, t0, t1, t2, t3);

        x0 += 65536 + (128 << 17);
        x1 += 65536 + (128 << 17);
        x2 += 65536 + (128 << 17);
        x3 += 65536 + (128 << 17);

        uint8_t* o = out + i * out_stride;
        o[0] = clamp_byte((x0 + t3) >> 17);
        o[7] = clamp_byte((x0 - t3) >> 17);
        o[1] = clamp_byte((x1 + t2) >> 17);
        o[6] = clamp_byte((x1 - t2) >> 17);
        o[2] = clamp_byte((x2 + t1) >> 17);
        o[5] = clamp_byte((x2 - t1) >> 17);
        o[3] = clamp_byte((x3 + t0) >> 17);
        o[4] = clamp_byte((x3 - t0) >> 17);
    }
}

#undef JF

// A block at 1/2, 1/4 or 1/8 size, transformed straight from its coefficients:
// each sample is the average of the 2 x 2, 4 x 4 or 8 x 8 samples of the full
// inverse transform that it stands for -- a box filter, which is what a shrunk
// picture should be, and what libjpeg's reduced transforms (jidctred.c) come to
// as well. Cutting the block down to its lowest N x N frequencies instead is a
// sharper low-pass, and rings at every edge of a diagram or of text.
//
// The average of s adjacent samples of an 8-point inverse transform is, for each
// frequency k, a fixed multiple of it; folded into one table per size it is a
// plain N x 8 matrix (N = 8 / s). Row m, column k is alpha(k) / 2 times the mean
// of cos((2n + 1) k pi / 16) over the s samples n of group m, in fixed point with
// 15 fractional bits. Computed with Python's math module, to nine places.
constexpr int Q15(double v)
{
    return (int)(v * 32768.0 + (v < 0 ? -0.5 : 0.5));
}

const int kBox4[4][8] = {   // 1/2: pairs of samples
    { Q15( 0.353553391), Q15( 0.453063723), Q15( 0.326640741), Q15( 0.159094823), Q15( 0.0), Q15(-0.106303762), Q15(-0.135299025), Q15(-0.090119978) },
    { Q15( 0.353553391), Q15( 0.187665139), Q15(-0.326640741), Q15(-0.384088878), Q15( 0.0), Q15( 0.256639984), Q15( 0.135299025), Q15(-0.037328917) },
    { Q15( 0.353553391), Q15(-0.187665139), Q15(-0.326640741), Q15( 0.384088878), Q15( 0.0), Q15(-0.256639984), Q15( 0.135299025), Q15( 0.037328917) },
    { Q15( 0.353553391), Q15(-0.453063723), Q15( 0.326640741), Q15(-0.159094823), Q15( 0.0), Q15( 0.106303762), Q15(-0.135299025), Q15( 0.090119978) },
};
const int kBox2[2][8] = {   // 1/4: groups of four
    { Q15( 0.353553391), Q15( 0.320364431), Q15( 0.0), Q15(-0.112497028), Q15( 0.0), Q15( 0.075168111), Q15( 0.0), Q15(-0.063724447) },
    { Q15( 0.353553391), Q15(-0.320364431), Q15( 0.0), Q15( 0.112497028), Q15( 0.0), Q15(-0.075168111), Q15( 0.0), Q15( 0.063724447) },
};
// 1/8 is the mean of the whole block: DC / 8, and every other frequency sums to nothing.

// One block at 1/2, 1/4 or 1/8 size (`shift` is 1, 2 or 3), dequantised
// coefficients in, samples out. Accumulated in 64 bits: a corrupt file can hand
// it coefficients as large as a short goes, and it must come out as a wrong
// picture rather than as undefined behaviour.
void idct_block_scaled(uint8_t* out, int out_stride, const short data[64], int shift)
{
    if (shift == 3)
    {
        const int r = ((data[0] + 4) >> 3) + 128;
        out[0] = (uint8_t)(r < 0 ? 0 : (r > 255 ? 255 : r));
        return;
    }

    const int n = 8 >> shift;

    // How much of the block is not zero: a photograph's blocks are mostly
    // empty past the first few frequencies, and this is where that pays.
    int rows = 0, cols = 0;
    for (int v = 0; v < 8; ++v)
        for (int u = 0; u < 8; ++u)
            if (data[v * 8 + u])
            {
                if (v >= rows) rows = v + 1;
                if (u >= cols) cols = u + 1;
            }

    const int (*t)[8] = shift == 1 ? kBox4 : kBox2;

    // Across the rows that have anything in them: tmp[v][x] is row v's
    // frequencies folded into N samples.
    int64_t tmp[8][4];
    for (int v = 0; v < rows; ++v)
        for (int x = 0; x < n; ++x)
        {
            int64_t s = 0;
            for (int u = 0; u < cols; ++u)
                s += (int64_t)t[x][u] * data[v * 8 + u];
            tmp[v][x] = s;
        }

    // Down the columns. The two passes carry 2^30 between them.
    const int64_t half = (int64_t)1 << 29;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
        {
            int64_t s = 0;
            for (int v = 0; v < rows; ++v)
                s += (int64_t)t[y][v] * tmp[v][x];
            s = ((s + half) >> 30) + 128;
            out[y * out_stride + x] = (uint8_t)(s < 0 ? 0 : (s > 255 ? 255 : s));
        }
}

//-----------------------------------------------------------------------------
// The frame
//-----------------------------------------------------------------------------

struct Component
{
    int id = 0;
    int h = 1, v = 1;          // sampling factors
    int quant = 0;
    int dc_table = 0, ac_table = 0;
    int dc_pred = 0;

    // How this component's blocks are shrunk. Luma is shrunk by the frame's
    // `shift`; a subsampled component is shrunk by less, by the `up` that brings
    // its samples back to the luma's density, so that a 4:2:0 picture read at
    // 1/8 has one chroma sample per luma sample rather than one per four of
    // them, which the eye would notice at the edges of every coloured shape.
    int shift = 0;
    int up    = 1;

    int w_blocks = 0, h_blocks = 0;   // in 8x8 blocks, padded to whole MCUs
    std::vector<uint8_t> plane;       // w_blocks*n by h_blocks*n, n = 8 >> shift
    int stride = 0;

    // A progressive frame's coefficients, 64 a block in natural order, until
    // the last scan is in.
    std::vector<short> coef;
};

struct Decoder
{
    Reader r;
    Bits   bits;
    std::string* error = nullptr;

    uint16_t quant[4][64]{};
    Huff     dc[4], ac[4];

    int width = 0, height = 0;
    int comp_count = 0;
    Component comp[4];
    int hmax = 1, vmax = 1;
    int mcu_w = 8, mcu_h = 8;
    int mcus_x = 0, mcus_y = 0;
    int restart_interval = 0;
    int adobe_transform = -1;
    bool jfif = false;          // an APP0 JFIF marker: YCbCr, whatever the components are called
    bool progressive = false;

    // How far the picture is shrunk while it is transformed: 0 for whole, and
    // 1, 2 and 3 for blocks of 4, 2 and 1 samples a side. Decided by the frame
    // header's size against what was asked for, before any plane is made.
    int shift = 0;
    int max_w = 0, max_h = 0;

    // A progressive scan's run of blocks that are all zero from here on.
    int eobrun = 0;

    bool fail(const char* what)
    {
        if (error && error->empty())
            *error = what;
        return false;
    }
};

// The most one decode may hold at once -- planes, coefficients and the
// picture -- which a 60-megapixel photograph decoded whole stays inside.
constexpr size_t kMaxDecodeBytes = (size_t)512 << 20;

bool read_dqt(Decoder& d, int len)
{
    while (len > 0)
    {
        const uint8_t pq_tq = d.r.u8();
        --len;
        const int prec = pq_tq >> 4;
        const int id   = pq_tq & 15;
        if (id > 3)
            return d.fail("a quantisation table with an id past 3");
        for (int i = 0; i < 64; ++i)
        {
            const uint16_t v = prec ? d.r.u16() : d.r.u8();
            d.quant[id][kZigZag[i]] = v;
        }
        len -= prec ? 128 : 64;
    }
    return !d.r.bad;
}

// The tables of the standard's Annex K, for a scan that comes with none: a
// webcam's Motion JPEG frame leaves them out (libjpeg's std_huff_tables do the same).
void standard_tables(Decoder& d)
{
    using namespace jpeg_tables;
    auto set = [](Huff& h, const uint8_t bits[16], const uint8_t* vals, int n) {
        if (h.build(bits))
            for (int i = 0; i < n; ++i)
                h.values[i] = vals[i];
    };
    set(d.dc[0], kDcLumaBits, kDcLumaVals, 12);
    set(d.dc[1], kDcChromaBits, kDcChromaVals, 12);
    set(d.ac[0], kAcLumaBits, kAcLumaVals, 162);
    set(d.ac[1], kAcChromaBits, kAcChromaVals, 162);
}

bool any_table(const Decoder& d)
{
    for (int i = 0; i < 4; ++i)
        if (d.dc[i].ready || d.ac[i].ready)
            return true;
    return false;
}

bool read_dht(Decoder& d, int len)
{
    while (len > 0)
    {
        const uint8_t tc_th = d.r.u8();
        --len;
        const int cls = tc_th >> 4;
        const int id  = tc_th & 15;
        if (cls > 1 || id > 3)
            return d.fail("a Huffman table with an id past 3");

        uint8_t counts[16];
        int total = 0;
        for (int i = 0; i < 16; ++i)
        {
            counts[i] = d.r.u8();
            total += counts[i];
        }
        len -= 16;
        if (total > 256)
            return d.fail("a Huffman table with more than 256 codes");

        Huff& h = cls ? d.ac[id] : d.dc[id];
        if (!h.build(counts))
            return d.fail("a Huffman table that does not describe a code");
        for (int i = 0; i < total; ++i)
            h.values[i] = d.r.u8();
        len -= total;
    }
    return !d.r.bad;
}

bool read_sof(Decoder& d, int len)
{
    if (len < 6)
        return d.fail("a truncated frame header");
    const uint8_t prec = d.r.u8();
    if (prec != 8)
        return d.fail("a JPEG that is not eight bits a sample");
    d.height = d.r.u16();
    d.width  = d.r.u16();
    d.comp_count = d.r.u8();
    if (d.width <= 0 || d.height <= 0)
        return d.fail("a JPEG with no size");
    // One (grey), three (YCbCr/RGB) or four (CMYK/YCCK). Two names no colour
    // space -- libjpeg refuses it too -- and the conversion below would read
    // the third component's line, which two never fill.
    if (d.comp_count < 1 || d.comp_count > 4 || d.comp_count == 2)
        return d.fail("a JPEG with an unusual number of components");
    if (len < 6 + d.comp_count * 3)
        return d.fail("a truncated frame header");

    for (int i = 0; i < d.comp_count; ++i)
    {
        Component& c = d.comp[i];
        c.id = d.r.u8();
        const uint8_t hv = d.r.u8();
        c.h = hv >> 4;
        c.v = hv & 15;
        c.quant = d.r.u8();
        if (c.h < 1 || c.h > 4 || c.v < 1 || c.v > 4 || c.quant > 3)
            return d.fail("a component with sampling factors DIL does not handle");
        if (c.h > d.hmax) d.hmax = c.h;
        if (c.v > d.vmax) d.vmax = c.v;
    }

    d.mcu_w  = d.hmax * 8;
    d.mcu_h  = d.vmax * 8;
    d.mcus_x = (d.width  + d.mcu_w - 1) / d.mcu_w;
    d.mcus_y = (d.height + d.mcu_h - 1) / d.mcu_h;

    // How much to shrink by, in whole halvings, so that a big photo is not
    // decoded at full size only to be thrown away. A size of 0 on an axis asks
    // nothing of that axis.
    d.shift = 0;
    if (d.max_w > 0 || d.max_h > 0)
        while (d.shift < 3 &&
               (d.max_w <= 0 || (d.width  >> (d.shift + 1)) >= d.max_w) &&
               (d.max_h <= 0 || (d.height >> (d.shift + 1)) >= d.max_h))
            ++d.shift;

    // What the header's size will cost, before any of it is allocated: a
    // few-byte file may claim 65535 x 65535, and with -fno-exceptions a failed
    // allocation is the end of the app, not an error. Every plane, the
    // coefficients a progressive file holds and the RGBA that comes out,
    // together, against one ceiling.
    {
        const size_t step  = (size_t)1 << d.shift;
        const size_t out_w = ((size_t)d.width + step - 1) >> d.shift;
        const size_t out_h = ((size_t)d.height + step - 1) >> d.shift;
        uint64_t     total  = (uint64_t)out_w * out_h * 4;   // 64-bit: a 32-bit size_t wraps
        uint64_t     blocks = 0;
        for (int i = 0; i < d.comp_count; ++i)
        {
            const Component& c  = d.comp[i];
            const uint64_t   nb = (uint64_t)d.mcus_x * c.h * (uint64_t)d.mcus_y * c.v;
            blocks += nb;
            total  += nb * 64 >> (2 * d.shift);          // the plane, near enough
            if (d.progressive)
                total += nb * 64 * sizeof(short);         // every coefficient
        }
        if (total > kMaxDecodeBytes)
            return d.fail("a JPEG too large to decode");

        // A baseline block is at least two bits -- a one-bit DC code with no
        // extra bits and a one-bit end of block -- so the data that is left
        // bounds how many there can be. (A progressive one is not bounded
        // like this: an end-of-band run covers thousands of blocks at once.)
        const size_t left = (size_t)(d.r.end - d.r.p);
        if (!d.progressive && blocks / 4 > (uint64_t)left)
            return d.fail("a JPEG whose picture is larger than its data could hold");
    }

    for (int i = 0; i < d.comp_count; ++i)
    {
        Component& c = d.comp[i];

        // A block of this component covers `hmax / h` by `vmax / v` luma blocks,
        // so shrunk to the luma's size it holds that many times more samples,
        // if both axes are subsampled by the same whole factor -- the transforms
        // are square. 4:2:0 is; 4:2:2 and 4:1:1 are not, and are interpolated.
        // Never past a whole block: at 1/1 nothing is left to gain.
        c.up = 1;
        while ((8 >> d.shift) * c.up * 2 <= 8 &&
               d.hmax % (c.h * c.up * 2) == 0 && d.vmax % (c.v * c.up * 2) == 0)
            c.up *= 2;
        c.shift = d.shift;
        for (int u = c.up; u > 1; u >>= 1)
            --c.shift;

        const int px = 8 >> c.shift;   // samples a block side comes to
        c.w_blocks = d.mcus_x * c.h;
        c.h_blocks = d.mcus_y * c.v;
        c.stride   = c.w_blocks * px;
        const size_t n = (size_t)c.stride * (size_t)(c.h_blocks * px);
        if (n == 0 || n > (size_t)1 << 30)
            return d.fail("a JPEG too large to decode");
        c.plane.assign(n, 0);

        if (d.progressive)
        {
            // Every coefficient of the picture, held until its last scan is in,
            // whatever size it is going to be shrunk to: a refinement scan has
            // to see the coefficients it refines, and any of the 64 may be one.
            const size_t nc = (size_t)c.w_blocks * (size_t)c.h_blocks * 64;
            if (nc > (size_t)1 << 28)
                return d.fail("a progressive JPEG too large to decode");
            c.coef.assign(nc, 0);
        }
    }
    return !d.r.bad;
}

bool decode_block(Decoder& d, Component& c, short out[64])
{
    memset(out, 0, 64 * sizeof(short));
    bool bad = false;

    const Huff& hdc = d.dc[c.dc_table];
    const Huff& hac = d.ac[c.ac_table];
    if (!hdc.ready || !hac.ready)
        return d.fail("a scan using a Huffman table that was never given");

    const int t = decode_huff(d.bits, hdc, bad);
    if (bad || t > 15)
        return d.fail("a broken DC code");
    if (!add_dc(c.dc_pred, extend(d.bits.get(t), t)))
        return d.fail("a DC coefficient out of range");
    out[0] = (short)((int64_t)c.dc_pred * (int64_t)d.quant[c.quant][0]);

    int k = 1;
    do
    {
        const int rs = decode_huff(d.bits, hac, bad);
        if (bad)
            return d.fail("a broken AC code");
        const int s = rs & 15;
        const int run = rs >> 4;
        if (s == 0)
        {
            if (run != 15)
                break;      // end of block
            k += 16;        // sixteen zeros
            continue;
        }
        k += run;
        if (k > 63)
            return d.fail("an AC coefficient past the end of a block");
        const int z = kZigZag[k];
        out[z] = (short)(extend(d.bits.get(s), s) * (int)d.quant[c.quant][z]);
        ++k;
    } while (k < 64);

    return true;
}

// One block's samples into its component's plane, whole or shrunk.
void put_block(Component& c, int bx, int by, const short block[64])
{
    const int px = 8 >> c.shift;
    uint8_t*  o  = &c.plane[(size_t)(by * px) * c.stride + (size_t)bx * px];
    if (c.shift == 0)
        idct_block(o, c.stride, block);
    else
        idct_block_scaled(o, c.stride, block, c.shift);
}

//-----------------------------------------------------------------------------
// Progressive scans
//-----------------------------------------------------------------------------
//
// Each of these reads one block of one scan into the coefficient buffer, in the
// terms of the standard: `al` is the bit position the scan's values are for, so
// a first pass writes a value shifted up by it and a refinement adds the bit at
// it; `ss` and `se` are the band of zig-zag positions the scan covers.

bool decode_dc_first(Decoder& d, Component& c, short* blk, int al)
{
    const Huff& hdc = d.dc[c.dc_table];
    if (!hdc.ready)
        return d.fail("a scan using a Huffman table that was never given");
    bool      bad = false;
    const int t   = decode_huff(d.bits, hdc, bad);
    if (bad || t > 15)
        return d.fail("a broken DC code");
    if (!add_dc(c.dc_pred, extend(d.bits.get(t), t)))
        return d.fail("a DC coefficient out of range");
    blk[0] = (short)((int64_t)c.dc_pred * ((int64_t)1 << al));
    return true;
}

bool decode_ac_first(Decoder& d, Component& c, short* blk, int ss, int se, int al)
{
    // Inside a run of blocks that have nothing more to say in this band.
    if (d.eobrun > 0)
    {
        --d.eobrun;
        return true;
    }
    const Huff& hac = d.ac[c.ac_table];
    if (!hac.ready)
        return d.fail("a scan using a Huffman table that was never given");

    bool bad = false;
    for (int k = ss; k <= se; ++k)
    {
        const int rs = decode_huff(d.bits, hac, bad);
        if (bad)
            return d.fail("a broken AC code");
        const int s = rs & 15;
        const int r = rs >> 4;
        if (s == 0)
        {
            if (r < 15)
            {
                // End of band, for this block and the 2^r - 1 (plus r more
                // bits' worth) after it.
                d.eobrun = (1 << r) - 1;
                if (r)
                    d.eobrun += (int)d.bits.get(r);
                break;
            }
            k += 15;   // sixteen zeros, the loop's own step being the last
            continue;
        }
        k += r;
        if (k > 63)
            return d.fail("an AC coefficient past the end of a block");
        blk[kZigZag[k]] = (short)(extend(d.bits.get(s), s) * (1 << al));
    }
    return true;
}

// The correction bit for a coefficient a refinement scan meets that is already
// nonzero: one more bit of its magnitude, in the direction of its sign.
inline void refine_one(Bits& b, short& coef, int p1, int m1)
{
    if (b.get(1) && (coef & p1) == 0)
        coef = (short)(coef >= 0 ? coef + p1 : coef + m1);
}

bool decode_ac_refine(Decoder& d, Component& c, short* blk, int ss, int se, int al)
{
    Bits&     b  = d.bits;
    const int p1 = 1 << al;
    const int m1 = -(1 << al);
    int       k  = ss;

    if (d.eobrun == 0)
    {
        const Huff& hac = d.ac[c.ac_table];
        if (!hac.ready)
            return d.fail("a scan using a Huffman table that was never given");

        bool bad = false;
        for (; k <= se; ++k)
        {
            const int rs = decode_huff(b, hac, bad);
            if (bad)
                return d.fail("a broken AC code");
            int r = rs >> 4;
            int s = rs & 15;
            if (s)
            {
                if (s != 1)
                    return d.fail("a refinement scan that adds more than one bit");
                s = b.get(1) ? p1 : m1;
            }
            else if (r != 15)
            {
                d.eobrun = 1 << r;
                if (r)
                    d.eobrun += (int)b.get(r);
                break;   // the rest of the band is corrections only
            }

            // On to the coefficient this code is for: past the ones that are
            // already nonzero, each of which has a correction bit here, and
            // past `r` that are still zero.
            do
            {
                short& cf = blk[kZigZag[k]];
                if (cf != 0)
                    refine_one(b, cf, p1, m1);
                else if (--r < 0)
                    break;
                ++k;
            } while (k <= se);

            if (s && k <= se)
                blk[kZigZag[k]] = (short)s;
        }
    }

    if (d.eobrun > 0)
    {
        for (; k <= se; ++k)
        {
            short& cf = blk[kZigZag[k]];
            if (cf != 0)
                refine_one(b, cf, p1, m1);
        }
        --d.eobrun;
    }
    return true;
}

// The last scan is in: every block is dequantised and transformed as a baseline
// block is, and the coefficients let go.
void finish_progressive(Decoder& d)
{
    short block[64];
    memset(block, 0, sizeof block);

    for (int i = 0; i < d.comp_count; ++i)
    {
        Component&      c = d.comp[i];
        const uint16_t* q = d.quant[c.quant];
        for (int by = 0; by < c.h_blocks; ++by)
            for (int bx = 0; bx < c.w_blocks; ++bx)
            {
                const short* src = &c.coef[((size_t)by * c.w_blocks + bx) * 64];
                for (int k = 0; k < 64; ++k)
                    block[k] = (short)(src[k] * (int)q[k]);
                put_block(c, bx, by, block);
            }
        std::vector<short>().swap(c.coef);
    }
}

//-----------------------------------------------------------------------------
// Scans
//-----------------------------------------------------------------------------

bool read_scan(Decoder& d, int len)
{
    if (len < 1)
        return d.fail("a truncated scan header");
    const int n = d.r.u8();
    if (n < 1 || n > d.comp_count)
        return d.fail("a scan naming an unusual number of components");

    Component* in_scan[4] = { nullptr, nullptr, nullptr, nullptr };
    for (int i = 0; i < n; ++i)
    {
        const uint8_t id = d.r.u8();
        const uint8_t tt = d.r.u8();
        Component* found = nullptr;
        for (int j = 0; j < d.comp_count; ++j)
            if (d.comp[j].id == id)
                found = &d.comp[j];
        if (!found)
            return d.fail("a scan naming a component the frame does not have");
        found->dc_table = tt >> 4;
        found->ac_table = tt & 15;
        if (found->dc_table > 3 || found->ac_table > 3)
            return d.fail("a scan naming a Huffman table past 3");
        in_scan[i] = found;
    }
    // Spectral selection and successive approximation: what a progressive scan
    // is made of, and nothing a baseline one has to say.
    const int ss  = d.r.u8();
    const int se  = d.r.u8();
    const int ahl = d.r.u8();
    const int ah  = ahl >> 4;
    const int al  = ahl & 15;
    if (d.r.bad)
        return d.fail("a truncated scan header");
    if (d.progressive)
    {
        // A DC scan may cover several components; an AC scan exactly one, so
        // that its band is a run through one component's blocks.
        if (ss == 0 ? se != 0 : (se < ss || se > 63 || n != 1))
            return d.fail("a progressive scan covering a band of coefficients DIL does not handle");
        if (al > 13 || ah > 13)
            return d.fail("a progressive scan refining past the thirteenth bit");
    }

    for (int i = 0; i < d.comp_count; ++i)
        d.comp[i].dc_pred = 0;
    d.bits.r = &d.r;
    d.bits.reset();
    d.eobrun = 0;

    short block[64];
    int   since_restart = 0;

    // One block of this scan: read, and either written into the coefficient
    // buffer for later (progressive) or transformed at once (baseline).
    auto scan_block = [&](Component& c, int bx, int by) -> bool {
        if (!d.progressive)
        {
            if (!decode_block(d, c, block))
                return false;
            put_block(c, bx, by, block);
            return true;
        }
        short* blk = &c.coef[((size_t)by * c.w_blocks + bx) * 64];
        if (ss == 0)
        {
            if (ah == 0)
                return decode_dc_first(d, c, blk, al);
            if (d.bits.get(1))          // a DC refinement is one bit a block
                blk[0] |= (short)(1 << al);
            return true;
        }
        return ah == 0 ? decode_ac_first(d, c, blk, ss, se, al)
                       : decode_ac_refine(d, c, blk, ss, se, al);
    };

    // A scan with one component is not interleaved: it runs over that
    // component's own blocks rather than over MCUs.
    const bool interleaved = n > 1;
    int units_x = d.mcus_x, units_y = d.mcus_y;
    if (!interleaved)
    {
        const Component& c = *in_scan[0];
        const int cw = (d.width  * c.h + d.hmax - 1) / d.hmax;
        const int ch = (d.height * c.v + d.vmax - 1) / d.vmax;
        units_x = (cw + 7) / 8;
        units_y = (ch + 7) / 8;
    }

    for (int my = 0; my < units_y; ++my)
    {
        for (int mx = 0; mx < units_x; ++mx)
        {
            if (interleaved)
            {
                for (int i = 0; i < n; ++i)
                {
                    Component& c = *in_scan[i];
                    for (int by = 0; by < c.v; ++by)
                        for (int bx = 0; bx < c.h; ++bx)
                        {
                            if (!scan_block(c, mx * c.h + bx, my * c.v + by))
                                return false;
                        }
                }
            }
            else if (!scan_block(*in_scan[0], mx, my))
            {
                return false;
            }

            // Four bytes is more than the bit buffer can be short by at the
            // end of a valid scan; past that the data really has run out.
            if (d.bits.padded > 4)
                return d.fail("a JPEG that ends before its picture does");

            if (d.restart_interval && ++since_restart == d.restart_interval)
            {
                since_restart = 0;
                // The bit reader stops at the marker; step over it and start
                // the predictors again.
                d.bits.reset();
                while (d.r.p + 1 < d.r.end && d.r.p[0] != 0xFF)
                    ++d.r.p;
                if (d.r.p + 1 < d.r.end && d.r.p[0] == 0xFF &&
                    d.r.p[1] >= 0xD0 && d.r.p[1] <= 0xD7)
                    d.r.p += 2;
                for (int i = 0; i < d.comp_count; ++i)
                    d.comp[i].dc_pred = 0;
                d.eobrun = 0;
            }
        }
    }
    return true;
}

//-----------------------------------------------------------------------------
// Putting the picture together
//-----------------------------------------------------------------------------

inline int clamp_i(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Where output pixel s along one axis takes a component's samples from: the
// two plane samples either side of its centre, and the weight of the second.
struct Tap
{
    int a = 0, b = 0;
    int t = 0;          // 0 .. 2 * full
};

// `per` is how many plane samples the component has per `full` pixels on this
// axis. Box centres: pixel s covers [s, s+1), and the plane's sample i covers
// [i * full / per, (i + 1) * full / per).
void make_taps(std::vector<Tap>& taps, int n, int per, int full, int samples)
{
    taps.resize((size_t)n);
    for (int s = 0; s < n; ++s)
    {
        const int f  = (2 * s + 1) * per - full;    // 2 * (centre in plane units)
        const int i0 = f >= 0 ? f / (2 * full) : -1;
        Tap&      k  = taps[(size_t)s];
        k.a = clamp_i(i0, 0, samples - 1);
        k.b = clamp_i(i0 + 1, 0, samples - 1);
        k.t = f - i0 * 2 * full;
    }
}

// One component over the picture, a row at a time. A subsampled plane holds
// one value per two or four pixels, and taking the nearest leaves hard steps
// along every edge; interpolating between the four around the point is what a
// smooth upsample comes to, and is what other decoders do. The taps depend on
// the column or the row alone, so they are worked out once, not per pixel.
struct Upsampler
{
    const Component* c = nullptr;
    bool             whole = false;   // as dense as the luma: no interpolation
    int              hmax = 1, vmax = 1;
    int              rows = 0;
    int              shift = -1;      // the divisor as a shift, when it is a power of two
    int              div = 1;
    std::vector<Tap> cols, lines;

    void start(const Component& comp, int out_w, int out_h, int hm, int vm)
    {
        c    = &comp;
        hmax = hm;
        vmax = vm;
        rows = (int)(comp.plane.size() / (size_t)comp.stride);
        // A component shrunk by less than the luma (`up`) has that many times
        // more samples across the same picture: it is sampled `up` times as
        // densely.
        const int h = comp.h * comp.up, v = comp.v * comp.up;
        whole = h == hmax && v == vmax;
        if (whole)
        {
            make_taps(cols, out_w, 1, 1, comp.stride);
            make_taps(lines, out_h, 1, 1, rows);
        }
        else
        {
            // Only the samples that cover the picture take part: past its edge
            // the plane holds what the MCU's padding decoded to (the encoder's
            // copy of the last column, through the quantizer), and an edge
            // pixel interpolated towards it came out off by as much as 19
            // levels beside libjpeg, which repeats the last real sample there.
            const int cover_w = (int)(((long long)out_w * h + hmax - 1) / hmax);
            const int cover_h = (int)(((long long)out_h * v + vmax - 1) / vmax);
            make_taps(cols, out_w, h, hmax, std::min(comp.stride, std::max(cover_w, 1)));
            make_taps(lines, out_h, v, vmax, std::min(rows, std::max(cover_h, 1)));
        }
        div   = 4 * hmax * vmax;
        shift = -1;
        for (int k = 0; k < 8; ++k)
            if (div == 1 << k)
                shift = k;
    }

    void row(int y, uint8_t* out, int out_w) const
    {
        const Tap&     ly = lines[(size_t)y];
        const uint8_t* ra = &c->plane[(size_t)ly.a * c->stride];
        const Tap*     cx = cols.data();
        if (whole)
        {
            for (int x = 0; x < out_w; ++x)
                out[x] = ra[cx[x].a];
            return;
        }
        const uint8_t* rb  = &c->plane[(size_t)ly.b * c->stride];
        const int      wy0 = 2 * vmax - ly.t, wy1 = ly.t;
        const int      w2  = 2 * hmax;
        const int      bias = hmax * vmax * 2;
        for (int x = 0; x < out_w; ++x)
        {
            const Tap& k   = cx[x];
            const int  top = ra[k.a] * (w2 - k.t) + ra[k.b] * k.t;
            const int  bot = rb[k.a] * (w2 - k.t) + rb[k.b] * k.t;
            const int  sum = top * wy0 + bot * wy1 + bias;
            out[x] = (uint8_t)(shift >= 0 ? sum >> shift : sum / div);
        }
    }
};

void ycbcr_to_rgb(uint8_t* out, int y, int cb, int cr)
{
    const int cb1 = cb - 128;
    const int cr1 = cr - 128;
    const int yf  = y * 65536 + 32768;
    out[0] = clamp_byte((yf + cr1 * 91881) >> 16);
    out[1] = clamp_byte((yf - cb1 * 22554 - cr1 * 46802) >> 16);
    out[2] = clamp_byte((yf + cb1 * 116130) >> 16);
}

} // namespace

//-----------------------------------------------------------------------------
// The entry point
//-----------------------------------------------------------------------------

bool is_jpeg(const uint8_t* data, size_t size)
{
    return data && size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF;
}

bool decode_jpeg(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba,
                 int& width, int& height, std::string& error,
                 int max_w, int max_h)
{
    error.clear();
    rgba.clear();
    width = height = 0;

    if (!is_jpeg(data, size))
        return false;

    Decoder d;
    d.error = &error;
    d.r.p   = data + 2;
    d.r.end = data + size;
    d.max_w = max_w;
    d.max_h = max_h;

    bool got_frame = false;
    bool got_scan  = false;

    while (!d.r.bad && d.r.has(2))
    {
        uint8_t m = d.r.u8();
        if (m != 0xFF)
            continue;                      // skip fill bytes between segments
        while (d.r.has(1) && (m = d.r.u8()) == 0xFF)
            ;                              // fill

        if (m == 0xD9)                     // EOI
            break;
        if (m >= 0xD0 && m <= 0xD7)        // a stray restart
            continue;
        if (m == 0x01)                     // TEM, no payload
            continue;

        if (!d.r.has(2))
            break;
        int len = (int)d.r.u16() - 2;
        if (len < 0)
            return d.fail("a segment with an impossible length");
        const uint8_t* after = d.r.p + len;
        if (after > d.r.end)
            return d.fail("a segment that runs past the end of the file");

        switch (m)
        {
        case 0xDB:                                     // DQT
            if (!read_dqt(d, len)) return false;
            break;
        case 0xC4:                                     // DHT
            if (!read_dht(d, len)) return false;
            break;
        case 0xDD:                                     // DRI
            d.restart_interval = d.r.u16();
            break;
        case 0xC0: case 0xC1: case 0xC2:               // SOF0, SOF1: baseline; SOF2: progressive
            if (got_frame) return d.fail("a JPEG with more than one frame");
            d.progressive = m == 0xC2;
            if (!read_sof(d, len)) return false;
            got_frame = true;
            break;
        case 0xC9: case 0xCA: case 0xCB:
            return d.fail("an arithmetic-coded JPEG, which DIL does not decode");
        case 0xC3: case 0xC5: case 0xC6: case 0xC7:
        case 0xCD: case 0xCE: case 0xCF:
            return d.fail("a JPEG in a mode DIL does not decode");
        case 0xE0:                                     // APP0, JFIF
            if (len >= 5 && memcmp(d.r.p, "JFIF", 5) == 0)
                d.jfif = true;
            break;
        case 0xEE:                                     // APP14, Adobe
            if (len >= 12 && memcmp(d.r.p, "Adobe", 5) == 0)
                d.adobe_transform = d.r.p[11];
            break;
        case 0xDA:                                     // SOS
            if (!got_frame) return d.fail("a scan before the frame it belongs to");
            if (!any_table(d)) standard_tables(d);   // Motion JPEG: none given
            if (!read_scan(d, len)) return false;
            got_scan = true;
            break;
        default:
            break;
        }

        if (m == 0xDA)
        {
            // The scan read as far as its own marker; carry on from there.
            continue;
        }
        d.r.p = after;
    }

    if (!got_frame)
        return d.fail("a JPEG with no frame in it");
    if (!got_scan)
        return d.fail("a JPEG with no scan in it");

    if (d.progressive)
        finish_progressive(d);

    // The planes are already at the size asked for -- their blocks were
    // transformed to 1/2, 1/4 or 1/8 as they were read -- so the picture is
    // the frame's size divided by that, rounded up.
    const int step  = 1 << d.shift;
    const int out_w = (d.width  + step - 1) >> d.shift;
    const int out_h = (d.height + step - 1) >> d.shift;
    if (out_w <= 0 || out_h <= 0)
        return d.fail("a JPEG that shrinks to nothing");

    rgba.assign((size_t)out_w * out_h * 4, 255);

    // Three components are YCbCr, unless Adobe's marker says they were not
    // transformed (0), or there is no marker at all -- neither Adobe's nor
    // JFIF's, which is YCbCr by definition -- and the components are called
    // R, G and B. What libjpeg decides by.
    const bool rgb_planes =
        d.comp_count == 3 &&
        (d.adobe_transform == 0 ||
         (d.adobe_transform < 0 && !d.jfif && d.comp[0].id == 'R' && d.comp[1].id == 'G' && d.comp[2].id == 'B'));

    Upsampler            up[4];
    std::vector<uint8_t> lines((size_t)out_w * d.comp_count);
    for (int i = 0; i < d.comp_count; ++i)
        up[i].start(d.comp[i], out_w, out_h, d.hmax, d.vmax);

    for (int y = 0; y < out_h; ++y)
    {
        uint8_t* line[4] = {};
        for (int i = 0; i < d.comp_count; ++i)
        {
            line[i] = &lines[(size_t)i * out_w];
            up[i].row(y, line[i], out_w);
        }
        uint8_t* o = &rgba[(size_t)y * out_w * 4];
        for (int x = 0; x < out_w; ++x, o += 4)
        {
            const int Y = line[0][x];
            if (d.comp_count == 1)
            {
                o[0] = o[1] = o[2] = (uint8_t)Y;
                continue;
            }

            const int cb = line[1][x];
            const int cr = line[2][x];

            if (d.comp_count == 3)
            {
                if (rgb_planes)
                {
                    o[0] = (uint8_t)Y;
                    o[1] = (uint8_t)cb;
                    o[2] = (uint8_t)cr;
                }
                else
                    ycbcr_to_rgb(o, Y, cb, cr);
                continue;
            }

            // Four components: CMYK, or YCCK when Adobe says it transformed it.
            const int k = line[3][x];
            uint8_t rgb[3];
            if (d.adobe_transform == 2)
            {
                ycbcr_to_rgb(rgb, Y, cb, cr);
            }
            else
            {
                rgb[0] = (uint8_t)Y;
                rgb[1] = (uint8_t)cb;
                rgb[2] = (uint8_t)cr;
            }
            // Adobe writes CMYK inverted, which is the only way it is seen.
            o[0] = (uint8_t)(rgb[0] * k / 255);
            o[1] = (uint8_t)(rgb[1] * k / 255);
            o[2] = (uint8_t)(rgb[2] * k / 255);
        }
    }

    width  = out_w;
    height = out_h;
    return true;
}

} // namespace dil
