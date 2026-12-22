// DIL's inflate. See dil_inflate.h.
//
// Deflate is a sequence of blocks, each stored, or Huffman coded with a fixed
// table, or Huffman coded with tables it carries. The Huffman decoding is the
// usual two-level one: a 9-bit table answers every code up to 9 bits long in
// one lookup (nearly all of them), and the rest are found by comparing against
// the canonical code ranges, as a walk over the lengths would but without
// walking.
//
// Bits arrive least significant first, so a Huffman code -- which is defined
// most significant first -- is bit-reversed before it is a table index.
//
// Compiled with -fno-exceptions: nothing here throws, and every failure is a
// false. Nothing is static, so it can run on several threads at once.

#include "dil/runtime/dil_inflate.h"

#include <string.h>

namespace dil {
namespace {

constexpr int kFastBits = 9;

//-----------------------------------------------------------------------------
// The bit reader
//-----------------------------------------------------------------------------

// A 64-bit window over the input. Past the end it feeds zero bytes and counts
// them, so that a stream that really is cut short is told apart from one that
// merely ends inside the window: see overrun().
struct Bits
{
    const uint8_t* p       = nullptr;
    const uint8_t* end     = nullptr;
    uint64_t       buf     = 0;
    int            cnt     = 0;     // valid bits in buf
    size_t         phantom = 0;     // zero bytes made up past the end
    bool           dead    = false; // ran so far past the end that nothing is left to decode

    // Afterwards at least 56 bits are held, real or made up.
    void refill()
    {
        while (cnt <= 56)
        {
            if (p < end)
                buf |= (uint64_t)*p++ << cnt;
            else if (++phantom > 16)
                dead = true;
            cnt += 8;
        }
    }

    uint32_t take(int n)
    {
        const uint32_t v = (uint32_t)(buf & ((1ull << n) - 1u));
        buf >>= n;
        cnt -= n;
        return v;
    }

    // True if the bits consumed so far include ones the input did not have.
    bool overrun() const { return phantom * 8 > (size_t)cnt; }
};

inline uint32_t bit_reverse16(uint32_t v)
{
    v = ((v & 0xAAAAu) >> 1) | ((v & 0x5555u) << 1);
    v = ((v & 0xCCCCu) >> 2) | ((v & 0x3333u) << 2);
    v = ((v & 0xF0F0u) >> 4) | ((v & 0x0F0Fu) << 4);
    v = ((v & 0xFF00u) >> 8) | ((v & 0x00FFu) << 8);
    return v;
}

//-----------------------------------------------------------------------------
// Huffman
//-----------------------------------------------------------------------------

struct Huffman
{
    // (length << 9) | symbol for a code of at most kFastBits bits, indexed by
    // the next kFastBits bits of input; 0 for one that is longer or invalid.
    uint16_t fast[1 << kFastBits];

    // The canonical ranges, for the codes the fast table does not hold.
    uint32_t max_code[17];       // one past the last code of that length, in 16 bits
    uint16_t first_code[16];
    uint16_t first_symbol[16];
    uint16_t symbols[288];       // in canonical order

    // False for a set of lengths that cannot be a prefix code (too many codes
    // for their lengths). An incomplete one is allowed -- a stream may use one
    // distance code -- and simply fails if the data steps into the gap.
    bool build(const uint8_t* lengths, int n)
    {
        int count[16] = {};
        for (int i = 0; i < n; ++i)
            ++count[lengths[i]];
        count[0] = 0;

        int left = 1;
        for (int len = 1; len < 16; ++len)
        {
            left = (left << 1) - count[len];
            if (left < 0)
                return false;
        }

        uint32_t code = 0;
        int      index = 0;
        for (int len = 1; len < 16; ++len)
        {
            first_code[len]   = (uint16_t)code;
            first_symbol[len] = (uint16_t)index;
            code  += (uint32_t)count[len];
            index += count[len];
            max_code[len] = code << (16 - len);
            code <<= 1;
        }
        max_code[16] = 0x10000u;

        uint16_t next_sym[16];
        uint16_t next_code[16];
        for (int len = 1; len < 16; ++len)
        {
            next_sym[len]  = first_symbol[len];
            next_code[len] = first_code[len];
        }

        memset(fast, 0, sizeof(fast));
        for (int i = 0; i < n; ++i)
        {
            const int len = lengths[i];
            if (!len)
                continue;
            symbols[next_sym[len]++] = (uint16_t)i;
            const uint32_t c = next_code[len]++;
            if (len <= kFastBits)
            {
                const uint32_t rev = bit_reverse16(c) >> (16 - len);
                for (uint32_t j = rev; j < (1u << kFastBits); j += 1u << len)
                    fast[j] = (uint16_t)((len << 9) | i);
            }
        }
        return true;
    }

