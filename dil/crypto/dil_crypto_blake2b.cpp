// dil::crypto -- BLAKE2b, RFC 7693.

#include "dil/crypto/dil_crypto_blake2b.h"
#include "dil/crypto/dil_crypto.h"

#include <cstring>

namespace dil {
namespace crypto {

namespace detail {

namespace {

const uint64_t IV[8] = {
    0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
    0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL,
};

const uint8_t SIGMA[12][16] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
    {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
    {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
    {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
    {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
    {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
    {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
    {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
    {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
};

inline uint64_t rotr(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

inline uint64_t load64(const unsigned char* p)
{
#if (defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__) || defined(_M_X64) || defined(_M_IX86) ||     defined(_M_ARM64)
    uint64_t v;
    memcpy(&v, p, 8);
    return v;
#else
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i)
        v = (v << 8) | p[i];
    return v;
#endif
}

void add_counter(Blake2b& s, uint64_t n)
{
    s.t[0] += n;
    if (s.t[0] < n)
        ++s.t[1];
}

#define DIL_B2_G(a, b, c, d, x, y)          do                                      {                                           a = a + b + (x);                        d = rotr(d ^ a, 32);                    c = c + d;                              b = rotr(b ^ c, 24);                    a = a + b + (y);                        d = rotr(d ^ a, 16);                    c = c + d;                              b = rotr(b ^ c, 63);                } while (0)

// A round with its SIGMA row known at compile time: the message words then
// sit in registers instead of being looked up through the table.
#define DIL_B2_ROUND(r)                                                           do                                                                            {                                                                                 DIL_B2_G(v[0], v[4], v[8], v[12], m[SIGMA[r][0]], m[SIGMA[r][1]]);            DIL_B2_G(v[1], v[5], v[9], v[13], m[SIGMA[r][2]], m[SIGMA[r][3]]);            DIL_B2_G(v[2], v[6], v[10], v[14], m[SIGMA[r][4]], m[SIGMA[r][5]]);           DIL_B2_G(v[3], v[7], v[11], v[15], m[SIGMA[r][6]], m[SIGMA[r][7]]);           DIL_B2_G(v[0], v[5], v[10], v[15], m[SIGMA[r][8]], m[SIGMA[r][9]]);           DIL_B2_G(v[1], v[6], v[11], v[12], m[SIGMA[r][10]], m[SIGMA[r][11]]);         DIL_B2_G(v[2], v[7], v[8], v[13], m[SIGMA[r][12]], m[SIGMA[r][13]]);          DIL_B2_G(v[3], v[4], v[9], v[14], m[SIGMA[r][14]], m[SIGMA[r][15]]);      } while (0)

// `blocks` whole blocks straight from `p`, each counted as `count` bytes; the
// final flag on them when `last` (finish() passes its one padded block). The
// working state is wiped once, at the end, not per block.
void compress(Blake2b& s, const unsigned char* p, size_t blocks, uint64_t count, bool last)
{
    uint64_t m[16], v[16];
    for (; blocks > 0; --blocks, p += 128)
    {
        add_counter(s, count);
        for (int i = 0; i < 16; ++i)
            m[i] = load64(p + 8 * i);
        for (int i = 0; i < 8; ++i)
        {
            v[i]     = s.h[i];
            v[i + 8] = IV[i];
        }
        v[12] ^= s.t[0];
        v[13] ^= s.t[1];
        if (last)
            v[14] = ~v[14];
        DIL_B2_ROUND(0);
        DIL_B2_ROUND(1);
        DIL_B2_ROUND(2);
        DIL_B2_ROUND(3);
        DIL_B2_ROUND(4);
        DIL_B2_ROUND(5);
        DIL_B2_ROUND(6);
        DIL_B2_ROUND(7);
        DIL_B2_ROUND(8);
        DIL_B2_ROUND(9);
        DIL_B2_ROUND(10);
        DIL_B2_ROUND(11);
        for (int i = 0; i < 8; ++i)
            s.h[i] ^= v[i] ^ v[i + 8];
    }
    wipe(m, sizeof m);
    wipe(v, sizeof v);
}

#undef DIL_B2_ROUND
#undef DIL_B2_G

} // namespace

void Blake2b::init(size_t outlen, const void* key, size_t key_len)
{
    for (int i = 0; i < 8; ++i)
        h[i] = IV[i];
    h[0] ^= 0x01010000ULL ^ ((uint64_t)key_len << 8) ^ (uint64_t)outlen;
    t[0] = t[1] = 0;
    used    = 0;
    out_len = outlen;
    memset(buf, 0, sizeof buf);
    if (key_len > 0)
    {
        unsigned char block[128] = {0};
        memcpy(block, key, key_len);
        update(block, 128);
        wipe(block, sizeof block);
    }
}

void Blake2b::update(const void* data, size_t n)
{
    // The last block is compressed by finish(), with the final flag, so a
    // block is only compressed once more data shows up after it.
    const unsigned char* p = (const unsigned char*)data;
    if (n == 0)
        return;
    const size_t fill = 128 - used;
    if (n > fill)
    {
        memcpy(buf + used, p, fill);
        compress(*this, buf, 1, 128, false);
        used = 0;
        p += fill;
        n -= fill;
        // Whole blocks from the caller's bytes, keeping back the last one.
        if (n > 128)
        {
            const size_t blocks = (n - 1) / 128;
            compress(*this, p, blocks, 128, false);
            p += blocks * 128;
            n -= blocks * 128;
        }
    }
    memcpy(buf + used, p, n);
    used += n;
}

void Blake2b::update_le32(uint32_t v)
{
    unsigned char b[4] = {(unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16),
                          (unsigned char)(v >> 24)};
    update(b, 4);
}

void Blake2b::finish(void* out)
{
    memset(buf + used, 0, 128 - used);
    compress(*this, buf, 1, used, true);
    unsigned char full[64];
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j)
            full[8 * i + j] = (unsigned char)(h[i] >> (8 * j));
    memcpy(out, full, out_len);
    wipe(full, sizeof full);
    wipe(h, sizeof h);
    wipe(buf, sizeof buf);
}

} // namespace detail

std::string blake2b(const std::string& data, size_t out_len, const std::string& key)
{
    if (out_len < 1 || out_len > 64 || key.size() > 64)
        return std::string();
    detail::Blake2b s;
    s.init(out_len, key.data(), key.size());
    s.update(data.data(), data.size());
    std::string out(out_len, '\0');
    s.finish(&out[0]);
    return out;
}

} // namespace crypto
} // namespace dil
