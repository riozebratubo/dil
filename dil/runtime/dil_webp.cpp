// DIL - a WebP decoder. See dil_webp.h.
//
// A WebP file is a RIFF container around one of two unrelated codecs:
//
//   VP8   the key-frame half of the VP8 video codec (RFC 6386): 16x16
//         macroblocks, intra prediction, a 4x4 integer transform, a boolean
//         entropy coder and an in-loop deblocking filter, over 4:2:0 YUV;
//   VP8L  a lossless ARGB codec: Huffman-coded literals, LZ77 back-references
//         over the 2-D picture, a colour cache, and four invertible transforms
//         (prediction, cross-colour, subtract-green, palette).
//
// A lossy picture with transparency carries its alpha plane in an ALPH chunk,
// itself raw or a VP8L stream holding alpha in its green channel. An animation
// is a canvas and a list of ANMF frames, each a rectangle on it with an offset,
// a duration, whether it is blended and whether its rectangle is cleared after.
//
// Where a choice is the decoder's rather than the format's -- how chroma is
// upsampled, the YUV-to-RGB arithmetic, how a frame blends -- this decoder does
// what libwebp does, to the bit, so a picture is the same here as in a browser.
// The format's constant tables come from dil_webp_tables.inc, generated from
// libwebp's sources by tests/media-image-formats/extract-webp-tables.py.
//
// Compiled with -fno-exceptions: every failure is a false with a message.

#include "dil/runtime/dil_webp.h"

#include <string.h>