    // The next symbol, or -1 if the bits do not spell one.
    int decode(Bits& b) const
    {
        const uint16_t e = fast[b.buf & ((1u << kFastBits) - 1u)];
        if (e)
        {
            const int len = e >> 9;
            b.buf >>= len;
            b.cnt -= len;
            return e & 511;
        }

        const uint32_t k = bit_reverse16((uint32_t)(b.buf & 0xFFFFu));
        int len = kFastBits + 1;
        while (len < 16 && k >= max_code[len])
            ++len;
        if (len >= 16)
            return -1;
        const uint32_t prefix = k >> (16 - len);
        if (prefix < first_code[len])
            return -1;
        const uint32_t at = prefix - first_code[len] + first_symbol[len];
        if (at >= 288)
            return -1;
        b.buf >>= len;
        b.cnt -= len;
        return symbols[at];
    }
};

//-----------------------------------------------------------------------------
// The output
//-----------------------------------------------------------------------------

struct Out
{
    std::vector<uint8_t>* v   = nullptr;
    uint8_t*              d   = nullptr;
    size_t                n   = 0;
    size_t                cap = 0;
    size_t                max = 0;     // 0: no ceiling

    // Room for `need` more bytes, or false if that is past the ceiling.
    bool room(size_t need)
    {
        if (n + need <= cap)
            return true;
        size_t want = cap * 2;
        if (want < n + need)
            want = n + need;
        if (max && want > max)
            want = max;
        if (n + need > want)
            return false;
        v->resize(want);
        d   = v->data();
        cap = want;
        return true;
    }
};

//-----------------------------------------------------------------------------
// Inflate
//-----------------------------------------------------------------------------

const uint16_t kLengthBase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                   35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
const uint8_t kLengthExtra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                   3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
const uint16_t kDistBase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
                                 8193, 12289, 16385, 24577 };
const uint8_t kDistExtra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

bool fixed_tables(Huffman& lit, Huffman& dist)
{
    uint8_t lengths[288];
    for (int i = 0; i < 144; ++i) lengths[i] = 8;
    for (int i = 144; i < 256; ++i) lengths[i] = 9;
    for (int i = 256; i < 280; ++i) lengths[i] = 7;
    for (int i = 280; i < 288; ++i) lengths[i] = 8;
    uint8_t d[30];
    for (int i = 0; i < 30; ++i) d[i] = 5;
    return lit.build(lengths, 288) && dist.build(d, 30);
}

bool dynamic_tables(Bits& in, Huffman& lit, Huffman& dist)
{
    in.refill();
    const int hlit  = (int)in.take(5) + 257;
    const int hdist = (int)in.take(5) + 1;
    const int hclen = (int)in.take(4) + 4;
    if (hlit > 286 || hdist > 30)
        return false;

    // The code-length alphabet's own lengths, in the order the format stores them.
    static const uint8_t kOrder[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    uint8_t clen[19] = {};
    for (int i = 0; i < hclen; ++i)
    {
        in.refill();
        clen[kOrder[i]] = (uint8_t)in.take(3);
    }

    Huffman code_lengths;
    if (!code_lengths.build(clen, 19))
        return false;

    uint8_t lengths[286 + 30] = {};
    int     n = 0;
    while (n < hlit + hdist)
    {
        in.refill();
        if (in.dead)
            return false;
        const int sym = code_lengths.decode(in);
        if (sym < 0)
            return false;

        if (sym < 16)
        {
            lengths[n++] = (uint8_t)sym;
            continue;
        }

        int     repeat = 0;
        uint8_t value  = 0;
        if (sym == 16)
        {
            if (n == 0)
                return false;
            value  = lengths[n - 1];
            repeat = 3 + (int)in.take(2);
        }
        else if (sym == 17)
        {
            repeat = 3 + (int)in.take(3);
        }
        else
        {
            repeat = 11 + (int)in.take(7);
        }
        if (n + repeat > hlit + hdist)
            return false;
        for (int i = 0; i < repeat; ++i)
            lengths[n++] = value;
    }

    // A block that cannot end is not a block.
    if (lengths[256] == 0)
        return false;

    return lit.build(lengths, hlit) && dist.build(lengths + hlit, hdist);
}

// The symbols of one Huffman-coded block, up to its end-of-block code.
bool inflate_block(Bits& in, Out& out, const Huffman& lit, const Huffman& dist)
{
    for (;;)
    {
        // Two codes and both their extra bits come to at most 48, which is
        // inside what one refill guarantees.
        in.refill();
        if (in.dead)
            return false;

        int sym = lit.decode(in);
        if (sym < 0)
            return false;
        if (sym < 256)
        {
            if (out.n == out.cap && !out.room(1))
                return false;
            out.d[out.n++] = (uint8_t)sym;
            continue;
        }
        if (sym == 256)
            return true;

        sym -= 257;
        if (sym >= 29)
            return false;
        const size_t length = (size_t)kLengthBase[sym] + in.take(kLengthExtra[sym]);

        const int ds = dist.decode(in);
        if (ds < 0 || ds >= 30)
            return false;
        const size_t back = (size_t)kDistBase[ds] + in.take(kDistExtra[ds]);
        if (back > out.n)
            return false;

        if (!out.room(length))
            return false;
        uint8_t*       to   = out.d + out.n;
        const uint8_t* from = to - back;
        if (back >= length)
            memcpy(to, from, length);
        else if (back == 1)
            memset(to, from[0], length);
        else
        {
            // Overlapping: the output repeats with period `back`. Copied in
            // whole periods rather than byte by byte (review 2026-11-20c): after
            // `done` bytes (a multiple of back until the last piece), the
            // done + back bytes from `from` on are already right and do not
            // overlap where the next piece goes, so each piece doubles.
            size_t done = 0;
            while (done < length)
            {
                const size_t left = length - done;
                const size_t n    = left < done + back ? left : done + back;
                memcpy(to + done, from, n);
                done += n;
            }
        }
        out.n += length;
    }
}

} // namespace

bool inflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out_vec,
             size_t size_hint, size_t max_out, size_t* used)
{
    out_vec.clear();
    if (used)
        *used = 0;

    Bits in;
    in.p   = data;
    in.end = data + size;

    Out out;
    out.v   = &out_vec;
    out.max = max_out;

    // Room for what the caller expects, but never more than a stream this long
    // can hold: deflate cannot beat 1032 to 1, and a size taken from a file's
    // own header is not to be believed.
    size_t first = size_hint;
    const size_t possible = size * 1032u + 64u;
    // No hint: start near what deflate typically gives back (about 4 to 1)
    // rather than at nothing, so the doubling's copies and zero-fills
    // happen a few times, not a dozen (review 2026-11-20c).
    if (!first)
        first = size * 4u + 4096u;
    if (first > possible)
        first = possible;
    if (max_out && first > max_out)
        first = max_out;
    if (first)
    {
        out_vec.resize(first);
        out.d   = out_vec.data();
        out.cap = first;
    }

    for (;;)
    {
        in.refill();
        const uint32_t last = in.take(1);
        const uint32_t type = in.take(2);
        if (in.dead)
            return false;

        if (type == 0)
        {
            // Stored: to a byte boundary, a length and its complement, then the
            // bytes themselves.
            in.take(in.cnt & 7);
            in.refill();
            const uint32_t len  = in.take(16);
            const uint32_t nlen = in.take(16);
            if (len != (~nlen & 0xFFFFu))
                return false;
            if (!out.room(len))
                return false;

            uint32_t left = len;
            while (left && in.cnt >= 8)     // what the window already holds
            {
                out.d[out.n++] = (uint8_t)in.take(8);
                --left;
            }
            if (left)
            {
                if ((size_t)(in.end - in.p) < left || in.phantom)
                    return false;
                memcpy(out.d + out.n, in.p, left);
                out.n += left;
                in.p  += left;
            }
        }
        else if (type == 1 || type == 2)
        {
            Huffman lit, dist;
            if (type == 1 ? !fixed_tables(lit, dist) : !dynamic_tables(in, lit, dist))
                return false;
            if (!inflate_block(in, out, lit, dist))
                return false;
        }
        else
        {
            return false;
        }

        if (last)
            break;
    }

    if (in.overrun())
        return false;

    out_vec.resize(out.n);
    if (used)
    {
        size_t held = (size_t)in.cnt / 8;      // whole bytes read but not used
        held = held > in.phantom ? held - in.phantom : 0;
        *used = (size_t)(in.p - data) - held;
    }
    return true;
}

} // namespace dil
