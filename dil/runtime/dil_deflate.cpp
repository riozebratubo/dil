// DIL - deflate (RFC 1951) and zlib framing (RFC 1950). See dil_deflate.h.
//
// The shape of it: the input is cut into blocks of up to kBlockSymbols LZ77
// symbols. Matching uses a hash of the next three bytes into chains through a
// 32 KB window, walked up to a depth the level sets, with one step of lazy
// matching (a match at the next byte that is longer wins). Each block's
// literal/length and distance frequencies build two Huffman codes limited to
// 15 bits (zlib's own overflow repair: move codes down a length until the
// Kraft sum fits), the code lengths themselves run-length coded and Huffman
// coded with a third code limited to 7 bits. A block whose coded size is not
// smaller than storing it is stored.

#include "dil/runtime/dil_deflate.h"

#include <algorithm>
#include <cstring>

namespace dil {
namespace deflate {

namespace {

constexpr int kWindow       = 32768;
constexpr int kMinMatch     = 3;
constexpr int kMaxMatch     = 258;
constexpr int kHashBits     = 15;
constexpr int kHashSize     = 1 << kHashBits;
constexpr int kBlockSymbols = 16384;

// Length codes 257..285: base length and extra bits.
const uint16_t kLenBase[29]  = { 3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
const uint8_t  kLenExtra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
// Distance codes 0..29.
const uint16_t kDistBase[30]  = { 1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,    65,    97,    129,
                                  193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
const uint8_t  kDistExtra[30] = { 0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                  6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
// The order the code-length code's lengths are written in.
const uint8_t kClOrder[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

int len_code(int len)   // 3..258 -> 0..28
{
    int i = 28;
    while (kLenBase[i] > len)
        --i;
    return i;
}

int dist_code(int dist)   // 1..32768 -> 0..29
{
    int i = 29;
    while (kDistBase[i] > dist)
        --i;
    return i;
}

// LSB-first bit writer, as deflate packs its bits.
class Bits
{
public:
    explicit Bits(std::vector<uint8_t>& out) : out_(out) {}

    void put(uint32_t value, int count)
    {
        acc_ |= (uint64_t)value << n_;
        n_ += count;
        while (n_ >= 8)
        {
            out_.push_back((uint8_t)acc_);
            acc_ >>= 8;
            n_ -= 8;
        }
    }
    // A Huffman code: written most significant bit first, so reversed here.
    void code(uint32_t code, int len)
    {
        uint32_t r = 0;
        for (int i = 0; i < len; ++i)
            r |= ((code >> i) & 1u) << (len - 1 - i);
        put(r, len);
    }
    void align()
    {
        if (n_ > 0)
        {
            out_.push_back((uint8_t)acc_);
            acc_ = 0;
            n_   = 0;
        }
    }

private:
    std::vector<uint8_t>& out_;
    uint64_t              acc_ = 0;
    int                   n_   = 0;
};

// Code lengths for `freq`, none longer than `limit`: a Huffman tree built the
// usual way, then zlib's repair when it came out too deep.
void build_lengths(const uint32_t* freq, int n, int limit, uint8_t* lens)
{
    std::memset(lens, 0, (size_t)n);
    struct Node
    {
        uint32_t f;
        int      left, right;
    };
    std::vector<Node> nodes;
    std::vector<int>  leaf_sym;
    std::vector<int>  heap;
    for (int i = 0; i < n; ++i)
        if (freq[i] > 0)
        {
            nodes.push_back({ freq[i], -1, -1 });
            leaf_sym.push_back(i);
            heap.push_back((int)nodes.size() - 1);
        }
    if (nodes.empty())
        return;
    if (nodes.size() == 1)
    {
        lens[leaf_sym[0]] = 1;
        return;
    }
    auto cmp = [&](int a, int b) {
        if (nodes[(size_t)a].f != nodes[(size_t)b].f)
            return nodes[(size_t)a].f > nodes[(size_t)b].f;
        return a > b;
    };
    std::make_heap(heap.begin(), heap.end(), cmp);
    while (heap.size() > 1)
    {
        std::pop_heap(heap.begin(), heap.end(), cmp);
        const int a = heap.back();
        heap.pop_back();
        std::pop_heap(heap.begin(), heap.end(), cmp);
        const int b = heap.back();
        heap.pop_back();
        nodes.push_back({ nodes[(size_t)a].f + nodes[(size_t)b].f, a, b });
        heap.push_back((int)nodes.size() - 1);
        std::push_heap(heap.begin(), heap.end(), cmp);
    }

    // Leaf depths, walking down from the root (the last node made).
    std::vector<int> depth(nodes.size(), 0);
    int              count[64] = {};
    for (int i = (int)nodes.size() - 1; i >= 0; --i)
    {
        const Node& nd = nodes[(size_t)i];
        if (nd.left >= 0)
        {
            depth[(size_t)nd.left]  = depth[(size_t)i] + 1;
            depth[(size_t)nd.right] = depth[(size_t)i] + 1;
        }
        else
            ++count[std::min(depth[(size_t)i], 63)];
    }

    // Too deep: fold everything past the limit into it, then trade codes
    // until the Kraft sum is exactly 1 again.
    for (int d = limit + 1; d < 64; ++d)
    {
        count[limit] += count[d];
        count[d] = 0;
    }
    uint64_t total = 0;
    for (int d = 1; d <= limit; ++d)
        total += (uint64_t)count[d] << (limit - d);
    while (total > (1ull << limit))
    {
        --count[limit];
        for (int d = limit - 1; d > 0; --d)
            if (count[d] > 0)
            {
                --count[d];
                count[d + 1] += 2;
                break;
            }
        --total;
    }

    // The most frequent symbols get the shortest codes.
    std::vector<int> syms = leaf_sym;
    std::stable_sort(syms.begin(), syms.end(), [&](int a, int b) { return freq[a] > freq[b]; });
    size_t k = 0;
    for (int d = 1; d <= limit; ++d)
        for (int c = 0; c < count[d] && k < syms.size(); ++c)
            lens[syms[k++]] = (uint8_t)d;
}

// Canonical codes from lengths (RFC 1951 3.2.2).
void build_codes(const uint8_t* lens, int n, uint16_t* codes)
{
    int bl_count[16] = {};
    for (int i = 0; i < n; ++i)
        ++bl_count[lens[i]];
    bl_count[0] = 0;
    int next[16] = {};
    int code     = 0;
    for (int b = 1; b < 16; ++b)
    {
        code    = (code + bl_count[b - 1]) << 1;
        next[b] = code;
    }
    for (int i = 0; i < n; ++i)
        codes[i] = lens[i] ? (uint16_t)next[lens[i]]++ : 0;
}

// An LZ77 symbol: a literal byte (dist 0) or a match of `len` bytes `dist` back.
struct Sym
{
    uint16_t len;    // the byte, for a literal; 3..258 for a match
    uint16_t dist;   // 0 for a literal; 1..32768
};

// One block's symbols, Huffman coded, or stored when that is not bigger.
void write_block(Bits& bits, std::vector<uint8_t>& out, const std::vector<Sym>& syms, const uint8_t* raw,
                 size_t raw_len, bool last)
{
    uint32_t lf[286] = {};
    uint32_t df[30]  = {};
    for (const Sym& s : syms)
    {
        if (s.dist == 0)
            ++lf[s.len];
        else
        {
            ++lf[257 + len_code(s.len)];
            ++df[dist_code(s.dist)];
        }
    }
    lf[256] = 1;   // end of block

    uint8_t ll[286], dl[30];
    build_lengths(lf, 286, 15, ll);
    build_lengths(df, 30, 15, dl);
    // A block with no distances still sends one distance code, and a
    // distance code alone is given a second so the code is complete enough
    // for every inflater.
    int used = 0;
    for (int i = 0; i < 30; ++i)
        used += dl[i] != 0;
    if (used == 0)
    {
        dl[0] = 1;
        dl[1] = 1;
    }
    else if (used == 1)
    {
        for (int i = 0; i < 30; ++i)
            if (dl[i] == 0)
            {
                dl[i] = 1;
                break;
            }
        for (int i = 0; i < 30; ++i)
            if (dl[i])
                dl[i] = 1;
    }

    int hlit = 286;
    while (hlit > 257 && ll[hlit - 1] == 0)
        --hlit;
    int hdist = 30;
    while (hdist > 1 && dl[hdist - 1] == 0)
        --hdist;

    // The two length lists, run-length coded (16: repeat the previous 3-6
    // times, 17: 3-10 zeros, 18: 11-138 zeros).
    std::vector<uint8_t> all;
    all.insert(all.end(), ll, ll + hlit);
    all.insert(all.end(), dl, dl + hdist);
    struct Rl
    {
        uint8_t sym, extra;
    };
    std::vector<Rl> rl;
    for (size_t i = 0; i < all.size();)
    {
        const uint8_t v   = all[i];
        size_t        run = 1;
        while (i + run < all.size() && all[i + run] == v)
            ++run;
        if (v == 0 && run >= 3)
        {
            size_t left = run;
            while (left >= 11)
            {
                const size_t take = std::min<size_t>(left, 138);
                rl.push_back({ 18, (uint8_t)(take - 11) });
                left -= take;
            }
            if (left >= 3)
            {
                rl.push_back({ 17, (uint8_t)(left - 3) });
                left = 0;
            }
            for (; left > 0; --left)
                rl.push_back({ 0, 0 });
        }
        else if (v != 0 && run >= 4)
        {
            rl.push_back({ v, 0 });
            size_t left = run - 1;
            while (left >= 3)
            {
                const size_t take = std::min<size_t>(left, 6);
                rl.push_back({ 16, (uint8_t)(take - 3) });
                left -= take;
            }
            for (; left > 0; --left)
                rl.push_back({ v, 0 });
        }
        else
            for (size_t k = 0; k < run; ++k)
                rl.push_back({ v, 0 });
        i += run;
    }
    uint32_t cf[19] = {};
    for (const Rl& r : rl)
        ++cf[r.sym];
    uint8_t cl[19];
    build_lengths(cf, 19, 7, cl);
    // zlib's inflate refuses an incomplete code-length code, which one used
    // symbol alone would be: give it a second, unused one.
    int cl_used = 0;
    for (int i = 0; i < 19; ++i)
        cl_used += cl[i] != 0;
    if (cl_used < 2)
        for (int i = 0; i < 19; ++i)
            cl[i] = (cl[i] != 0 || cl_used++ < 2) ? 1 : 0;
    int hclen = 19;
    while (hclen > 4 && cl[kClOrder[hclen - 1]] == 0)
        --hclen;

    uint16_t lc[286], dc[30], cc[19];
    build_codes(ll, 286, lc);
    build_codes(dl, 30, dc);
    build_codes(cl, 19, cc);

    // Coded size in bits, against storing.
    uint64_t coded = 3 + 5 + 5 + 4 + 3ull * (uint64_t)hclen;
    for (const Rl& r : rl)
        coded += cl[r.sym] + (r.sym == 16 ? 2 : r.sym == 17 ? 3 : r.sym == 18 ? 7 : 0);
    for (const Sym& s : syms)
    {
        if (s.dist == 0)
            coded += ll[s.len];
        else
        {
            const int li = len_code(s.len);
            const int di = dist_code(s.dist);
            coded += ll[257 + li] + kLenExtra[li] + dl[di] + kDistExtra[di];
        }
    }
    coded += ll[256];
    const uint64_t stored = ((raw_len + 65534) / 65535 + (raw_len == 0)) * 5 * 8 + raw_len * 8 + 7;

    if (stored <= coded)
    {
        // Stored blocks of up to 65535 bytes each.
        size_t done = 0;
        do
        {
            const size_t n   = std::min<size_t>(raw_len - done, 65535);
            const bool   fin = last && done + n == raw_len;
            bits.put(fin ? 1u : 0u, 1);
            bits.put(0, 2);
            bits.align();
            out.push_back((uint8_t)(n & 0xFF));
            out.push_back((uint8_t)(n >> 8));
            out.push_back((uint8_t)(~n & 0xFF));
            out.push_back((uint8_t)((~n >> 8) & 0xFF));
            out.insert(out.end(), raw + done, raw + done + n);
            done += n;
        } while (done < raw_len);
        return;
    }

    bits.put(last ? 1u : 0u, 1);
    bits.put(2, 2);   // dynamic Huffman
    bits.put((uint32_t)(hlit - 257), 5);
    bits.put((uint32_t)(hdist - 1), 5);
    bits.put((uint32_t)(hclen - 4), 4);
    for (int i = 0; i < hclen; ++i)
        bits.put(cl[kClOrder[i]], 3);
    for (const Rl& r : rl)
    {
        bits.code(cc[r.sym], cl[r.sym]);
        if (r.sym == 16)
            bits.put(r.extra, 2);
        else if (r.sym == 17)
            bits.put(r.extra, 3);
        else if (r.sym == 18)
            bits.put(r.extra, 7);
    }
    for (const Sym& s : syms)
    {
        if (s.dist == 0)
        {
            bits.code(lc[s.len], ll[s.len]);
            continue;
        }
        const int li = len_code(s.len);
        bits.code(lc[257 + li], ll[257 + li]);
        if (kLenExtra[li])
            bits.put((uint32_t)(s.len - kLenBase[li]), kLenExtra[li]);
        const int di = dist_code(s.dist);
        bits.code(dc[di], dl[di]);
        if (kDistExtra[di])
            bits.put((uint32_t)(s.dist - kDistBase[di]), kDistExtra[di]);
    }
    bits.code(lc[256], ll[256]);
}

inline uint32_t hash3(const uint8_t* p)
{
    return ((uint32_t)p[0] << 10 ^ (uint32_t)p[1] << 5 ^ (uint32_t)p[2]) & (kHashSize - 1);
}

// `data` deflated onto `out`. With `last` false the part ends without a final
// block and is followed by an empty stored one -- zlib's sync flush -- so it
// ends on a byte and the next part's bytes simply follow it.
void compress_into(std::vector<uint8_t>& out, const uint8_t* data, size_t size, int level, bool last)
{
    Bits bits(out);

    if (level <= 0 || size == 0)
    {
        // Stored, the whole of it (an empty input is one empty stored block,
        // which, not final, is the sync flush itself).
        size_t done = 0;
        do
        {
            const size_t n   = std::min<size_t>(size - done, 65535);
            const bool   fin = last && done + n == size;
            bits.put(fin ? 1u : 0u, 1);
            bits.put(0, 2);
            bits.align();
            out.push_back((uint8_t)(n & 0xFF));
            out.push_back((uint8_t)(n >> 8));
            out.push_back((uint8_t)(~n & 0xFF));
            out.push_back((uint8_t)((~n >> 8) & 0xFF));
            if (n)
                out.insert(out.end(), data + done, data + done + n);
            done += n;
        } while (done < size);
        return;
    }

    const int max_chain = level >= 9 ? 1024 : level >= 6 ? 128 : level >= 3 ? 32 : 8;
    const int good_len  = level >= 6 ? 32 : 8;   // stop looking past a match this long

    std::vector<int32_t> head((size_t)kHashSize, -1);
    std::vector<int32_t> prev((size_t)kWindow, -1);

    auto insert = [&](size_t pos) {
        if (pos + kMinMatch > size)
            return;
        const uint32_t h        = hash3(data + pos);
        prev[pos & (kWindow - 1)] = head[h];
        head[h]                 = (int32_t)pos;
    };
    auto longest = [&](size_t pos, int& best_dist) {
        int best = 0;
        if (pos + kMinMatch > size)
            return 0;
        const int max_len = (int)std::min<size_t>(kMaxMatch, size - pos);
        int32_t   cand    = head[hash3(data + pos)];
        int       chain   = max_chain;
        while (cand >= 0 && chain-- > 0)
        {
            const size_t c = (size_t)cand;
            if (pos - c > (size_t)kWindow)
                break;
            if (data[c + (size_t)best] == data[pos + (size_t)best] && data[c] == data[pos])
            {
                int l = 0;
                while (l < max_len && data[c + (size_t)l] == data[pos + (size_t)l])
                    ++l;
                if (l > best)
                {
                    best      = l;
                    best_dist = (int)(pos - c);
                    if (l >= max_len || l >= good_len * 8)
                        break;
                }
            }
            const int32_t nxt = prev[c & (kWindow - 1)];
            if (nxt >= cand)
                break;   // wrapped into a newer position: the chain is stale
            cand = nxt;
        }
        return best >= kMinMatch ? best : 0;
    };

    std::vector<Sym> syms;
    syms.reserve(kBlockSymbols + 2);
    size_t block_start = 0;
    size_t pos         = 0;
    while (pos < size)
    {
        int       dist = 0;
        const int len  = longest(pos, dist);
        if (len >= kMinMatch)
        {
            // One step of lazy matching: a longer match one byte on wins.
            int       dist2 = 0;
            insert(pos);
            const int len2 = (len < good_len && pos + 1 < size) ? longest(pos + 1, dist2) : 0;
            if (len2 > len)
            {
                syms.push_back({ data[pos], 0 });
                ++pos;
                syms.push_back({ (uint16_t)len2, (uint16_t)dist2 });
                for (int k = 0; k < len2; ++k)
                    insert(pos + (size_t)k);
                pos += (size_t)len2;
            }
            else
            {
                syms.push_back({ (uint16_t)len, (uint16_t)dist });
                for (int k = 1; k < len; ++k)
                    insert(pos + (size_t)k);
                pos += (size_t)len;
            }
        }
        else
        {
            insert(pos);
            syms.push_back({ data[pos], 0 });
            ++pos;
        }

        if (syms.size() >= (size_t)kBlockSymbols || pos >= size)
        {
            write_block(bits, out, syms, data + block_start, pos - block_start, last && pos >= size);
            syms.clear();
            block_start = pos;
        }
    }
    if (!last)
    {
        // The sync flush: an empty stored block, not final.
        bits.put(0, 1);
        bits.put(0, 2);
        bits.align();
        out.push_back(0x00);
        out.push_back(0x00);
        out.push_back(0xFF);
        out.push_back(0xFF);
    }
    bits.align();
}

} // namespace

std::vector<uint8_t> compress(const uint8_t* data, size_t size, int level)
{
    std::vector<uint8_t> out;
    compress_into(out, data, size, level, true);
    return out;
}

std::vector<uint8_t> compress_part(const uint8_t* data, size_t size, int level, bool last)
{
    std::vector<uint8_t> out;
    compress_into(out, data, size, level, last);
    return out;
}

std::vector<uint8_t> zlib_compress(const uint8_t* data, size_t size, int level)
{
    std::vector<uint8_t> out;
    // CMF: deflate, 32 KB window. FLG: the level's hint, and the check bits
    // that make CMF*256+FLG a multiple of 31.
    const uint8_t cmf   = 0x78;
    const uint8_t hint  = level <= 1 ? 0 : level <= 5 ? 1 : level == 6 ? 2 : 3;
    uint8_t       flg   = (uint8_t)(hint << 6);
    flg                 = (uint8_t)(flg + (31 - (cmf * 256 + flg) % 31) % 31);
    out.push_back(cmf);
    out.push_back(flg);
    const std::vector<uint8_t> body = compress(data, size, level);
    out.insert(out.end(), body.begin(), body.end());
    const uint32_t a = adler32(data, size);
    out.push_back((uint8_t)(a >> 24));
    out.push_back((uint8_t)(a >> 16));
    out.push_back((uint8_t)(a >> 8));
    out.push_back((uint8_t)a);
    return out;
}

uint32_t adler32(const uint8_t* data, size_t size, uint32_t seed)
{
    uint32_t a = seed & 0xFFFF, b = seed >> 16;
    while (size > 0)
    {
        const size_t n = std::min<size_t>(size, 5552);
        for (size_t i = 0; i < n; ++i)
        {
            a += data[i];
            b += a;
        }
        a %= 65521;
        b %= 65521;
        data += n;
        size -= n;
    }
    return (b << 16) | a;
}

} // namespace deflate
} // namespace dil
