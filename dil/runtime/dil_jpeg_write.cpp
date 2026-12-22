// DIL - the baseline JPEG encoder. See dil_encode.h.
//
// JFIF, 8-bit baseline, YCbCr with 2x2 chroma subsampling (4:2:0), the Annex K
// quantization tables scaled by quality as the IJG library scales them, the
// Annex K Huffman tables, a separable float DCT. Edges are padded by
// repeating the last row and column; alpha is composited over white.

#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_jpeg_tables.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace dil {

namespace {

const uint8_t kZigzag[64] = { 0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
                              12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                              35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
                              58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };

const uint8_t kLumaQ[64] = { 16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,
                             14, 13, 16, 24, 40,  57,  69,  56,  14, 17, 22, 29, 51,  87,  80,  62,
                             18, 22, 37, 56, 68,  109, 103, 77,  24, 35, 55, 64, 81,  104, 113, 92,
                             49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99 };
const uint8_t kChromaQ[64] = { 17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
                               24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
                               99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
                               99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99 };

// Annex K.3's tables: dil_jpeg_tables.h (the decoder takes them too).
using namespace jpeg_tables;

struct Huff
{
    uint16_t code[256] = {};
    uint8_t  len[256]  = {};
};

Huff make_huff(const uint8_t* bits, const uint8_t* vals)
{
    Huff     h;
    uint16_t code = 0;
    int      k    = 0;
    for (int l = 1; l <= 16; ++l)
    {
        for (int i = 0; i < bits[l - 1]; ++i)
        {
            h.code[vals[k]] = code++;
            h.len[vals[k]]  = (uint8_t)l;
            ++k;
        }
        code <<= 1;
    }
    return h;
}

class BitWriter
{
public:
    explicit BitWriter(std::vector<uint8_t>& out) : out_(out) {}
    // MSB first, with 0xFF stuffed by 0x00, as JPEG entropy data is.
    void put(uint32_t v, int n)
    {
        acc_ = (acc_ << n) | (v & ((1u << n) - 1));
        cnt_ += n;
        while (cnt_ >= 8)
        {
            const uint8_t b = (uint8_t)(acc_ >> (cnt_ - 8));
            out_.push_back(b);
            if (b == 0xFF)
                out_.push_back(0);
            cnt_ -= 8;
        }
        acc_ &= (1u << cnt_) - 1;
    }
    void flush()
    {
        if (cnt_ > 0)
            put(0x7F, 7);   // pad with ones
        acc_ = 0;
        cnt_ = 0;
    }

private:
    std::vector<uint8_t>& out_;
    uint32_t              acc_ = 0;
    int                   cnt_ = 0;
};

// cos((2x + 1) u pi / 16) times the DCT's scale for u, made once.
struct DctTable
{
    float c[8][8];   // [u][x]
    DctTable()
    {
        for (int u = 0; u < 8; ++u)
            for (int x = 0; x < 8; ++x)
                c[u][x] = (float)((u == 0 ? std::sqrt(0.125) : 0.5) *
                                  std::cos((2 * x + 1) * u * 3.14159265358979323846 / 16.0));
    }
};

// Made as the program loads, before any worker can encode: a function-local
// static is not made thread-safely in DIL's builds (-fno-threadsafe-statics,
// /Zc:threadSafeInit-), and two first encodes at once could race on it
// (review 2026-11-02h).
const DctTable kDct;

void fdct(float* d)   // 8x8, in place, rows then columns
{
    const DctTable& t = kDct;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < 8; ++i)
        {
            float* p    = pass == 0 ? d + i * 8 : d + i;
            const int s = pass == 0 ? 1 : 8;
            float     v[8];
            for (int k = 0; k < 8; ++k)
                v[k] = p[k * s];
            for (int u = 0; u < 8; ++u)
            {
                float sum = 0.0f;
                for (int x = 0; x < 8; ++x)
                    sum += v[x] * t.c[u][x];
                p[u * s] = sum;
            }
        }
}

