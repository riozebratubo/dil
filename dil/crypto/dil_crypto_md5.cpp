// dil::crypto -- MD5 (RFC 1321). For naming a file's content only (see
// dil_crypto.h): no state here is wiped, nothing secret goes through it.

#include "dil/crypto/dil_crypto.h"

#include <cstring>

namespace dil {
namespace crypto {

namespace {

const uint32_t T[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};

const unsigned char S[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
};

inline uint32_t rotl(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

} // namespace

void Md5::block(const unsigned char* p)
{
    uint32_t m[16];
    for (int i = 0; i < 16; ++i)   // little-endian words
        m[i] = (uint32_t)p[4 * i] | ((uint32_t)p[4 * i + 1] << 8) | ((uint32_t)p[4 * i + 2] << 16) | ((uint32_t)p[4 * i + 3] << 24);
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3];
    for (int i = 0; i < 64; ++i) {
        uint32_t f;
        int      g;
        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) & 15;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) & 15;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) & 15;
        }
        const uint32_t t = d;
        d                = c;
        c                = b;
        b                = b + rotl(a + f + T[i] + m[g], S[i]);
        a                = t;
    }
    h_[0] += a;
    h_[1] += b;
    h_[2] += c;
    h_[3] += d;
}

void Md5::update(const void* data, size_t n)
{
    const unsigned char* p = (const unsigned char*)data;
    total_ += n;
    while (n > 0) {
        if (used_ == 0 && n >= 64) {
            block(p);
            p += 64;
            n -= 64;
            continue;
        }
        const size_t take = (64 - used_) < n ? (64 - used_) : n;
        memcpy(buf_ + used_, p, take);
        used_ += take;
        p += take;
        n -= take;
        if (used_ == 64) {
            block(buf_);
            used_ = 0;
        }
    }
}

std::string Md5::finish()
{
    const uint64_t      bits = total_ * 8;
    const unsigned char one = 0x80, zero = 0;
    update(&one, 1);
    while (used_ != 56)
        update(&zero, 1);
    unsigned char len[8];
    for (int i = 0; i < 8; ++i)   // little-endian length
        len[i] = (unsigned char)(bits >> (8 * i));
    update(len, 8);
    std::string out(16, '\0');
    for (int i = 0; i < 4; ++i) {
        out[4 * i]     = (char)h_[i];
        out[4 * i + 1] = (char)(h_[i] >> 8);
        out[4 * i + 2] = (char)(h_[i] >> 16);
        out[4 * i + 3] = (char)(h_[i] >> 24);
    }
    return out;
}

std::string md5(const std::string& data)
{
    Md5 s;
    s.update(data.data(), data.size());
    return s.finish();
}

} // namespace crypto
} // namespace dil
