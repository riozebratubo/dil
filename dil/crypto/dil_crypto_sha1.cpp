// dil::crypto -- SHA-1 (FIPS 180-4). For naming a file's content only (see
// dil_crypto.h): no state here is wiped, nothing secret goes through it.

#include "dil/crypto/dil_crypto.h"

#include <cstring>

namespace dil {
namespace crypto {

namespace {

inline uint32_t rotl(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

} // namespace

void Sha1::block(const unsigned char* p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; ++i)
        w[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[4 * i + 1] << 16) | ((uint32_t)p[4 * i + 2] << 8) | p[4 * i + 3];
    for (int i = 16; i < 80; ++i)
        w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4];
    for (int i = 0; i < 80; ++i) {
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        const uint32_t t = rotl(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl(b, 30);
        b = a;
        a = t;
    }
    h_[0] += a;
    h_[1] += b;
    h_[2] += c;
    h_[3] += d;
    h_[4] += e;
}

void Sha1::update(const void* data, size_t n)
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

std::string Sha1::finish()
{
    const uint64_t      bits = total_ * 8;
    const unsigned char one = 0x80, zero = 0;
    update(&one, 1);
    while (used_ != 56)
        update(&zero, 1);
    unsigned char len[8];
    for (int i = 0; i < 8; ++i)
        len[i] = (unsigned char)(bits >> (56 - 8 * i));
    update(len, 8);
    std::string out(20, '\0');
    for (int i = 0; i < 5; ++i) {
        out[4 * i]     = (char)(h_[i] >> 24);
        out[4 * i + 1] = (char)(h_[i] >> 16);
        out[4 * i + 2] = (char)(h_[i] >> 8);
        out[4 * i + 3] = (char)h_[i];
    }
    return out;
}

std::string sha1(const std::string& data)
{
    Sha1 s;
    s.update(data.data(), data.size());
    return s.finish();
}

} // namespace crypto
} // namespace dil