inline int category(int v)
{
    v      = v < 0 ? -v : v;
    int n  = 0;
    while (v)
    {
        ++n;
        v >>= 1;
    }
    return n;
}

inline uint32_t bits_of(int v, int n)
{
    return (uint32_t)(v < 0 ? v + (1 << n) - 1 : v);
}

void encode_block(BitWriter& bw, float* blk, const uint8_t* q, int& dc_prev, const Huff& dc, const Huff& ac)
{
    fdct(blk);
    int coef[64];
    for (int i = 0; i < 64; ++i)
    {
        const int   z = kZigzag[i];
        const float v = blk[z] / (float)q[i];
        int         c = (int)std::lround(v);
        // Baseline JPEG's coefficients are 10 bits and a sign; at quality 100
        // (q = 1) the DCT's extremes can round to 1024, whose category has no
        // Huffman code and would desynchronise the stream.
        coef[i] = c > 1023 ? 1023 : c < -1023 ? -1023 : c;
    }
    const int diff = coef[0] - dc_prev;
    dc_prev        = coef[0];
    const int dcat = category(diff);
    bw.put(dc.code[dcat], dc.len[dcat]);
    if (dcat)
        bw.put(bits_of(diff, dcat), dcat);

    int run = 0;
    for (int i = 1; i < 64; ++i)
    {
        if (coef[i] == 0)
        {
            ++run;
            continue;
        }
        while (run > 15)
        {
            bw.put(ac.code[0xF0], ac.len[0xF0]);
            run -= 16;
        }
        const int cat = category(coef[i]);
        const int sym = (run << 4) | cat;
        bw.put(ac.code[sym], ac.len[sym]);
        bw.put(bits_of(coef[i], cat), cat);
        run = 0;
    }
    if (run > 0)
        bw.put(ac.code[0x00], ac.len[0x00]);   // end of block
}

void marker(std::vector<uint8_t>& o, uint8_t m)
{
    o.push_back(0xFF);
    o.push_back(m);
}
void be16(std::vector<uint8_t>& o, int v)
{
    o.push_back((uint8_t)(v >> 8));
    o.push_back((uint8_t)v);
}

} // namespace