namespace dil {

namespace {

#include "dil/runtime/dil_webp_tables.inc"

// A guard on what a file may ask for: a canvas larger than this is refused
// rather than allocated.
constexpr size_t kMaxPixels = 64u * 1024u * 1024u;   // 256 MB of RGBA

inline uint32_t le16(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
inline uint32_t le24(const uint8_t* p) { return le16(p) | ((uint32_t)p[2] << 16); }
inline uint32_t le32(const uint8_t* p) { return le24(p) | ((uint32_t)p[3] << 24); }

inline int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

//=============================================================================
// VP8L: the lossless codec
//=============================================================================

// Bits least significant first, through a 64-bit window. Past the end of the
// data it feeds zeros and counts them, so reading past the end is noticed.
struct LBits
{
    const uint8_t* p       = nullptr;
    const uint8_t* end     = nullptr;
    uint64_t       buf     = 0;
    int            cnt     = 0;
    size_t         phantom = 0;

    void init(const uint8_t* d, size_t n)
    {
        p = d;
        end = d + n;
        buf = 0;
        cnt = 0;
        phantom = 0;
        refill();
    }

    void refill()
    {
        while (cnt <= 56)
        {
            if (p < end)
                buf |= (uint64_t)*p++ << cnt;
            else
                ++phantom;
            cnt += 8;
        }
    }

    // At most 32 bits.
    uint32_t read(int n)
    {
        if (n == 0)
            return 0;
        if (cnt < n)
            refill();
        const uint32_t v = (uint32_t)(buf & ((n == 32 ? 0 : (1ull << n)) - 1u));
        buf >>= n;
        cnt -= n;
        return v;
    }

    uint32_t peek(int n)
    {
        if (cnt < n)
            refill();
        return (uint32_t)(buf & ((1ull << n) - 1u));
    }

    void skip(int n)
    {
        buf >>= n;
        cnt -= n;
    }

    // True once a bit the data did not have has been read.
    bool eos() const { return phantom * 8 > (size_t)cnt; }
};

// One entry of a decoding table: `bits` to consume and the symbol, or -- in a
// root entry that leads to a second-level table -- the total bits of that
// table's codes and how far ahead it starts.
struct HCode
{
    uint8_t  bits  = 0;
    uint16_t value = 0;
};

constexpr int kRootBits     = 8;
constexpr int kMaxCodeLen   = 15;

// The code after `key` in bit-reversed order, `len` bits long: what walking a
// canonical code looks like when its bits are read least significant first.
inline uint32_t next_key(uint32_t key, int len)
{
    uint32_t step = 1u << (len - 1);
    while (key & step)
        step >>= 1;
    return step ? (key & (step - 1)) + step : key;
}

inline void replicate(HCode* table, int step, int end, HCode code)
{
    do
    {
        end -= step;
        table[end] = code;
    } while (end > 0);
}

// The bits a second-level table needs for the codes still to place, starting
// at length `len`.
int sub_table_bits(const int* count, int len, int root_bits)
{
    int left = 1 << (len - root_bits);
    while (len < kMaxCodeLen)
    {
        left -= count[len];
        if (left <= 0)
            break;
        ++len;
        left <<= 1;
    }
    return len - root_bits;
}

// Appends the decoding table for `lengths` to `out` and says where it starts.
// A code has to be complete -- every bit pattern decodes -- unless it has a
// single symbol, which then takes no bits at all. False for anything else.
bool build_huffman(std::vector<HCode>& out, size_t& start, int root_bits, const int* lengths, int n)
{
    int count[kMaxCodeLen + 1] = {};
    for (int s = 0; s < n; ++s)
    {
        if (lengths[s] > kMaxCodeLen)
            return false;
        ++count[lengths[s]];
    }
    if (count[0] == n)
        return false;   // no symbol at all

    int offset[kMaxCodeLen + 2] = {};
    for (int len = 1; len <= kMaxCodeLen; ++len)
    {
        if (count[len] > (1 << len))
            return false;
        offset[len + 1] = offset[len] + count[len];
    }
    const int symbols = offset[kMaxCodeLen + 1];
    std::vector<uint16_t> sorted((size_t)symbols);
    {
        int at[kMaxCodeLen + 2];
        memcpy(at, offset, sizeof(at));
        for (int s = 0; s < n; ++s)
            if (lengths[s] > 0)
                sorted[(size_t)at[lengths[s]]++] = (uint16_t)s;
    }

    const int root_size = 1 << root_bits;
    start = out.size();

    if (symbols == 1)
    {
        HCode c;
        c.bits  = 0;
        c.value = sorted[0];
        out.resize(start + (size_t)root_size, c);
        return true;
    }

    // First pass: is it a complete code, and how big are its tables?
    int total = root_size;
    {
        int num_open = 1, num_nodes = 1;
        int cnt[kMaxCodeLen + 1];
        memcpy(cnt, count, sizeof(cnt));
        for (int len = 1; len <= kMaxCodeLen; ++len)
        {
            num_open <<= 1;
            num_nodes += num_open;
            num_open -= cnt[len];
            if (num_open < 0)
                return false;
        }
        if (num_nodes != 2 * symbols - 1)
            return false;   // not complete

        uint32_t key = 0, low = 0xFFFFFFFFu;
        const uint32_t mask = (uint32_t)root_size - 1u;
        for (int len = 1; len <= root_bits; ++len)
            for (int k = 0; k < cnt[len]; ++k)
                key = next_key(key, len);
        for (int len = root_bits + 1; len <= kMaxCodeLen; ++len)
            for (; cnt[len] > 0; --cnt[len])
            {
                if ((key & mask) != low)
                {
                    total += 1 << sub_table_bits(cnt, len, root_bits);
                    low = key & mask;
                }
                key = next_key(key, len);
            }
    }

    out.resize(start + (size_t)total);
    HCode* const root = &out[start];
    HCode* table = root;
    int table_bits = root_bits;
    int table_size = root_size;
    int sym = 0;
    uint32_t key = 0;

    int len = 1, step = 2;
    for (; len <= root_bits; ++len, step <<= 1)
        for (; count[len] > 0; --count[len])
        {
            HCode c;
            c.bits  = (uint8_t)len;
            c.value = sorted[(size_t)sym++];
            replicate(&table[key], step, table_size, c);
            key = next_key(key, len);
        }

    const uint32_t mask = (uint32_t)root_size - 1u;
    uint32_t low = 0xFFFFFFFFu;
    for (len = root_bits + 1, step = 2; len <= kMaxCodeLen; ++len, step <<= 1)
        for (; count[len] > 0; --count[len])
        {
            if ((key & mask) != low)
            {
                table += table_size;
                table_bits = sub_table_bits(count, len, root_bits);
                table_size = 1 << table_bits;
                low = key & mask;
                root[low].bits  = (uint8_t)(table_bits + root_bits);
                root[low].value = (uint16_t)((table - root) - (ptrdiff_t)low);
            }
            HCode c;
            c.bits  = (uint8_t)(len - root_bits);
            c.value = sorted[(size_t)sym++];
            replicate(&table[key >> root_bits], step, table_size, c);
            key = next_key(key, len);
        }
    return true;
}

inline int read_symbol(const HCode* table, LBits& br)
{
    uint32_t val = br.peek(kMaxCodeLen);
    table += val & ((1u << kRootBits) - 1u);
    const int nbits = (int)table->bits - kRootBits;
    if (nbits > 0)
    {
        br.skip(kRootBits);
        val = br.peek(kMaxCodeLen);
        table += table->value;
        table += val & ((1u << nbits) - 1u);
    }
    br.skip(table->bits);
    return table->value;
}

constexpr int kNumLiteral   = 256;
constexpr int kNumLength    = 24;
constexpr int kNumDistance  = 40;
constexpr int kMaxCacheBits = 11;

enum { kGreen = 0, kRed = 1, kBlue = 2, kAlpha = 3, kDist = 4 };

// The five codes a stretch of the picture is coded with.
struct HGroup
{
    size_t tree[5] = {};
};

struct Transform
{
    int                   type  = 0;
    int                   bits  = 0;
    int                   xsize = 0, ysize = 0;
    std::vector<uint32_t> data;
};

inline uint32_t subsample(uint32_t size, int bits) { return (size + (1u << bits) - 1u) >> bits; }

inline uint32_t add_pixels(uint32_t a, uint32_t b)
{
    const uint32_t ag = (a & 0xFF00FF00u) + (b & 0xFF00FF00u);
    const uint32_t rb = (a & 0x00FF00FFu) + (b & 0x00FF00FFu);
    return (ag & 0xFF00FF00u) | (rb & 0x00FF00FFu);
}

inline uint32_t average2(uint32_t a, uint32_t b)
{
    return (((a ^ b) & 0xFEFEFEFEu) >> 1) + (a & b);
}

inline uint32_t clip255(uint32_t a)
{
    if (a < 256)
        return a;
    return ~a >> 24;
}

inline int abs_i(int v) { return v < 0 ? -v : v; }

inline int sub3(int a, int b, int c) { return abs_i(b - c) - abs_i(a - c); }

uint32_t select(uint32_t a, uint32_t b, uint32_t c)
{
    const int pa_minus_pb = sub3((int)(a >> 24), (int)(b >> 24), (int)(c >> 24)) +
                            sub3((int)((a >> 16) & 0xff), (int)((b >> 16) & 0xff), (int)((c >> 16) & 0xff)) +
                            sub3((int)((a >> 8) & 0xff), (int)((b >> 8) & 0xff), (int)((c >> 8) & 0xff)) +
                            sub3((int)(a & 0xff), (int)(b & 0xff), (int)(c & 0xff));
    return pa_minus_pb <= 0 ? a : b;
}

uint32_t add_subtract_full(uint32_t c0, uint32_t c1, uint32_t c2)
{
    uint32_t out = 0;
    for (int s = 0; s < 32; s += 8)
        out |= clip255((uint32_t)((int)((c0 >> s) & 0xff) + (int)((c1 >> s) & 0xff) -
                                  (int)((c2 >> s) & 0xff))) << s;
    return out;
}

uint32_t add_subtract_half(uint32_t c0, uint32_t c1, uint32_t c2)
{
    const uint32_t ave = average2(c0, c1);
    uint32_t out = 0;
    for (int s = 0; s < 32; s += 8)
    {
        const int a = (int)((ave >> s) & 0xff), b = (int)((c2 >> s) & 0xff);
        out |= clip255((uint32_t)(a + (a - b) / 2)) << s;
    }
    return out;
}

// The predictor of mode `mode` for the pixel at `p`, whose left neighbour is
// p[-1] and whose upper neighbours are top[-1], top[0] and top[1].
uint32_t predict(int mode, const uint32_t* p, const uint32_t* top)
{
    const uint32_t left = p[-1];
    switch (mode)
    {
    case 1:  return left;
    case 2:  return top[0];
    case 3:  return top[1];
    case 4:  return top[-1];
    case 5:  return average2(average2(left, top[1]), top[0]);
    case 6:  return average2(left, top[-1]);
    case 7:  return average2(left, top[0]);
    case 8:  return average2(top[-1], top[0]);
    case 9:  return average2(top[0], top[1]);
    case 10: return average2(average2(left, top[-1]), average2(top[0], top[1]));
    case 11: return select(top[0], left, top[-1]);
    case 12: return add_subtract_full(left, top[0], top[-1]);
    case 13: return add_subtract_half(left, top[0], top[-1]);
    default: return 0xFF000000u;   // 0, and 14 and 15, which the format leaves to mean black
    }
}

inline int color_delta(int8_t pred, int8_t color) { return ((int)pred * color) >> 5; }

class Lossless
{
public:
    // A whole VP8L stream (header included) into ARGB.
    bool decode(const uint8_t* data, size_t size, std::vector<uint32_t>& argb, int& w, int& h,
                bool& has_alpha, std::string& error)
    {
        br_.init(data, size);
        if (size < 5 || br_.read(8) != 0x2F)
        {
            error = "a lossless WebP without its signature";
            return false;
        }
        w = (int)br_.read(14) + 1;
        h = (int)br_.read(14) + 1;
        has_alpha = br_.read(1) != 0;
        if (br_.read(3) != 0)
        {
            error = "a lossless WebP of a version DIL does not know";
            return false;
        }
        return image(w, h, argb, error);
    }

    // A headerless stream of a known size: what an ALPH chunk holds.
    bool decode_headless(const uint8_t* data, size_t size, int w, int h, std::vector<uint32_t>& argb,
                         std::string& error)
    {
        br_.init(data, size);
        return image(w, h, argb, error);
    }

private:
    LBits                  br_;
    std::vector<Transform> transforms_;
    unsigned               seen_ = 0;

    bool image(int w, int h, std::vector<uint32_t>& argb, std::string& error)
    {
        if ((size_t)w * (size_t)h > kMaxPixels)
        {
            error = "a WebP too large to decode";
            return false;
        }
        transforms_.clear();
        seen_ = 0;
        int xsize = w;
        if (!stream(xsize, h, true, argb))
        {
            error = "lossless WebP data that does not decode";
            return false;
        }
        // Undone in the reverse of the order they were read.
        for (size_t i = transforms_.size(); i-- > 0;)
            undo(transforms_[i], argb);
        return true;
    }

    bool read_transform(int& xsize, int ysize)
    {
        Transform t;
        t.type = (int)br_.read(2);
        if (seen_ & (1u << t.type))
            return false;   // each kind at most once
        seen_ |= 1u << t.type;
        t.xsize = xsize;
        t.ysize = ysize;
        switch (t.type)
        {
        case 0:   // predictor
        case 1:   // cross-colour
            t.bits = (int)br_.read(3) + 2;
            {
                int sx = (int)subsample((uint32_t)xsize, t.bits);
                if (!stream(sx, (int)subsample((uint32_t)ysize, t.bits), false, t.data))
                    return false;
            }
            break;
        case 3:   // colour indexing
        {
            const int n = (int)br_.read(8) + 1;
            t.bits = n > 16 ? 0 : n > 4 ? 1 : n > 2 ? 2 : 3;
            xsize = (int)subsample((uint32_t)xsize, t.bits);
            int nx = n;
            std::vector<uint32_t> pal;
            if (!stream(nx, 1, false, pal))
                return false;
            // Each entry is coded as the difference from the one before; the
            // table is then filled out to every index the packing can name.
            const int full = 1 << (8 >> t.bits);
            t.data.assign((size_t)full, 0u);
            t.data[0] = pal[0];
            for (int i = 1; i < n && i < full; ++i)
                t.data[(size_t)i] = add_pixels(pal[(size_t)i], t.data[(size_t)i - 1]);
            break;
        }
        default:  // subtract green: nothing more
            break;
        }
        transforms_.push_back(std::move(t));
        return true;
    }

    bool read_code(int alphabet, std::vector<HCode>& tables, size_t& start, std::vector<int>& lengths)
    {
        lengths.assign((size_t)alphabet, 0);
        if (br_.read(1))
        {
            // A simple code: one or two symbols, written out.
            const int n = (int)br_.read(1) + 1;
            const int first_bits = br_.read(1) ? 8 : 1;
            int s = (int)br_.read(first_bits);
            if (s >= alphabet)
                return false;
            lengths[(size_t)s] = 1;
            if (n == 2)
            {
                s = (int)br_.read(8);
                if (s >= alphabet)
                    return false;
                lengths[(size_t)s] = 1;
            }
        }
        else
        {
            // The code lengths, themselves Huffman coded.
            static const uint8_t kOrder[19] = { 17, 18, 0, 1, 2, 3, 4, 5, 16, 6,
                                                7, 8, 9, 10, 11, 12, 13, 14, 15 };
            int cl[19] = {};
            const int num = (int)br_.read(4) + 4;
            for (int i = 0; i < num; ++i)
                cl[kOrder[i]] = (int)br_.read(3);

            std::vector<HCode> lt;
            size_t lstart = 0;
            if (!build_huffman(lt, lstart, 7, cl, 19))
                return false;

            int max_symbol = alphabet;
            if (br_.read(1))
            {
                const int nbits = 2 + 2 * (int)br_.read(3);
                max_symbol = 2 + (int)br_.read(nbits);
                if (max_symbol > alphabet)
                    return false;
            }
            int prev = 8;
            int s = 0;
            while (s < alphabet)
            {
                if (max_symbol-- == 0)
                    break;
                const HCode& e = lt[lstart + br_.peek(7)];
                br_.skip(e.bits);
                const int len = e.value;
                if (len < 16)
                {
                    lengths[(size_t)s++] = len;
                    if (len != 0)
                        prev = len;
                }
                else
                {
                    static const int kExtra[3]  = { 2, 3, 7 };
                    static const int kOffset[3] = { 3, 3, 11 };
                    const int slot = len - 16;
                    int repeat = (int)br_.read(kExtra[slot]) + kOffset[slot];
                    if (s + repeat > alphabet)
                        return false;
                    const int v = len == 16 ? prev : 0;
                    while (repeat-- > 0)
                        lengths[(size_t)s++] = v;
                }
            }
        }
        if (br_.eos())
            return false;
        return build_huffman(tables, start, kRootBits, lengths.data(), alphabet);
    }

    // One entropy-coded image: `xsize` comes back narrower if the level-0
    // image carries a palette that packs pixels.
    bool stream(int& xsize, int ysize, bool level0, std::vector<uint32_t>& out)
    {
        if (level0)
            while (br_.read(1))
                if (!read_transform(xsize, ysize))
                    return false;

        int cache_bits = 0;
        if (br_.read(1))
        {
            cache_bits = (int)br_.read(4);
            if (cache_bits < 1 || cache_bits > kMaxCacheBits)
                return false;
        }

        // Which codes code which part of the picture.
        int                   meta_bits = 0;
        int                   meta_w    = 0;
        std::vector<uint32_t> meta;
        int                   groups    = 1;
        std::vector<int>      mapping;
        if (level0 && br_.read(1))
        {
            meta_bits = (int)br_.read(3) + 2;
            meta_w = (int)subsample((uint32_t)xsize, meta_bits);
            int mw = meta_w;
            if (!stream(mw, (int)subsample((uint32_t)ysize, meta_bits), false, meta))
                return false;
            int max_group = 1;
            for (uint32_t& m : meta)
            {
                m = (m >> 8) & 0xFFFFu;
                if ((int)m + 1 > max_group)
                    max_group = (int)m + 1;
            }
            groups = max_group;
            // A file may name groups it never uses; theirs are read and
            // checked but not kept, so a hostile count costs no memory.
            if (max_group > 1000 || (size_t)max_group > (size_t)xsize * (size_t)ysize)
            {
                mapping.assign((size_t)max_group, -1);
                int used = 0;
                for (uint32_t& m : meta)
                {
                    int& g = mapping[m];
                    if (g < 0)
                        g = used++;
                    m = (uint32_t)g;
                }
                groups = used;
            }
        }
        if (br_.eos())
            return false;

        const int code_count = mapping.empty() ? groups : (int)mapping.size();
        std::vector<HGroup> hgroups((size_t)groups);
        std::vector<HCode>  tables;
        std::vector<HCode>  scratch;
        std::vector<int>    lengths;
        static const int kAlphabet[5] = { kNumLiteral + kNumLength, kNumLiteral, kNumLiteral,
                                          kNumLiteral, kNumDistance };
        for (int i = 0; i < code_count; ++i)
        {
            const bool keep = mapping.empty() || mapping[(size_t)i] >= 0;
            HGroup* g = keep ? &hgroups[(size_t)(mapping.empty() ? i : mapping[(size_t)i])] : nullptr;
            for (int j = 0; j < 5; ++j)
            {
                int alphabet = kAlphabet[j];
                if (j == 0 && cache_bits > 0)
                    alphabet += 1 << cache_bits;
                size_t at = 0;
                if (!read_code(alphabet, keep ? tables : scratch, at, lengths))
                    return false;
                if (keep)
                    g->tree[j] = at;
                else
                    scratch.clear();
            }
        }

        std::vector<uint32_t> cache(cache_bits > 0 ? (size_t)1 << cache_bits : 0, 0u);
        const int cache_shift = 32 - cache_bits;

        const int w = xsize, h = ysize;
        out.assign((size_t)w * (size_t)h, 0u);
        uint32_t* const data = out.data();
        const size_t total = out.size();
        size_t pos = 0;
        int col = 0, row = 0;
        const int len_limit   = kNumLiteral + kNumLength;
        const int cache_limit = len_limit + (cache_bits > 0 ? 1 << cache_bits : 0);
        const HCode* base = tables.data();

        auto group_at = [&](int x, int y) -> const HGroup& {
            if (meta_bits == 0)
                return hgroups[0];
            return hgroups[meta[(size_t)(y >> meta_bits) * (size_t)meta_w + (size_t)(x >> meta_bits)]];
        };
        auto remember = [&](uint32_t px) {
            if (cache_bits > 0)
                cache[(px * 0x1E35A7BDu) >> cache_shift] = px;
        };

        while (pos < total)
        {
            const HGroup& g = group_at(col, row);
            const int code = read_symbol(base + g.tree[kGreen], br_);
            if (br_.eos())
                return false;
            if (code < kNumLiteral)
            {
                const int red   = read_symbol(base + g.tree[kRed], br_);
                const int blue  = read_symbol(base + g.tree[kBlue], br_);
                const int alpha = read_symbol(base + g.tree[kAlpha], br_);
                if (br_.eos())
                    return false;
                const uint32_t px = ((uint32_t)alpha << 24) | ((uint32_t)red << 16) |
                                    ((uint32_t)code << 8) | (uint32_t)blue;
                data[pos++] = px;
                remember(px);
                if (++col >= w)
                {
                    col = 0;
                    ++row;
                }
            }
            else if (code < len_limit)
            {
                const int length = prefix_value(code - kNumLiteral);
                const int dist_symbol = read_symbol(base + g.tree[kDist], br_);
                const int dist_code = prefix_value(dist_symbol);
                const size_t dist = plane_distance(w, dist_code);
                if (br_.eos())
                    return false;
                if (pos < dist || total - pos < (size_t)length)
                    return false;
                for (int k = 0; k < length; ++k, ++pos)
                {
                    data[pos] = data[pos - dist];
                    remember(data[pos]);
                }
                col += length;
                while (col >= w)
                {
                    col -= w;
                    ++row;
                }
            }
            else if (code < cache_limit)
            {
                const uint32_t px = cache[(size_t)(code - len_limit)];
                data[pos++] = px;
                remember(px);
                if (++col >= w)
                {
                    col = 0;
                    ++row;
                }
            }
            else
            {
                return false;
            }
        }
        return !br_.eos();
    }

    // Lengths and distances share one prefix coding: a symbol, and for the
    // larger ones some extra bits.
    int prefix_value(int symbol)
    {
        if (symbol < 4)
            return symbol + 1;
        const int extra  = (symbol - 2) >> 1;
        const int offset = (2 + (symbol & 1)) << extra;
        return offset + (int)br_.read(extra) + 1;
    }

    // The first 120 distance codes name a short 2-D offset rather than a
    // distance along the row.
    static size_t plane_distance(int xsize, int code)
    {
        if (code > 120)
            return (size_t)(code - 120);
        const int d  = kCodeToPlane[code - 1];
        const int yo = d >> 4;
        const int xo = 8 - (d & 0xF);
        const int dist = yo * xsize + xo;
        return dist >= 1 ? (size_t)dist : 1u;
    }

    static void undo(const Transform& t, std::vector<uint32_t>& px)
    {
        const int w = t.xsize, h = t.ysize;
        switch (t.type)
        {
        case 0:   // predictor: modes per tile, the first row and column fixed
        {
            uint32_t* d = px.data();
            const int tiles = (int)subsample((uint32_t)w, t.bits);
            d[0] = add_pixels(d[0], 0xFF000000u);
            for (int x = 1; x < w; ++x)
                d[x] = add_pixels(d[x], d[x - 1]);
            for (int y = 1; y < h; ++y)
            {
                uint32_t* r = d + (size_t)y * w;
                const uint32_t* top = r - w;
                const uint32_t* modes = t.data.data() + (size_t)(y >> t.bits) * tiles;
                r[0] = add_pixels(r[0], top[0]);
                for (int x = 1; x < w; ++x)
                {
                    const int mode = (int)((modes[x >> t.bits] >> 8) & 0xF);
                    r[x] = add_pixels(r[x], predict(mode, r + x, top + x));
                }
            }
            break;
        }
        case 1:   // cross-colour
        {
            const int tiles = (int)subsample((uint32_t)w, t.bits);
            for (int y = 0; y < h; ++y)
            {
                uint32_t* r = px.data() + (size_t)y * w;
                const uint32_t* codes = t.data.data() + (size_t)(y >> t.bits) * tiles;
                for (int x = 0; x < w; ++x)
                {
                    const uint32_t cc = codes[x >> t.bits];
                    const int8_t g2r = (int8_t)(cc & 0xff);
                    const int8_t g2b = (int8_t)((cc >> 8) & 0xff);
                    const int8_t r2b = (int8_t)((cc >> 16) & 0xff);
                    const uint32_t argb = r[x];
                    const int8_t green = (int8_t)(argb >> 8);
                    int red  = (int)((argb >> 16) & 0xff);
                    int blue = (int)(argb & 0xff);
                    red += color_delta(g2r, green);
                    red &= 0xff;
                    blue += color_delta(g2b, green);
                    blue += color_delta(r2b, (int8_t)red);
                    blue &= 0xff;
                    r[x] = (argb & 0xFF00FF00u) | ((uint32_t)red << 16) | (uint32_t)blue;
                }
            }
            break;
        }
        case 2:   // subtract green
            for (uint32_t& p : px)
            {
                const uint32_t green = (p >> 8) & 0xff;
                uint32_t rb = (p & 0x00FF00FFu) + ((green << 16) | green);
                p = (p & 0xFF00FF00u) | (rb & 0x00FF00FFu);
            }
            break;
        case 3:   // colour indexing, unpacking bundled indices
        {
            const int packed_w = (int)subsample((uint32_t)w, t.bits);
            std::vector<uint32_t> out((size_t)w * (size_t)h);
            const int bpp   = 8 >> t.bits;
            const int per   = 1 << t.bits;
            const uint32_t m = (1u << bpp) - 1u;
            for (int y = 0; y < h; ++y)
            {
                const uint32_t* src = px.data() + (size_t)y * packed_w;
                uint32_t* dst = out.data() + (size_t)y * w;
                uint32_t packed = 0;
                for (int x = 0; x < w; ++x)
                {
                    if ((x & (per - 1)) == 0)
                        packed = (*src++ >> 8) & 0xff;
                    dst[x] = t.data[(size_t)(packed & m)];
                    packed >>= bpp;
                }
            }
            px.swap(out);
            break;
        }
        }
    }
};

//=============================================================================
// VP8: the lossy codec
//=============================================================================

// RFC 6386's boolean entropy decoder.
struct BoolReader
{
    const uint8_t* p       = nullptr;
    const uint8_t* end     = nullptr;
    uint32_t       value   = 0;
    uint32_t       range   = 255;
    int            count   = 0;
    size_t         overrun = 0;

    uint8_t next_byte()
    {
        if (p < end)
            return *p++;
        ++overrun;
        return 0;
    }

    void init(const uint8_t* d, size_t n)
    {
        p = d;
        end = d + n;
        overrun = 0;
        value = ((uint32_t)next_byte() << 8);
        value |= next_byte();
        range = 255;
        count = 0;
    }

    int bit(int prob)
    {
        const uint32_t split = 1u + (((range - 1u) * (uint32_t)prob) >> 8);
        const uint32_t big   = split << 8;
        int r;
        if (value >= big)
        {
            r = 1;
            range -= split;
            value -= big;
        }
        else
        {
            r = 0;
            range = split;
        }
        while (range < 128)
        {
            value <<= 1;
            range <<= 1;
            if (++count == 8)
            {
                count = 0;
                value |= next_byte();
            }
        }
        return r;
    }

    int literal(int bits)
    {
        int v = 0;
        while (bits-- > 0)
            v |= bit(0x80) << bits;
        return v;
    }

    int signed_literal(int bits)
    {
        const int v = literal(bits);
        return bit(0x80) ? -v : v;
    }

    int flag() { return bit(0x80); }

    // A stream read far past its end is a file cut short, not one whose last
    // byte happened to be needed early.
    bool truncated() const { return overrun > 8; }
};

enum
{
    B_DC = 0, B_TM, B_VE, B_HE, B_RD, B_VR, B_LD, B_VL, B_HD, B_HU,
    DC_NOTOP = 4, DC_NOLEFT = 5, DC_NOTOPLEFT = 6
};

constexpr int BPS    = 32;
constexpr int Y_OFF  = BPS * 1 + 8;
constexpr int U_OFF  = Y_OFF + BPS * 16 + BPS;
constexpr int V_OFF  = U_OFF + 16;
constexpr int WS_SIZE = BPS * 17 + BPS * 9;

const uint8_t kBands[17] = { 0, 1, 2, 3, 6, 4, 5, 6, 6, 6, 6, 6, 6, 6, 6, 7, 0 };
const uint8_t kZigzag[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };
const uint8_t kCat3[] = { 173, 148, 140, 0 };
const uint8_t kCat4[] = { 176, 155, 140, 135, 0 };
const uint8_t kCat5[] = { 180, 157, 141, 134, 130, 0 };
const uint8_t kCat6[] = { 254, 254, 243, 230, 196, 177, 153, 140, 133, 130, 129, 0 };
const uint8_t* const kCat3456[] = { kCat3, kCat4, kCat5, kCat6 };

inline uint8_t clip8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
inline int sclip1(int v) { return v < -128 ? -128 : v > 127 ? 127 : v; }   // [-1020,1020] -> [-128,127]
inline int sclip2(int v) { return v < -16 ? -16 : v > 15 ? 15 : v; }      // [-112,112] -> [-16,15]

//----------------------------------------------------------------------------
// Prediction (paragraph 12), in the 32-byte-stride work area libwebp uses,
// whose borders are exactly what the format says the edges of the picture
// read as.
//----------------------------------------------------------------------------

#define DST(x, y) dst[(x) + (y) * BPS]
#define AVG3(a, b, c) ((uint8_t)(((a) + 2 * (b) + (c) + 2) >> 2))
#define AVG2(a, b) (((a) + (b) + 1) >> 1)

void true_motion(uint8_t* dst, int size)
{
    const uint8_t* top = dst - BPS;
    const int tl = top[-1];
    for (int y = 0; y < size; ++y)
    {
        const int left = dst[-1];
        for (int x = 0; x < size; ++x)
            dst[x] = clip8(top[x] + left - tl);
        dst += BPS;
    }
}

void fill(uint8_t* dst, int size, int v)
{
    for (int j = 0; j < size; ++j)
        memset(dst + j * BPS, v, (size_t)size);
}

void predict16(uint8_t* dst, int mode)
{
    switch (mode)
    {
    case B_DC:
    {
        int dc = 16;
        for (int j = 0; j < 16; ++j)
            dc += dst[-1 + j * BPS] + dst[j - BPS];
        fill(dst, 16, dc >> 5);
        break;
    }
    case B_TM: true_motion(dst, 16); break;
    case B_VE:
        for (int j = 0; j < 16; ++j)
            memcpy(dst + j * BPS, dst - BPS, 16);
        break;
    case B_HE:
        for (int j = 0; j < 16; ++j)
            memset(dst + j * BPS, dst[j * BPS - 1], 16);
        break;
    case DC_NOTOP:
    {
        int dc = 8;
        for (int j = 0; j < 16; ++j)
            dc += dst[-1 + j * BPS];
        fill(dst, 16, dc >> 4);
        break;
    }
    case DC_NOLEFT:
    {
        int dc = 8;
        for (int i = 0; i < 16; ++i)
            dc += dst[i - BPS];
        fill(dst, 16, dc >> 4);
        break;
    }
    default:   // DC_NOTOPLEFT
        fill(dst, 16, 0x80);
        break;
    }
}

void predict8(uint8_t* dst, int mode)
{
    switch (mode)
    {
    case B_DC:
    {
        int dc = 8;
        for (int i = 0; i < 8; ++i)
            dc += dst[i - BPS] + dst[-1 + i * BPS];
        fill(dst, 8, dc >> 4);
        break;
    }
    case B_TM: true_motion(dst, 8); break;
    case B_VE:
        for (int j = 0; j < 8; ++j)
            memcpy(dst + j * BPS, dst - BPS, 8);
        break;
    case B_HE:
        for (int j = 0; j < 8; ++j)
            memset(dst + j * BPS, dst[j * BPS - 1], 8);
        break;
    case DC_NOTOP:
    {
        int dc = 4;
        for (int i = 0; i < 8; ++i)
            dc += dst[-1 + i * BPS];
        fill(dst, 8, dc >> 3);
        break;
    }
    case DC_NOLEFT:
    {
        int dc = 4;
        for (int i = 0; i < 8; ++i)
            dc += dst[i - BPS];
        fill(dst, 8, dc >> 3);
        break;
    }
    default:
        fill(dst, 8, 0x80);
        break;
    }
}

void predict4(uint8_t* dst, int mode)
{
    const uint8_t* top = dst - BPS;
    switch (mode)
    {
    case B_DC:
    {
        uint32_t dc = 4;
        for (int i = 0; i < 4; ++i)
            dc += dst[i - BPS] + dst[-1 + i * BPS];
        dc >>= 3;
        for (int i = 0; i < 4; ++i)
            memset(dst + i * BPS, (int)dc, 4);
        break;
    }
    case B_TM: true_motion(dst, 4); break;
    case B_VE:
    {
        const uint8_t vals[4] = { AVG3(top[-1], top[0], top[1]), AVG3(top[0], top[1], top[2]),
                                  AVG3(top[1], top[2], top[3]), AVG3(top[2], top[3], top[4]) };
        for (int i = 0; i < 4; ++i)
            memcpy(dst + i * BPS, vals, 4);
        break;
    }
    case B_HE:
    {
        const int A = dst[-1 - BPS], B = dst[-1], C = dst[-1 + BPS];
        const int D = dst[-1 + 2 * BPS], E = dst[-1 + 3 * BPS];
        memset(dst + 0 * BPS, AVG3(A, B, C), 4);
        memset(dst + 1 * BPS, AVG3(B, C, D), 4);
        memset(dst + 2 * BPS, AVG3(C, D, E), 4);
        memset(dst + 3 * BPS, AVG3(D, E, E), 4);
        break;
    }
    case B_RD:
    {
        const int I = dst[-1 + 0 * BPS], J = dst[-1 + 1 * BPS], K = dst[-1 + 2 * BPS];
        const int L = dst[-1 + 3 * BPS], X = dst[-1 - BPS];
        const int A = top[0], B = top[1], C = top[2], D = top[3];
        DST(0, 3) = AVG3(J, K, L);
        DST(1, 3) = DST(0, 2) = AVG3(I, J, K);
        DST(2, 3) = DST(1, 2) = DST(0, 1) = AVG3(X, I, J);
        DST(3, 3) = DST(2, 2) = DST(1, 1) = DST(0, 0) = AVG3(A, X, I);
        DST(3, 2) = DST(2, 1) = DST(1, 0) = AVG3(B, A, X);
        DST(3, 1) = DST(2, 0) = AVG3(C, B, A);
        DST(3, 0) = AVG3(D, C, B);
        break;
    }
    case B_LD:
    {
        const int A = top[0], B = top[1], C = top[2], D = top[3];
        const int E = top[4], F = top[5], G = top[6], H = top[7];
        DST(0, 0) = AVG3(A, B, C);
        DST(1, 0) = DST(0, 1) = AVG3(B, C, D);
        DST(2, 0) = DST(1, 1) = DST(0, 2) = AVG3(C, D, E);
        DST(3, 0) = DST(2, 1) = DST(1, 2) = DST(0, 3) = AVG3(D, E, F);
        DST(3, 1) = DST(2, 2) = DST(1, 3) = AVG3(E, F, G);
        DST(3, 2) = DST(2, 3) = AVG3(F, G, H);
        DST(3, 3) = AVG3(G, H, H);
        break;
    }
    case B_VR:
    {
        const int I = dst[-1 + 0 * BPS], J = dst[-1 + 1 * BPS], K = dst[-1 + 2 * BPS];
        const int X = dst[-1 - BPS];
        const int A = top[0], B = top[1], C = top[2], D = top[3];
        DST(0, 0) = DST(1, 2) = (uint8_t)AVG2(X, A);
        DST(1, 0) = DST(2, 2) = (uint8_t)AVG2(A, B);
        DST(2, 0) = DST(3, 2) = (uint8_t)AVG2(B, C);
        DST(3, 0) = (uint8_t)AVG2(C, D);
        DST(0, 3) = AVG3(K, J, I);
        DST(0, 2) = AVG3(J, I, X);
        DST(0, 1) = DST(1, 3) = AVG3(I, X, A);
        DST(1, 1) = DST(2, 3) = AVG3(X, A, B);
        DST(2, 1) = DST(3, 3) = AVG3(A, B, C);
        DST(3, 1) = AVG3(B, C, D);
        break;
    }
    case B_VL:
    {
        const int A = top[0], B = top[1], C = top[2], D = top[3];
        const int E = top[4], F = top[5], G = top[6], H = top[7];
        DST(0, 0) = (uint8_t)AVG2(A, B);
        DST(1, 0) = DST(0, 2) = (uint8_t)AVG2(B, C);
        DST(2, 0) = DST(1, 2) = (uint8_t)AVG2(C, D);
        DST(3, 0) = DST(2, 2) = (uint8_t)AVG2(D, E);
        DST(0, 1) = AVG3(A, B, C);
        DST(1, 1) = DST(0, 3) = AVG3(B, C, D);
        DST(2, 1) = DST(1, 3) = AVG3(C, D, E);
        DST(3, 1) = DST(2, 3) = AVG3(D, E, F);
        DST(3, 2) = AVG3(E, F, G);
        DST(3, 3) = AVG3(F, G, H);
        break;
    }
    case B_HU:
    {
        const int I = dst[-1 + 0 * BPS], J = dst[-1 + 1 * BPS], K = dst[-1 + 2 * BPS];
        const int L = dst[-1 + 3 * BPS];
        DST(0, 0) = (uint8_t)AVG2(I, J);
        DST(2, 0) = DST(0, 1) = (uint8_t)AVG2(J, K);
        DST(2, 1) = DST(0, 2) = (uint8_t)AVG2(K, L);
        DST(1, 0) = AVG3(I, J, K);
        DST(3, 0) = DST(1, 1) = AVG3(J, K, L);
        DST(3, 1) = DST(1, 2) = AVG3(K, L, L);
        DST(3, 2) = DST(2, 2) = DST(0, 3) = DST(1, 3) = DST(2, 3) = DST(3, 3) = (uint8_t)L;
        break;
    }
    default:   // B_HD
    {
        const int I = dst[-1 + 0 * BPS], J = dst[-1 + 1 * BPS], K = dst[-1 + 2 * BPS];
        const int L = dst[-1 + 3 * BPS], X = dst[-1 - BPS];
        const int A = top[0], B = top[1], C = top[2];
        DST(0, 0) = DST(2, 1) = (uint8_t)AVG2(I, X);
        DST(0, 1) = DST(2, 2) = (uint8_t)AVG2(J, I);
        DST(0, 2) = DST(2, 3) = (uint8_t)AVG2(K, J);
        DST(0, 3) = (uint8_t)AVG2(L, K);
        DST(3, 0) = AVG3(A, B, C);
        DST(2, 0) = AVG3(X, A, B);
        DST(1, 0) = DST(3, 1) = AVG3(I, X, A);
        DST(1, 1) = DST(3, 2) = AVG3(J, I, X);
        DST(1, 2) = DST(3, 3) = AVG3(K, J, I);
        DST(1, 3) = AVG3(L, K, J);
        break;
    }
    }
}

#undef DST
#undef AVG3
#undef AVG2

//----------------------------------------------------------------------------
// The inverse transforms (paragraph 14)
//----------------------------------------------------------------------------

inline int mul1(int a) { return ((a * 20091) >> 16) + a; }
inline int mul2(int a) { return (a * 35468) >> 16; }

// Adds the 4x4 inverse DCT of `in` to the block at `dst`.
void transform(const int16_t* in, uint8_t* dst)
{
    int C[16];
    int* tmp = C;
    for (int i = 0; i < 4; ++i)
    {
        const int a = in[0] + in[8];
        const int b = in[0] - in[8];
        const int c = mul2(in[4]) - mul1(in[12]);
        const int d = mul1(in[4]) + mul2(in[12]);
        tmp[0] = a + d;
        tmp[1] = b + c;
        tmp[2] = b - c;
        tmp[3] = a - d;
        tmp += 4;
        ++in;
    }
    tmp = C;
    for (int i = 0; i < 4; ++i)
    {
        const int dc = tmp[0] + 4;
        const int a = dc + tmp[8];
        const int b = dc - tmp[8];
        const int c = mul2(tmp[4]) - mul1(tmp[12]);
        const int d = mul1(tmp[4]) + mul2(tmp[12]);
        dst[0] = clip8(dst[0] + ((a + d) >> 3));
        dst[1] = clip8(dst[1] + ((b + c) >> 3));
        dst[2] = clip8(dst[2] + ((b - c) >> 3));
        dst[3] = clip8(dst[3] + ((a - d) >> 3));
        ++tmp;
        dst += BPS;
    }
}

// The Walsh-Hadamard transform of a 16x16 block's second-order DC block, into
// the DC of each of its sixteen 4x4 blocks.
void transform_wht(const int16_t* in, int16_t* out)
{
    int tmp[16];
    for (int i = 0; i < 4; ++i)
    {
        const int a0 = in[0 + i] + in[12 + i];
        const int a1 = in[4 + i] + in[8 + i];
        const int a2 = in[4 + i] - in[8 + i];
        const int a3 = in[0 + i] - in[12 + i];
        tmp[0 + i]  = a0 + a1;
        tmp[8 + i]  = a0 - a1;
        tmp[4 + i]  = a3 + a2;
        tmp[12 + i] = a3 - a2;
    }
    for (int i = 0; i < 4; ++i)
    {
        const int dc = tmp[0 + i * 4] + 3;
        const int a0 = dc + tmp[3 + i * 4];
        const int a1 = tmp[1 + i * 4] + tmp[2 + i * 4];
        const int a2 = tmp[1 + i * 4] - tmp[2 + i * 4];
        const int a3 = dc - tmp[3 + i * 4];
        out[0]  = (int16_t)((a0 + a1) >> 3);
        out[16] = (int16_t)((a3 + a2) >> 3);
        out[32] = (int16_t)((a0 - a1) >> 3);
        out[48] = (int16_t)((a3 - a2) >> 3);
        out += 64;
    }
}

//----------------------------------------------------------------------------
// The loop filter (paragraph 15)
//----------------------------------------------------------------------------

inline void filter2(uint8_t* p, int step)
{
    const int p1 = p[-2 * step], p0 = p[-step], q0 = p[0], q1 = p[step];
    const int a  = 3 * (q0 - p0) + sclip1(p1 - q1);
    const int a1 = sclip2((a + 4) >> 3);
    const int a2 = sclip2((a + 3) >> 3);
    p[-step] = clip8(p0 + a2);
    p[0]     = clip8(q0 - a1);
}

inline void filter4(uint8_t* p, int step)
{
    const int p1 = p[-2 * step], p0 = p[-step], q0 = p[0], q1 = p[step];
    const int a  = 3 * (q0 - p0);
    const int a1 = sclip2((a + 4) >> 3);
    const int a2 = sclip2((a + 3) >> 3);
    const int a3 = (a1 + 1) >> 1;
    p[-2 * step] = clip8(p1 + a3);
    p[-step]     = clip8(p0 + a2);
    p[0]         = clip8(q0 - a1);
    p[step]      = clip8(q1 - a3);
}

inline void filter6(uint8_t* p, int step)
{
    const int p2 = p[-3 * step], p1 = p[-2 * step], p0 = p[-step];
    const int q0 = p[0], q1 = p[step], q2 = p[2 * step];
    const int a  = sclip1(3 * (q0 - p0) + sclip1(p1 - q1));
    const int a1 = (27 * a + 63) >> 7;
    const int a2 = (18 * a + 63) >> 7;
    const int a3 = (9 * a + 63) >> 7;
    p[-3 * step] = clip8(p2 + a3);
    p[-2 * step] = clip8(p1 + a2);
    p[-step]     = clip8(p0 + a1);
    p[0]         = clip8(q0 - a1);
    p[step]      = clip8(q1 - a2);
    p[2 * step]  = clip8(q2 - a3);
}

inline bool hev(const uint8_t* p, int step, int thresh)
{
    const int p1 = p[-2 * step], p0 = p[-step], q0 = p[0], q1 = p[step];
    return abs_i(p1 - p0) > thresh || abs_i(q1 - q0) > thresh;
}

inline bool needs_filter(const uint8_t* p, int step, int t)
{
    const int p1 = p[-2 * step], p0 = p[-step], q0 = p[0], q1 = p[step];
    return 4 * abs_i(p0 - q0) + abs_i(p1 - q1) <= t;
}

inline bool needs_filter2(const uint8_t* p, int step, int t, int it)
{
    const int p3 = p[-4 * step], p2 = p[-3 * step], p1 = p[-2 * step];
    const int p0 = p[-step], q0 = p[0];
    const int q1 = p[step], q2 = p[2 * step], q3 = p[3 * step];
    if (4 * abs_i(p0 - q0) + abs_i(p1 - q1) > t)
        return false;
    return abs_i(p3 - p2) <= it && abs_i(p2 - p1) <= it && abs_i(p1 - p0) <= it &&
           abs_i(q3 - q2) <= it && abs_i(q2 - q1) <= it && abs_i(q1 - q0) <= it;
}

void simple_filter(uint8_t* p, int hstride, int vstride, int thresh)
{
    const int t2 = 2 * thresh + 1;
    for (int i = 0; i < 16; ++i, p += vstride)
        if (needs_filter(p, hstride, t2))
            filter2(p, hstride);
}

// Across a macroblock edge (six pixels touched) or an inner one (four).
void edge_filter(uint8_t* p, int hstride, int vstride, int size, int thresh, int ithresh,
                 int hev_t, bool inner)
{
    const int t2 = 2 * thresh + 1;
    while (size-- > 0)
    {
        if (needs_filter2(p, hstride, t2, ithresh))
        {
            if (hev(p, hstride, hev_t))
                filter2(p, hstride);
            else if (inner)
                filter4(p, hstride);
            else
                filter6(p, hstride);
        }
        p += vstride;
    }
}

//----------------------------------------------------------------------------
// The decoder
//----------------------------------------------------------------------------

// A decoded VP8 picture: its planes, macroblock-aligned.
struct Planes
{
    int width = 0, height = 0;
    int y_stride = 0, uv_stride = 0;
    std::vector<uint8_t> y, u, v;
};

class Lossy
{
public:
    bool decode(const uint8_t* data, size_t size, Planes& out, std::string& error)
    {
        if (!headers(data, size, error))
            return false;
        return frame(out, error);
    }

    // The picture's size from its first ten bytes: what webp_info() reads.
    static bool size_of(const uint8_t* d, size_t n, int& w, int& h)
    {
        if (n < 10 || (d[0] & 1) || d[3] != 0x9D || d[4] != 0x01 || d[5] != 0x2A)
            return false;
        w = (int)(le16(d + 6) & 0x3FFF);
        h = (int)(le16(d + 8) & 0x3FFF);
        return w > 0 && h > 0;
    }

private:
    struct Quant
    {
        int y1[2] = {}, y2[2] = {}, uv[2] = {};
    };
    struct FInfo
    {
        int limit = 0, ilevel = 0, hev = 0;
    };
    struct Top
    {
        uint8_t y[16], u[8], v[8];
    };

    int width_ = 0, height_ = 0, mb_w_ = 0, mb_h_ = 0;

    bool use_segment_ = false, update_map_ = false, absolute_delta_ = true;
    int  seg_quant_[4] = {}, seg_filter_[4] = {};
    uint8_t seg_probs_[3] = { 255, 255, 255 };

    bool simple_ = false;
    int  level_ = 0, sharpness_ = 0;
    bool use_lf_delta_ = false;
    int  ref_lf_delta_[4] = {}, mode_lf_delta_[4] = {};
    int  filter_type_ = 0;

    BoolReader br_;
    BoolReader parts_[8];
    int        num_parts_ = 1;

    Quant   dqm_[4];
    uint8_t probs_[4][8][3][11];
    bool    use_skip_ = false;
    int     skip_p_ = 0;
    FInfo   fstr_[4][2];

    bool headers(const uint8_t* buf, size_t size, std::string& error)
    {
        if (size < 10)
        {
            error = "a lossy WebP cut short";
            return false;
        }
        const uint32_t bits = le24(buf);
        const bool key = !(bits & 1);
        const int profile = (int)((bits >> 1) & 7);
        const bool show = ((bits >> 4) & 1) != 0;
        const uint32_t part0 = bits >> 5;
        if (!key)
        {
            error = "a lossy WebP that is not a key frame";
            return false;
        }
        if (profile > 3 || !show)
        {
            error = "a lossy WebP with a frame header DIL cannot read";
            return false;
        }
        if (buf[3] != 0x9D || buf[4] != 0x01 || buf[5] != 0x2A)
        {
            error = "a lossy WebP without its start code";
            return false;
        }
        width_  = (int)(le16(buf + 6) & 0x3FFF);
        height_ = (int)(le16(buf + 8) & 0x3FFF);
        if (width_ <= 0 || height_ <= 0)
        {
            error = "a lossy WebP with no size";
            return false;
        }
        if ((size_t)width_ * (size_t)height_ > kMaxPixels)
        {
            error = "a WebP too large to decode";
            return false;
        }
        mb_w_ = (width_ + 15) >> 4;
        mb_h_ = (height_ + 15) >> 4;
        buf += 10;
        size -= 10;
        if (part0 > size)
        {
            error = "a lossy WebP whose first partition is cut short";
            return false;
        }
        br_.init(buf, part0);
        buf += part0;
        size -= part0;

        br_.flag();   // colour space
        br_.flag();   // clamping type

        // Segments (paragraph 9.3).
        use_segment_ = br_.flag() != 0;
        if (use_segment_)
        {
            update_map_ = br_.flag() != 0;
            if (br_.flag())
            {
                absolute_delta_ = br_.flag() != 0;
                for (int s = 0; s < 4; ++s)
                    seg_quant_[s] = br_.flag() ? br_.signed_literal(7) : 0;
                for (int s = 0; s < 4; ++s)
                    seg_filter_[s] = br_.flag() ? br_.signed_literal(6) : 0;
            }
            if (update_map_)
                for (int s = 0; s < 3; ++s)
                    seg_probs_[s] = (uint8_t)(br_.flag() ? br_.literal(8) : 255);
        }
        else
        {
            update_map_ = false;
        }

        // The loop filter (paragraph 9.4).
        simple_    = br_.flag() != 0;
        level_     = br_.literal(6);
        sharpness_ = br_.literal(3);
        use_lf_delta_ = br_.flag() != 0;
        if (use_lf_delta_ && br_.flag())
        {
            for (int i = 0; i < 4; ++i)
                if (br_.flag())
                    ref_lf_delta_[i] = br_.signed_literal(6);
            for (int i = 0; i < 4; ++i)
                if (br_.flag())
                    mode_lf_delta_[i] = br_.signed_literal(6);
        }
        filter_type_ = level_ == 0 ? 0 : simple_ ? 1 : 2;

        // The token partitions (paragraph 9.5).
        num_parts_ = 1 << br_.literal(2);
        {
            const size_t last = (size_t)num_parts_ - 1;
            if (size < 3 * last)
            {
                error = "a lossy WebP whose partitions are cut short";
                return false;
            }
            const uint8_t* sz = buf;
            const uint8_t* start = buf + last * 3;
            size_t left = size - last * 3;
            for (size_t p = 0; p < last; ++p)
            {
                size_t psize = le24(sz);
                if (psize > left)
                    psize = left;
                parts_[p].init(start, psize);
                start += psize;
                left -= psize;
                sz += 3;
            }
            parts_[last].init(start, left);
            if (left == 0)
            {
                error = "a lossy WebP with no picture data";
                return false;
            }
        }

        // Quantisers (paragraph 9.6).
        {
            const int base_q0 = br_.literal(7);
            const int dqy1_dc = br_.flag() ? br_.signed_literal(4) : 0;
            const int dqy2_dc = br_.flag() ? br_.signed_literal(4) : 0;
            const int dqy2_ac = br_.flag() ? br_.signed_literal(4) : 0;
            const int dquv_dc = br_.flag() ? br_.signed_literal(4) : 0;
            const int dquv_ac = br_.flag() ? br_.signed_literal(4) : 0;
            auto clip = [](int v, int m) { return v < 0 ? 0 : v > m ? m : v; };
            for (int i = 0; i < 4; ++i)
            {
                int q;
                if (use_segment_)
                {
                    q = seg_quant_[i];
                    if (!absolute_delta_)
                        q += base_q0;
                }
                else if (i > 0)
                {
                    dqm_[i] = dqm_[0];
                    continue;
                }
                else
                {
                    q = base_q0;
                }
                Quant& m = dqm_[i];
                m.y1[0] = kDcTable[clip(q + dqy1_dc, 127)];
                m.y1[1] = kAcTable[clip(q, 127)];
                m.y2[0] = kDcTable[clip(q + dqy2_dc, 127)] * 2;
                m.y2[1] = (kAcTable[clip(q + dqy2_ac, 127)] * 101581) >> 16;
                if (m.y2[1] < 8)
                    m.y2[1] = 8;
                m.uv[0] = kDcTable[clip(q + dquv_dc, 117)];
                m.uv[1] = kAcTable[clip(q + dquv_ac, 127)];
            }
        }

        br_.flag();   // refresh the probabilities: a still has nothing to keep them for

        // Token probabilities (paragraph 13.4).
        for (int t = 0; t < 4; ++t)
            for (int b = 0; b < 8; ++b)
                for (int c = 0; c < 3; ++c)
                    for (int p = 0; p < 11; ++p)
                        probs_[t][b][c][p] = (uint8_t)(br_.bit(kCoeffsUpdateProba[t][b][c][p])
                                                           ? br_.literal(8)
                                                           : kCoeffsProba0[t][b][c][p]);
        use_skip_ = br_.flag() != 0;
        if (use_skip_)
            skip_p_ = br_.literal(8);

        // Filter strengths per segment and per kind of macroblock.
        if (filter_type_ > 0)
            for (int s = 0; s < 4; ++s)
            {
                int base = level_;
                if (use_segment_)
                {
                    base = seg_filter_[s];
                    if (!absolute_delta_)
                        base += level_;
                }
                for (int i4 = 0; i4 <= 1; ++i4)
                {
                    FInfo& f = fstr_[s][i4];
                    int level = base;
                    if (use_lf_delta_)
                    {
                        level += ref_lf_delta_[0];
                        if (i4)
                            level += mode_lf_delta_[0];
                    }
                    level = level < 0 ? 0 : level > 63 ? 63 : level;
                    if (level > 0)
                    {
                        int ilevel = level;
                        if (sharpness_ > 0)
                        {
                            ilevel >>= sharpness_ > 4 ? 2 : 1;
                            if (ilevel > 9 - sharpness_)
                                ilevel = 9 - sharpness_;
                        }
                        if (ilevel < 1)
                            ilevel = 1;
                        f.ilevel = ilevel;
                        f.limit  = 2 * level + ilevel;
                        f.hev    = level >= 40 ? 2 : level >= 15 ? 1 : 0;
                    }
                    else
                    {
                        f.limit = 0;
                    }
                }
            }
        if (br_.truncated())
        {
            error = "a lossy WebP whose header is cut short";
            return false;
        }
        return true;
    }

    int large_value(BoolReader& br, const uint8_t* p)
    {
        int v;
        if (!br.bit(p[3]))
        {
            if (!br.bit(p[4]))
                v = 2;
            else
                v = 3 + br.bit(p[5]);
        }
        else if (!br.bit(p[6]))
        {
            if (!br.bit(p[7]))
                v = 5 + br.bit(159);
            else
            {
                v = 7 + 2 * br.bit(165);
                v += br.bit(145);
            }
        }
        else
        {
            const int bit1 = br.bit(p[8]);
            const int bit0 = br.bit(p[9 + bit1]);
            const int cat  = 2 * bit1 + bit0;
            v = 0;
            for (const uint8_t* tab = kCat3456[cat]; *tab; ++tab)
                v += v + br.bit(*tab);
            v += 3 + (8 << cat);
        }
        return v;
    }

    // One block's coefficients, from position `n` on. Returns one past the
    // last coefficient that was not zero.
    int coeffs(BoolReader& br, int type, int ctx, const int dq[2], int n, int16_t* out)
    {
        const uint8_t* p = probs_[type][kBands[n]][ctx];
        for (; n < 16; ++n)
        {
            if (!br.bit(p[0]))
                return n;
            while (!br.bit(p[1]))
            {
                ++n;
                if (n == 16)
                    return 16;
                p = probs_[type][kBands[n]][0];
            }
            int v;
            const int nb = kBands[n + 1];
            if (!br.bit(p[2]))
            {
                v = 1;
                p = probs_[type][nb][1];
            }
            else
            {
                v = large_value(br, p);
                p = probs_[type][nb][2];
            }
            const int s = br.bit(0x80) ? -v : v;
            out[kZigzag[n]] = (int16_t)(s * dq[n > 0]);
        }
        return 16;
    }

    static int nz_code(int nz, bool dc_nz) { return nz > 3 ? 3 : nz > 1 ? 2 : (dc_nz ? 1 : 0); }

    bool frame(Planes& out, std::string& error)
    {
        out.width     = width_;
        out.height    = height_;
        out.y_stride  = mb_w_ * 16;
        out.uv_stride = mb_w_ * 8;
        out.y.assign((size_t)out.y_stride * (size_t)(mb_h_ * 16), 0);
        out.u.assign((size_t)out.uv_stride * (size_t)(mb_h_ * 8), 0);
        out.v.assign((size_t)out.uv_stride * (size_t)(mb_h_ * 8), 0);

        std::vector<uint8_t> intra_t((size_t)mb_w_ * 4, B_DC);
        uint8_t intra_l[4];

        // Which of the neighbouring blocks had coefficients: the context the
        // next block's first token is read in.
        struct Nz
        {
            uint8_t y[4] = {}, u[2] = {}, v[2] = {}, dc = 0;
        };
        std::vector<Nz> top_nz((size_t)mb_w_);
        Nz left_nz;

        std::vector<Top> top((size_t)mb_w_);
        std::vector<FInfo> finfo((size_t)mb_w_ * (size_t)mb_h_);
        std::vector<uint8_t> finner((size_t)mb_w_ * (size_t)mb_h_, 0);

        uint8_t ws[WS_SIZE];
        memset(ws, 0, sizeof(ws));
        uint8_t* const y_dst = ws + Y_OFF;
        uint8_t* const u_dst = ws + U_OFF;
        uint8_t* const v_dst = ws + V_OFF;

        int16_t coeffs_buf[384];
        uint8_t imodes[16];
        int     codes_y[16];
        int     codes_u[4], codes_v[4];

        for (int mb_y = 0; mb_y < mb_h_; ++mb_y)
        {
            BoolReader& tokens = parts_[mb_y & (num_parts_ - 1)];
            memset(intra_l, B_DC, sizeof(intra_l));
            left_nz = Nz();

            // The left edge of the row, and the top one for the first row.
            for (int j = 0; j < 16; ++j)
                y_dst[j * BPS - 1] = 129;
            for (int j = 0; j < 8; ++j)
            {
                u_dst[j * BPS - 1] = 129;
                v_dst[j * BPS - 1] = 129;
            }
            if (mb_y > 0)
            {
                y_dst[-1 - BPS] = u_dst[-1 - BPS] = v_dst[-1 - BPS] = 129;
            }
            else
            {
                memset(y_dst - BPS - 1, 127, 16 + 4 + 1);
                memset(u_dst - BPS - 1, 127, 8 + 1);
                memset(v_dst - BPS - 1, 127, 8 + 1);
            }

            for (int mb_x = 0; mb_x < mb_w_; ++mb_x)
            {
                // Modes (paragraph 11), from the first partition.
                int segment = 0;
                if (update_map_)
                    segment = !br_.bit(seg_probs_[0]) ? br_.bit(seg_probs_[1])
                                                     : br_.bit(seg_probs_[2]) + 2;
                const bool skip_flag = use_skip_ ? br_.bit(skip_p_) != 0 : false;
                const bool is_i4 = !br_.bit(145);
                uint8_t* const tmodes = &intra_t[(size_t)mb_x * 4];
                int ymode = 0;
                if (!is_i4)
                {
                    ymode = br_.bit(156) ? (br_.bit(128) ? B_TM : B_HE)
                                         : (br_.bit(163) ? B_VE : B_DC);
                    memset(tmodes, ymode, 4);
                    memset(intra_l, ymode, 4);
                }
                else
                {
                    for (int y = 0; y < 4; ++y)
                    {
                        int m = intra_l[y];
                        for (int x = 0; x < 4; ++x)
                        {
                            const uint8_t* prob = kBModesProba[tmodes[x]][m];
                            m = !br_.bit(prob[0]) ? B_DC
                              : !br_.bit(prob[1]) ? B_TM
                              : !br_.bit(prob[2]) ? B_VE
                              : !br_.bit(prob[3])
                                    ? (!br_.bit(prob[4]) ? B_HE : (!br_.bit(prob[5]) ? B_RD : B_VR))
                                    : (!br_.bit(prob[6]) ? B_LD
                                       : (!br_.bit(prob[7]) ? B_VL
                                          : (!br_.bit(prob[8]) ? B_HD : B_HU)));
                            tmodes[x] = (uint8_t)m;
                            imodes[y * 4 + x] = (uint8_t)m;
                        }
                        intra_l[y] = (uint8_t)m;
                    }
                }
                const int uvmode = !br_.bit(142) ? B_DC
                                 : !br_.bit(114) ? B_VE
                                 : br_.bit(183) ? B_TM : B_HE;

                // Residuals (paragraph 13), from this row's token partition.
                Nz& tnz = top_nz[(size_t)mb_x];
                bool no_coeffs = true;
                memset(coeffs_buf, 0, sizeof(coeffs_buf));
                for (int i = 0; i < 16; ++i)
                    codes_y[i] = 0;
                for (int i = 0; i < 4; ++i)
                    codes_u[i] = codes_v[i] = 0;
                if (!skip_flag)
                {
                    const Quant& q = dqm_[segment];
                    int16_t* dst = coeffs_buf;
                    int first;
                    int ac_type;
                    if (!is_i4)
                    {
                        int16_t dc[16] = {};
                        const int ctx = tnz.dc + left_nz.dc;
                        const int nz = coeffs(tokens, 1, ctx, q.y2, 0, dc);
                        tnz.dc = left_nz.dc = (uint8_t)(nz > 0);
                        if (nz > 1)
                            transform_wht(dc, dst);
                        else
                        {
                            const int dc0 = (dc[0] + 3) >> 3;
                            for (int i = 0; i < 16 * 16; i += 16)
                                dst[i] = (int16_t)dc0;
                        }
                        first = 1;
                        ac_type = 0;
                    }
                    else
                    {
                        first = 0;
                        ac_type = 3;
                    }
                    for (int y = 0; y < 4; ++y)
                        for (int x = 0; x < 4; ++x)
                        {
                            const int ctx = left_nz.y[y] + tnz.y[x];
                            const int nz = coeffs(tokens, ac_type, ctx, q.y1, first, dst);
                            const uint8_t f = (uint8_t)(nz > first);
                            left_nz.y[y] = tnz.y[x] = f;
                            codes_y[y * 4 + x] = nz_code(nz, dst[0] != 0);
                            if (codes_y[y * 4 + x])
                                no_coeffs = false;
                            dst += 16;
                        }
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        uint8_t* tn = ch == 0 ? tnz.u : tnz.v;
                        uint8_t* ln = ch == 0 ? left_nz.u : left_nz.v;
                        int* codes = ch == 0 ? codes_u : codes_v;
                        for (int y = 0; y < 2; ++y)
                            for (int x = 0; x < 2; ++x)
                            {
                                const int ctx = ln[y] + tn[x];
                                const int nz = coeffs(tokens, 2, ctx, q.uv, 0, dst);
                                const uint8_t f = (uint8_t)(nz > 0);
                                ln[y] = tn[x] = f;
                                codes[y * 2 + x] = nz_code(nz, dst[0] != 0);
                                if (codes[y * 2 + x])
                                    no_coeffs = false;
                                dst += 16;
                            }
                    }
                }
                else
                {
                    for (int i = 0; i < 4; ++i)
                        left_nz.y[i] = tnz.y[i] = 0;
                    for (int i = 0; i < 2; ++i)
                        left_nz.u[i] = tnz.u[i] = left_nz.v[i] = tnz.v[i] = 0;
                    if (!is_i4)
                        left_nz.dc = tnz.dc = 0;
                }
                if (tokens.truncated() || br_.truncated())
                {
                    error = "a lossy WebP cut short";
                    return false;
                }

                if (filter_type_ > 0)
                {
                    const size_t at = (size_t)mb_y * (size_t)mb_w_ + (size_t)mb_x;
                    finfo[at]  = fstr_[segment][is_i4 ? 1 : 0];
                    finner[at] = (uint8_t)(is_i4 || !(skip_flag || no_coeffs));
                }

                // Reconstruction (paragraph 12 and 14) in the work area.
                if (mb_x > 0)
                {
                    for (int j = -1; j < 16; ++j)
                        memcpy(&y_dst[j * BPS - 4], &y_dst[j * BPS + 12], 4);
                    for (int j = -1; j < 8; ++j)
                    {
                        memcpy(&u_dst[j * BPS - 4], &u_dst[j * BPS + 4], 4);
                        memcpy(&v_dst[j * BPS - 4], &v_dst[j * BPS + 4], 4);
                    }
                }
                Top* const ty = &top[(size_t)mb_x];
                if (mb_y > 0)
                {
                    memcpy(y_dst - BPS, ty->y, 16);
                    memcpy(u_dst - BPS, ty->u, 8);
                    memcpy(v_dst - BPS, ty->v, 8);
                }
                if (is_i4)
                {
                    uint8_t* const top_right = y_dst - BPS + 16;
                    if (mb_y > 0)
                    {
                        if (mb_x >= mb_w_ - 1)
                            memset(top_right, ty->y[15], 4);
                        else
                            memcpy(top_right, top[(size_t)mb_x + 1].y, 4);
                    }
                    for (int k = 1; k <= 3; ++k)
                        memcpy(top_right + k * 4 * BPS, top_right, 4);
                    for (int n = 0; n < 16; ++n)
                    {
                        uint8_t* const d = y_dst + (n & 3) * 4 + (n >> 2) * 4 * BPS;
                        predict4(d, imodes[n]);
                        if (codes_y[n])
                            transform(coeffs_buf + n * 16, d);
                    }
                }
                else
                {
                    predict16(y_dst, edge_mode(mb_x, mb_y, ymode));
                    for (int n = 0; n < 16; ++n)
                        if (codes_y[n])
                            transform(coeffs_buf + n * 16, y_dst + (n & 3) * 4 + (n >> 2) * 4 * BPS);
                }
                {
                    const int m = edge_mode(mb_x, mb_y, uvmode);
                    predict8(u_dst, m);
                    predict8(v_dst, m);
                    for (int n = 0; n < 4; ++n)
                    {
                        const int off = (n & 1) * 4 + (n >> 1) * 4 * BPS;
                        if (codes_u[n])
                            transform(coeffs_buf + 256 + n * 16, u_dst + off);
                        if (codes_v[n])
                            transform(coeffs_buf + 320 + n * 16, v_dst + off);
                    }
                }
                if (mb_y < mb_h_ - 1)
                {
                    memcpy(ty->y, y_dst + 15 * BPS, 16);
                    memcpy(ty->u, u_dst + 7 * BPS, 8);
                    memcpy(ty->v, v_dst + 7 * BPS, 8);
                }

                uint8_t* yo = &out.y[(size_t)(mb_y * 16) * out.y_stride + (size_t)mb_x * 16];
                uint8_t* uo = &out.u[(size_t)(mb_y * 8) * out.uv_stride + (size_t)mb_x * 8];
                uint8_t* vo = &out.v[(size_t)(mb_y * 8) * out.uv_stride + (size_t)mb_x * 8];
                for (int j = 0; j < 16; ++j)
                    memcpy(yo + (size_t)j * out.y_stride, y_dst + j * BPS, 16);
                for (int j = 0; j < 8; ++j)
                {
                    memcpy(uo + (size_t)j * out.uv_stride, u_dst + j * BPS, 8);
                    memcpy(vo + (size_t)j * out.uv_stride, v_dst + j * BPS, 8);
                }
            }
        }

        // The loop filter over the whole picture, macroblock by macroblock in
        // the order they were decoded: what the format specifies, and what
        // libwebp's row-delayed filtering amounts to.
        if (filter_type_ > 0)
            for (int mb_y = 0; mb_y < mb_h_; ++mb_y)
                for (int mb_x = 0; mb_x < mb_w_; ++mb_x)
                {
                    const size_t at = (size_t)mb_y * (size_t)mb_w_ + (size_t)mb_x;
                    const FInfo& f = finfo[at];
                    const bool inner = finner[at] != 0;
                    const int limit = f.limit;
                    if (limit == 0)
                        continue;
                    const int ys = out.y_stride, uvs = out.uv_stride;
                    uint8_t* yp = &out.y[(size_t)(mb_y * 16) * ys + (size_t)mb_x * 16];
                    if (filter_type_ == 1)
                    {
                        if (mb_x > 0)
                            simple_filter(yp, 1, ys, limit + 4);
                        if (inner)
                            for (int k = 1; k <= 3; ++k)
                                simple_filter(yp + 4 * k, 1, ys, limit);
                        if (mb_y > 0)
                            simple_filter(yp, ys, 1, limit + 4);
                        if (inner)
                            for (int k = 1; k <= 3; ++k)
                                simple_filter(yp + 4 * k * ys, ys, 1, limit);
                    }
                    else
                    {
                        uint8_t* up = &out.u[(size_t)(mb_y * 8) * uvs + (size_t)mb_x * 8];
                        uint8_t* vp = &out.v[(size_t)(mb_y * 8) * uvs + (size_t)mb_x * 8];
                        const int il = f.ilevel, ht = f.hev;
                        if (mb_x > 0)
                        {
                            edge_filter(yp, 1, ys, 16, limit + 4, il, ht, false);
                            edge_filter(up, 1, uvs, 8, limit + 4, il, ht, false);
                            edge_filter(vp, 1, uvs, 8, limit + 4, il, ht, false);
                        }
                        if (inner)
                        {
                            for (int k = 1; k <= 3; ++k)
                                edge_filter(yp + 4 * k, 1, ys, 16, limit, il, ht, true);
                            edge_filter(up + 4, 1, uvs, 8, limit, il, ht, true);
                            edge_filter(vp + 4, 1, uvs, 8, limit, il, ht, true);
                        }
                        if (mb_y > 0)
                        {
                            edge_filter(yp, ys, 1, 16, limit + 4, il, ht, false);
                            edge_filter(up, uvs, 1, 8, limit + 4, il, ht, false);
                            edge_filter(vp, uvs, 1, 8, limit + 4, il, ht, false);
                        }
                        if (inner)
                        {
                            for (int k = 1; k <= 3; ++k)
                                edge_filter(yp + 4 * k * ys, ys, 1, 16, limit, il, ht, true);
                            edge_filter(up + 4 * uvs, uvs, 1, 8, limit, il, ht, true);
                            edge_filter(vp + 4 * uvs, uvs, 1, 8, limit, il, ht, true);
                        }
                    }
                }
        return true;
    }

    // DC prediction at the picture's top or left edge uses only what is there.
    static int edge_mode(int mb_x, int mb_y, int mode)
    {
        if (mode != B_DC)
            return mode;
        if (mb_x == 0)
            return mb_y == 0 ? DC_NOTOPLEFT : DC_NOLEFT;
        return mb_y == 0 ? DC_NOTOP : B_DC;
    }
};

//----------------------------------------------------------------------------
// YUV to RGB, as libwebp does it: chroma upsampled by the "fancy" filter (each
// output sample 9:3:3:1 of its four nearest), then a 14-bit fixed-point BT.601.
//----------------------------------------------------------------------------

inline int mult_hi(int v, int coeff) { return (v * coeff) >> 8; }

inline uint8_t yuv_clip(int v)
{
    return (v & ~16383) == 0 ? (uint8_t)(v >> 6) : v < 0 ? 0 : 255;
}

inline void yuv_to_rgba(int y, int u, int v, uint8_t* rgba)
{
    rgba[0] = yuv_clip(mult_hi(y, 19077) + mult_hi(v, 26149) - 14234);
    rgba[1] = yuv_clip(mult_hi(y, 19077) - mult_hi(u, 6419) - mult_hi(v, 13320) + 8708);
    rgba[2] = yuv_clip(mult_hi(y, 19077) + mult_hi(u, 33050) - 17685);
}

// One output row: `near` is the chroma row nearest it, `far` the other one
// (the same row at the picture's top and bottom).
void upsample_row(const uint8_t* y, const uint8_t* near_u, const uint8_t* near_v,
                  const uint8_t* far_u, const uint8_t* far_v, int len, uint8_t* out)
{
    // The first and, for an even width, the last pixel see only one column of
    // chroma.
    {
        const int u0 = (3 * near_u[0] + far_u[0] + 2) >> 2;
        const int v0 = (3 * near_v[0] + far_v[0] + 2) >> 2;
        yuv_to_rgba(y[0], u0, v0, out);
    }
    const int last_pair = (len - 1) >> 1;
    for (int x = 1; x <= last_pair; ++x)
    {
        // near_*[x-1], near_*[x] are "tl" and "t" seen from the nearer row;
        // far_*[x-1], far_*[x] are "l" and the sample itself.
        int u_tl = near_u[x - 1], u_t = near_u[x], u_l = far_u[x - 1], u_c = far_u[x];
        int v_tl = near_v[x - 1], v_t = near_v[x], v_l = far_v[x - 1], v_c = far_v[x];
        const int u_avg = u_tl + u_t + u_l + u_c + 8;
        const int v_avg = v_tl + v_t + v_l + v_c + 8;
        const int u_d12 = (u_avg + 2 * (u_t + u_l)) >> 3;
        const int u_d03 = (u_avg + 2 * (u_tl + u_c)) >> 3;
        const int v_d12 = (v_avg + 2 * (v_t + v_l)) >> 3;
        const int v_d03 = (v_avg + 2 * (v_tl + v_c)) >> 3;
        yuv_to_rgba(y[2 * x - 1], (u_d12 + u_tl) >> 1, (v_d12 + v_tl) >> 1, out + (2 * x - 1) * 4);
        yuv_to_rgba(y[2 * x], (u_d03 + u_t) >> 1, (v_d03 + v_t) >> 1, out + (2 * x) * 4);
    }
    if (!(len & 1))
    {
        const int u0 = (3 * near_u[last_pair] + far_u[last_pair] + 2) >> 2;
        const int v0 = (3 * near_v[last_pair] + far_v[last_pair] + 2) >> 2;
        yuv_to_rgba(y[len - 1], u0, v0, out + (len - 1) * 4);
    }
}

void planes_to_rgba(const Planes& p, uint8_t* out, int stride)
{
    const int w = p.width, h = p.height;
    const int uvh = (h + 1) / 2;
    for (int r = 0; r < h; ++r)
    {
        // Row 0 sees chroma row 0 alone; an odd row r leans on (r-1)/2 with
        // (r+1)/2 beside it; an even one on r/2 with r/2-1 beside it.
        int near_row, far_row;
        if (r == 0)
        {
            near_row = far_row = 0;
        }
        else if (r & 1)
        {
            near_row = (r - 1) / 2;
            far_row  = (r + 1) / 2;
            if (far_row >= uvh)
                far_row = near_row;
        }
        else
        {
            near_row = r / 2;
            far_row  = r / 2 - 1;
        }
        const uint8_t* nu = &p.u[(size_t)near_row * p.uv_stride];
        const uint8_t* nv = &p.v[(size_t)near_row * p.uv_stride];
        const uint8_t* fu = &p.u[(size_t)far_row * p.uv_stride];
        const uint8_t* fv = &p.v[(size_t)far_row * p.uv_stride];
        upsample_row(&p.y[(size_t)r * p.y_stride], nu, nv, fu, fv, w, out + (size_t)r * stride);
    }
}

//----------------------------------------------------------------------------
// The alpha plane (ALPH)
//----------------------------------------------------------------------------

void unfilter_row(int filter, const uint8_t* prev, const uint8_t* in, uint8_t* out, int width)
{
    if (filter == 0 || (prev == nullptr && filter != 1))
    {
        if (filter == 0)
        {
            if (out != in)
                memcpy(out, in, (size_t)width);
            return;
        }
        filter = 1;   // the first row of a vertical or gradient filter is horizontal
    }
    if (filter == 1)
    {
        uint8_t pred = prev ? prev[0] : 0;
        for (int i = 0; i < width; ++i)
        {
            out[i] = (uint8_t)(pred + in[i]);
            pred = out[i];
        }
    }
    else if (filter == 2)
    {
        for (int i = 0; i < width; ++i)
            out[i] = (uint8_t)(prev[i] + in[i]);
    }
    else
    {
        uint8_t top = prev[0], top_left = top, left = top;
        for (int i = 0; i < width; ++i)
        {
            top = prev[i];
            left = (uint8_t)(in[i] + clamp255((int)left + (int)top - (int)top_left));
            top_left = top;
            out[i] = left;
        }
    }
}

bool decode_alpha(const uint8_t* data, size_t size, int w, int h, std::vector<uint8_t>& alpha,
                  std::string& error)
{
    if (size <= 1)
    {
        error = "an empty WebP alpha chunk";
        return false;
    }
    const int method = data[0] & 3;
    const int filter = (data[0] >> 2) & 3;
    const int pre    = (data[0] >> 4) & 3;
    if (method > 1 || pre > 1 || (data[0] >> 6) != 0)
    {
        error = "a WebP alpha chunk DIL cannot read";
        return false;
    }
    alpha.assign((size_t)w * (size_t)h, 255);
    std::vector<uint8_t> raw;
    const uint8_t* src;
    if (method == 0)
    {
        if (size - 1 < (size_t)w * (size_t)h)
        {
            error = "a WebP alpha chunk cut short";
            return false;
        }
        src = data + 1;
    }
    else
    {
        Lossless l;
        std::vector<uint32_t> argb;
        if (!l.decode_headless(data + 1, size - 1, w, h, argb, error))
            return false;
        raw.resize(argb.size());
        for (size_t i = 0; i < argb.size(); ++i)
            raw[i] = (uint8_t)(argb[i] >> 8);
        src = raw.data();
    }
    const uint8_t* prev = nullptr;
    for (int y = 0; y < h; ++y)
    {
        uint8_t* row = &alpha[(size_t)y * w];
        unfilter_row(filter, prev, src + (size_t)y * w, row, w);
        prev = row;
    }
    return true;
}

//=============================================================================
// The container
//=============================================================================

// One picture's bitstream: VP8 or VP8L, with VP8's alpha plane if it has one.
struct Image
{
    const uint8_t* bits = nullptr;
    size_t         bits_len = 0;
    bool           lossless = false;
    const uint8_t* alph = nullptr;
    size_t         alph_len = 0;
};

struct Frame
{
    int   x = 0, y = 0, w = 0, h = 0;
    int   duration = 0;
    bool  blend = true;         // over what is there, rather than replacing it
    bool  dispose_bg = false;   // its rectangle cleared once it has been shown
    bool  has_alpha = false;
    Image image;
};

struct Container
{
    int                width = 0, height = 0;
    bool               animated = false;
    std::vector<Frame> frames;
};

bool image_size(const Image& im, int& w, int& h, bool& alpha)
{
    if (im.lossless)
    {
        const uint8_t* d = im.bits;
        if (im.bits_len < 5 || d[0] != 0x2F)
            return false;
        const uint32_t v = le32(d + 1);
        w = (int)(v & 0x3FFF) + 1;
        h = (int)((v >> 14) & 0x3FFF) + 1;
        alpha = ((v >> 28) & 1) != 0;
        return (v >> 29) == 0;
    }
    alpha = im.alph != nullptr;
    return Lossy::size_of(im.bits, im.bits_len, w, h);
}

// The chunks from `p` to `end` that make one picture: an optional ALPH, then
// VP8 or VP8L; anything else is skipped.
bool find_image(const uint8_t* p, const uint8_t* end, Image& im)
{
    while (end - p >= 8)
    {
        const uint32_t n = le32(p + 4);
        const uint8_t* body = p + 8;
        if ((size_t)(end - body) < n)
            return false;
        if (memcmp(p, "ALPH", 4) == 0)
        {
            if (!im.alph)
            {
                im.alph = body;
                im.alph_len = n;
            }
        }
        else if (memcmp(p, "VP8 ", 4) == 0 || memcmp(p, "VP8L", 4) == 0)
        {
            im.bits = body;
            im.bits_len = n;
            im.lossless = p[3] == 'L';
            if (im.lossless)
                im.alph = nullptr;
            return true;
        }
        const size_t step = 8 + (size_t)n + (n & 1);
        if ((size_t)(end - p) < step)
            break;
        p += step;
    }
    return false;
}

bool parse(const uint8_t* data, size_t size, Container& c, std::string& error)
{
    if (!is_webp(data, size))
    {
        error = "not a WebP";
        return false;
    }
    size_t riff = (size_t)le32(data + 4) + 8;
    if (riff < size)
        size = riff;   // anything after the RIFF is not ours
    const uint8_t* p = data + 12;
    const uint8_t* const end = data + size;
    if (end - p < 8)
    {
        error = "a WebP cut short";
        return false;
    }

    if (memcmp(p, "VP8X", 4) != 0)
    {
        // The simple format: one picture, nothing else.
        Frame f;
        if (!find_image(p, end, f.image))
        {
            error = "a WebP with no picture in it";
            return false;
        }
        f.image.alph = nullptr;   // only the extended format may carry one
        if (!image_size(f.image, f.w, f.h, f.has_alpha))
        {
            error = "a WebP picture with a header DIL cannot read";
            return false;
        }
        // The header allows 16384 x 16384: refused here, before a reader
        // allocates the canvas, as the VP8X path below does.
        if ((size_t)f.w * (size_t)f.h > kMaxPixels)
        {
            error = "a WebP too large to decode";
            return false;
        }
        c.width = f.w;
        c.height = f.h;
        c.frames.push_back(f);
        return true;
    }

    if (le32(p + 4) < 10 || end - p < 18)
    {
        error = "a WebP with a broken VP8X chunk";
        return false;
    }
    const uint8_t flags = p[8];
    c.width    = (int)le24(p + 12) + 1;
    c.height   = (int)le24(p + 15) + 1;
    c.animated = (flags & 0x02) != 0;
    // In 64 bits: the canvas's sides are 24-bit numbers, and on a 32-bit build
    // 65536 x 65536 wrapped a size_t product to 0, which passed -- the reader
    // then made an empty canvas and copied every frame into it, past its end
    // (review 2026-11-05c).
    if ((uint64_t)c.width * (uint64_t)c.height > kMaxPixels)
    {
        error = "a WebP too large to decode";
        return false;
    }
    // Past the VP8X chunk, bounded first: its size is the file's word, and an
    // unchecked one moved `p` anywhere -- on a 32-bit build back before the
    // buffer, which find_image() then read (review 2026-11-02h).
    {
        const size_t n     = le32(p + 4);
        const size_t avail = (size_t)(end - p) - 8;   // >= 10: checked above
        if (n > avail || (n & 1) > avail - n)
        {
            error = "a WebP with a broken VP8X chunk";
            return false;
        }
        p += 8 + n + (n & 1);
    }

    if (!c.animated)
    {
        Frame f;
        if (!find_image(p, end, f.image) || !image_size(f.image, f.w, f.h, f.has_alpha))
        {
            error = "a WebP with no picture in it";
            return false;
        }
        if (f.w != c.width || f.h != c.height)
        {
            error = "a WebP whose picture is not the size of its canvas";
            return false;
        }
        c.frames.push_back(f);
        return true;
    }

    while (end - p >= 8)
    {
        const uint32_t n = le32(p + 4);
        const uint8_t* body = p + 8;
        if ((size_t)(end - body) < n)
        {
            error = "a WebP animation cut short";
            return false;
        }
        if (memcmp(p, "ANMF", 4) == 0)
        {
            if (n < 16)
            {
                error = "a WebP animation frame with a broken header";
                return false;
            }
            Frame f;
            f.x = 2 * (int)le24(body);
            f.y = 2 * (int)le24(body + 3);
            f.w = (int)le24(body + 6) + 1;
            f.h = (int)le24(body + 9) + 1;
            f.duration   = (int)le24(body + 12);
            f.blend      = !(body[15] & 0x02);
            f.dispose_bg = (body[15] & 0x01) != 0;
            int iw = 0, ih = 0;
            if (!find_image(body + 16, body + n, f.image) ||
                !image_size(f.image, iw, ih, f.has_alpha))
            {
                error = "a WebP animation frame with no picture in it";
                return false;
            }
            if (iw != f.w || ih != f.h || f.x + f.w > c.width || f.y + f.h > c.height)
            {
                error = "a WebP animation frame that does not fit its canvas";
                return false;
            }
            c.frames.push_back(f);
        }
        const size_t step = 8 + (size_t)n + (n & 1);
        if ((size_t)(end - p) < step)
            break;
        p += step;
    }
    if (c.frames.empty())
    {
        error = "a WebP animation with no frames";
        return false;
    }
    return true;
}

// One picture into `rgba`, `w * h * 4` bytes, straight (not premultiplied).
bool decode_image(const Image& im, int w, int h, std::vector<uint8_t>& rgba, std::string& error)
{
    rgba.resize((size_t)w * (size_t)h * 4);
    if (im.lossless)
    {
        Lossless l;
        std::vector<uint32_t> argb;
        int lw = 0, lh = 0;
        bool a = false;
        if (!l.decode(im.bits, im.bits_len, argb, lw, lh, a, error))
            return false;
        if (lw != w || lh != h)
        {
            error = "a WebP picture that is not the size it says";
            return false;
        }
        for (size_t i = 0; i < argb.size(); ++i)
        {
            const uint32_t v = argb[i];
            uint8_t* o = &rgba[i * 4];
            o[0] = (uint8_t)(v >> 16);
            o[1] = (uint8_t)(v >> 8);
            o[2] = (uint8_t)v;
            o[3] = (uint8_t)(v >> 24);
        }
        return true;
    }

    Lossy  d;
    Planes p;
    if (!d.decode(im.bits, im.bits_len, p, error))
        return false;
    if (p.width != w || p.height != h)
    {
        error = "a WebP picture that is not the size it says";
        return false;
    }
    planes_to_rgba(p, rgba.data(), w * 4);
    if (im.alph)
    {
        std::vector<uint8_t> alpha;
        if (!decode_alpha(im.alph, im.alph_len, w, h, alpha, error))
            return false;
        for (size_t i = 0; i < alpha.size(); ++i)
            rgba[i * 4 + 3] = alpha[i];
    }
    else
    {
        for (size_t i = 0; i < (size_t)w * (size_t)h; ++i)
            rgba[i * 4 + 3] = 255;
    }
    return true;
}

// libwebp's blend of a straight-alpha pixel over another.
inline uint32_t blend_px(uint32_t src, uint32_t dst)
{
    const uint32_t src_a = src >> 24;
    if (src_a == 0)
        return dst;
    const uint32_t dst_a = dst >> 24;
    const uint32_t dst_factor_a = (dst_a * (256 - src_a)) >> 8;
    const uint32_t blend_a = src_a + dst_factor_a;
    const uint32_t scale = (1u << 24) / blend_a;
    uint32_t out = blend_a << 24;
    for (int s = 0; s < 24; s += 8)
    {
        const uint32_t sc = (src >> s) & 0xff, dc = (dst >> s) & 0xff;
        const uint32_t v = ((sc * src_a + dc * dst_factor_a) * scale) >> 24;
        out |= (v & 0xff) << s;
    }
    return out;
}

inline uint32_t load_px(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

inline void store_px(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

// An animation, composed the way libwebp's WebPAnimDecoder composes it.
class WebpReader : public FrameReader
{
public:
    bool open(const uint8_t* data, size_t size, std::string& error)
    {
        if (!parse(data, size, c_, error))
            return false;
        width_  = c_.width;
        height_ = c_.height;
        for (const Frame& f : c_.frames)
            delays_.push_back(shown_delay_ms(f.duration));
        return true;
    }

    bool next(std::string& error) override
    {
        const int n = (int)c_.frames.size();
        const int i = index_ + 1 >= n ? 0 : index_ + 1;
        if (i == 0)
        {
            prev_ = -1;
            prev_key_ = false;
        }
        const Frame& f = c_.frames[(size_t)i];
        const size_t pixels = (size_t)width_ * (size_t)height_;
        if (canvas_.size() != pixels * 4)
            canvas_.assign(pixels * 4, 0);

        const bool key = is_key(i);
        if (key)
        {
            memset(canvas_.data(), 0, canvas_.size());
        }
        else if (prev_ >= 0 && c_.frames[(size_t)prev_].dispose_bg)
        {
            // What the frame before asked for once it had been shown.
            const Frame& p = c_.frames[(size_t)prev_];
            for (int y = 0; y < p.h; ++y)
                memset(&canvas_[((size_t)(p.y + y) * width_ + (size_t)p.x) * 4], 0, (size_t)p.w * 4);
        }

        if (!decode_image(f.image, f.w, f.h, frame_, error))
            return false;

        const bool blend = i > 0 && f.blend && !key;
        const Frame* p = prev_ >= 0 ? &c_.frames[(size_t)prev_] : nullptr;
        for (int y = 0; y < f.h; ++y)
        {
            const int cy = f.y + y;
            const uint8_t* src = &frame_[(size_t)y * f.w * 4];
            uint8_t* dst = &canvas_[((size_t)cy * width_ + (size_t)f.x) * 4];
            if (!blend)
            {
                memcpy(dst, src, (size_t)f.w * 4);
                continue;
            }
            // After a frame cleared to the background, what lies inside its
            // rectangle is transparent and taken as it is, unblended.
            const bool skip_prev = p && p->dispose_bg && cy >= p->y && cy < p->y + p->h;
            for (int x = 0; x < f.w; ++x)
            {
                const int cx = f.x + x;
                uint32_t s = load_px(src + x * 4);
                if (!(skip_prev && cx >= p->x && cx < p->x + p->w) && (s >> 24) != 0xff)
                    s = blend_px(s, load_px(dst + x * 4));
                store_px(dst + x * 4, s);
            }
        }

        prev_key_ = key;
        prev_ = i;
        index_ = i;
        return true;
    }

    void rewind() override
    {
        index_ = -1;
        prev_ = -1;
        prev_key_ = false;
    }

private:
    Container            c_;
    std::vector<uint8_t> frame_;
    int                  prev_ = -1;
    bool                 prev_key_ = false;

    bool is_key(int i) const
    {
        if (i == 0)
            return true;
        const Frame& f = c_.frames[(size_t)i];
        const Frame& p = c_.frames[(size_t)prev_];
        const bool full = f.w == width_ && f.h == height_;
        if ((!f.has_alpha || !f.blend) && full)
            return true;
        return p.dispose_bg && ((p.w == width_ && p.h == height_) || prev_key_);
    }
};

} // namespace

bool is_webp(const uint8_t* data, size_t size)
{
    return data && size >= 12 && memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WEBP", 4) == 0;
}

bool webp_info(const uint8_t* data, size_t size, int& width, int& height, int& frames,
               std::string& error)
{
    error.clear();
    Container c;
    if (!parse(data, size, c, error))
        return false;
    width  = c.width;
    height = c.height;
    frames = (int)c.frames.size();
    return true;
}

bool decode_webp(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& width,
                 int& height, std::string& error)
{
    error.clear();
    rgba.clear();
    width = height = 0;
    // The first frame is a key frame: copied over a cleared canvas. One that
    // covers the canvas is the picture, so it is decoded straight into `rgba`
    // without a canvas and a copy of it.
    Container c;
    if (!parse(data, size, c, error))
        return false;
    const Frame& f = c.frames[0];
    if (f.x == 0 && f.y == 0 && f.w == c.width && f.h == c.height)
    {
        if (!decode_image(f.image, f.w, f.h, rgba, error))
        {
            rgba.clear();
            return false;
        }
        width  = c.width;
        height = c.height;
        return true;
    }
    WebpReader r;
    if (!r.open(data, size, error) || !r.next(error))
        return false;
    width  = r.width();
    height = r.height();
    rgba.assign(r.canvas(), r.canvas() + (size_t)width * (size_t)height * 4);
    return true;
}

std::unique_ptr<FrameReader> open_webp(const uint8_t* data, size_t size, std::string& error)
{
    error.clear();
    std::unique_ptr<WebpReader> r(new WebpReader());
    if (!r->open(data, size, error))
        return nullptr;
    return std::unique_ptr<FrameReader>(r.release());
}

} // namespace dil