std::vector<uint8_t> encode_jpeg(const uint8_t* rgba, int w, int h, int quality)
{
    std::vector<uint8_t> out;
    if (!rgba || w <= 0 || h <= 0 || w > 65535 || h > 65535)
        return out;
    quality = std::max(1, std::min(100, quality));
    const int scale = quality < 50 ? 5000 / quality : 200 - quality * 2;
    // Scaled in natural order; the file, and encode_block, take them zigzagged.
    uint8_t ql[64], qc[64];
    uint8_t qln[64], qcn[64];
    for (int i = 0; i < 64; ++i)
    {
        qln[i] = (uint8_t)std::max(1, std::min(255, (kLumaQ[i] * scale + 50) / 100));
        qcn[i] = (uint8_t)std::max(1, std::min(255, (kChromaQ[i] * scale + 50) / 100));
    }
    for (int i = 0; i < 64; ++i)
    {
        ql[i] = qln[kZigzag[i]];
        qc[i] = qcn[kZigzag[i]];
    }

    marker(out, 0xD8);   // SOI
    // APP0 JFIF 1.1, no density.
    marker(out, 0xE0);
    be16(out, 16);
    const char jfif[5] = { 'J', 'F', 'I', 'F', 0 };
    out.insert(out.end(), jfif, jfif + 5);
    out.push_back(1);
    out.push_back(1);
    out.push_back(0);
    be16(out, 1);
    be16(out, 1);
    out.push_back(0);
    out.push_back(0);
    // DQT: table 0 luma, 1 chroma.
    marker(out, 0xDB);
    be16(out, 2 + 65 * 2);
    out.push_back(0);
    out.insert(out.end(), ql, ql + 64);
    out.push_back(1);
    out.insert(out.end(), qc, qc + 64);
    // SOF0.
    marker(out, 0xC0);
    be16(out, 17);
    out.push_back(8);
    be16(out, h);
    be16(out, w);
    out.push_back(3);
    out.push_back(1); out.push_back(0x22); out.push_back(0);   // Y 2x2
    out.push_back(2); out.push_back(0x11); out.push_back(1);   // Cb
    out.push_back(3); out.push_back(0x11); out.push_back(1);   // Cr
    // DHT: DC0, AC0, DC1, AC1.
    auto dht = [&](int cls_id, const uint8_t* bits, const uint8_t* vals) {
        int n = 0;
        for (int i = 0; i < 16; ++i)
            n += bits[i];
        marker(out, 0xC4);
        be16(out, 3 + 16 + n);
        out.push_back((uint8_t)cls_id);
        out.insert(out.end(), bits, bits + 16);
        out.insert(out.end(), vals, vals + n);
    };
    dht(0x00, kDcLumaBits, kDcLumaVals);
    dht(0x10, kAcLumaBits, kAcLumaVals);
    dht(0x01, kDcChromaBits, kDcChromaVals);
    dht(0x11, kAcChromaBits, kAcChromaVals);
    // SOS.
    marker(out, 0xDA);
    be16(out, 12);
    out.push_back(3);
    out.push_back(1); out.push_back(0x00);
    out.push_back(2); out.push_back(0x11);
    out.push_back(3); out.push_back(0x11);
    out.push_back(0);
    out.push_back(63);
    out.push_back(0);

    const Huff dcl = make_huff(kDcLumaBits, kDcLumaVals), acl = make_huff(kAcLumaBits, kAcLumaVals);
    const Huff dcc = make_huff(kDcChromaBits, kDcChromaVals), acc = make_huff(kAcChromaBits, kAcChromaVals);

    // A pixel as Y, Cb, Cr, over white, edges repeated.
    auto ycc = [&](int x, int y, float& Y, float& Cb, float& Cr) {
        x                = std::min(x, w - 1);
        y                = std::min(y, h - 1);
        const uint8_t* p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
        const float    a = p[3] / 255.0f;
        const float    r = p[0] * a + 255.0f * (1.0f - a);
        const float    g = p[1] * a + 255.0f * (1.0f - a);
        const float    b = p[2] * a + 255.0f * (1.0f - a);
        Y                = 0.299f * r + 0.587f * g + 0.114f * b - 128.0f;
        Cb               = -0.168736f * r - 0.331264f * g + 0.5f * b;
        Cr               = 0.5f * r - 0.418688f * g - 0.081312f * b;
    };

    BitWriter bw(out);
    int       dy = 0, dcb = 0, dcr = 0;
    for (int my = 0; my < h; my += 16)
        for (int mx = 0; mx < w; mx += 16)
        {
            float Y[4][64], Cb[64], Cr[64];
            float cbs[256], crs[256];
            for (int yy = 0; yy < 16; ++yy)
                for (int xx = 0; xx < 16; ++xx)
                {
                    float y_, cb_, cr_;
                    ycc(mx + xx, my + yy, y_, cb_, cr_);
                    Y[(yy / 8) * 2 + xx / 8][(yy % 8) * 8 + xx % 8] = y_;
                    cbs[yy * 16 + xx]                              = cb_;
                    crs[yy * 16 + xx]                              = cr_;
                }
            for (int yy = 0; yy < 8; ++yy)
                for (int xx = 0; xx < 8; ++xx)
                {
                    const int i    = (yy * 2) * 16 + xx * 2;
                    Cb[yy * 8 + xx] = (cbs[i] + cbs[i + 1] + cbs[i + 16] + cbs[i + 17]) * 0.25f;
                    Cr[yy * 8 + xx] = (crs[i] + crs[i + 1] + crs[i + 16] + crs[i + 17]) * 0.25f;
                }
            for (int b = 0; b < 4; ++b)
                encode_block(bw, Y[b], ql, dy, dcl, acl);
            encode_block(bw, Cb, qc, dcb, dcc, acc);
            encode_block(bw, Cr, qc, dcr, dcc, acc);
        }
    bw.flush();
    marker(out, 0xD9);   // EOI
    return out;
}

} // namespace dil
