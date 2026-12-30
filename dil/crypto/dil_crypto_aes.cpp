// dil::crypto -- AES-256 and GCM (NIST SP 800-38D).
//
// AES runs on the CPU's instructions where it has them -- AES-NI on x86, the
// ARMv8 Cryptography Extensions on arm64 -- and otherwise in software. The
// software path has no tables: the S-box is computed (inverse in GF(2^8) as
// x^254, then the affine map) with masks instead of branches, so neither its
// time nor the memory it touches depends on the data. It is slow next to the
// instructions, a few MB/s, which is plenty for what an app seals.
//
// GHASH is constant-time everywhere: 64x64 carry-less multiplication built out
// of integer multiplies with holes between the bits (BearSSL's ghash_ctmul64),
// the reflected high half from bit-reversed operands.

#include "dil/crypto/dil_crypto.h"

#include <cstring>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#define DIL_AES_X86 1
#include <wmmintrin.h>
#include <emmintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#if defined(__clang__) || defined(__GNUC__)
#define DIL_AES_TARGET __attribute__((target("aes,sse2")))
#else
#define DIL_AES_TARGET
#endif
#elif defined(__aarch64__) && (defined(__clang__) || defined(__GNUC__))
#define DIL_AES_ARM 1
#include <arm_neon.h>
#if defined(__linux__) || defined(__ANDROID__)
#include <sys/auxv.h>
#ifndef HWCAP_AES
#define HWCAP_AES (1 << 3)
#endif
#endif
// (clang names the extension, GCC wants it as an addition to the architecture.)
#if defined(__clang__)
#define DIL_AES_TARGET __attribute__((target("aes")))
#else
#define DIL_AES_TARGET __attribute__((target("+aes")))
#endif
#endif

namespace dil {
namespace crypto {

namespace {

// ---- the software S-box ----------------------------------------------------

inline uint8_t ct_mask(uint8_t bit) { return (uint8_t)(0u - (unsigned)(bit & 1)); }

inline uint8_t gmul(uint8_t a, uint8_t b)
{
    uint8_t p = 0;
    for (int i = 0; i < 8; ++i)
    {
        p ^= (uint8_t)(ct_mask(b) & a);
        const uint8_t hi = (uint8_t)(a >> 7);
        a                = (uint8_t)((a << 1) ^ (ct_mask(hi) & 0x1b));
        b >>= 1;
    }
    return p;
}

inline uint8_t rotl8(uint8_t x, int n) { return (uint8_t)((x << n) | (x >> (8 - n))); }

uint8_t sbox(uint8_t x)
{
    // x^254 = x^(2+4+8+16+32+64+128); 0 maps to 0, as AES wants.
    const uint8_t x2   = gmul(x, x);
    const uint8_t x4   = gmul(x2, x2);
    const uint8_t x8   = gmul(x4, x4);
    const uint8_t x16  = gmul(x8, x8);
    const uint8_t x32  = gmul(x16, x16);
    const uint8_t x64  = gmul(x32, x32);
    const uint8_t x128 = gmul(x64, x64);
    uint8_t       inv  = gmul(x2, x4);
    inv                = gmul(inv, x8);
    inv                = gmul(inv, x16);
    inv                = gmul(inv, x32);
    inv                = gmul(inv, x64);
    inv                = gmul(inv, x128);
    return (uint8_t)(inv ^ rotl8(inv, 1) ^ rotl8(inv, 2) ^ rotl8(inv, 3) ^ rotl8(inv, 4) ^ 0x63);
}

inline uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ (ct_mask((uint8_t)(x >> 7)) & 0x1b)); }

// ---- the CPU's instructions -----------------------------------------------

bool probe_hw()
{
#if defined(DIL_AES_X86)
#if defined(_MSC_VER)
    int r[4];
    __cpuid(r, 1);
    return (r[2] & (1 << 25)) != 0;
#else
    unsigned a, b, c, d;
    if (!__get_cpuid(1, &a, &b, &c, &d))
        return false;
    return (c & (1u << 25)) != 0;
#endif
#elif defined(DIL_AES_ARM)
#if defined(__APPLE__)
    return true;
#elif defined(__linux__) || defined(__ANDROID__)
    return (getauxval(AT_HWCAP) & HWCAP_AES) != 0;
#else
    return false;
#endif
#else
    return false;
#endif
}

bool g_force_software = false;

bool hw()
{
    static const bool has = probe_hw();
    return has && !g_force_software;
}

#if defined(DIL_AES_X86)
DIL_AES_TARGET void encrypt_hw(const uint8_t* rk, const uint8_t in[16], uint8_t out[16])
{
    __m128i s = _mm_loadu_si128((const __m128i*)in);
    s         = _mm_xor_si128(s, _mm_loadu_si128((const __m128i*)rk));
    for (int r = 1; r < 14; ++r)
        s = _mm_aesenc_si128(s, _mm_loadu_si128((const __m128i*)(rk + 16 * r)));
    s = _mm_aesenclast_si128(s, _mm_loadu_si128((const __m128i*)(rk + 16 * 14)));
    _mm_storeu_si128((__m128i*)out, s);
}
#elif defined(DIL_AES_ARM)
DIL_AES_TARGET void encrypt_hw(const uint8_t* rk, const uint8_t in[16], uint8_t out[16])
{
    uint8x16_t s = vld1q_u8(in);
    for (int r = 0; r < 13; ++r)
        s = vaesmcq_u8(vaeseq_u8(s, vld1q_u8(rk + 16 * r)));
    s = vaeseq_u8(s, vld1q_u8(rk + 16 * 13));
    s = veorq_u8(s, vld1q_u8(rk + 16 * 14));
    vst1q_u8(out, s);
}
#endif

// ---- AES-256 ----------------------------------------------------------------

struct Aes256
{
    uint8_t rk[240];   // 15 round keys, FIPS 197 byte order
    bool    use_hw = false;

    void init(const uint8_t key[32])
    {
        memcpy(rk, key, 32);
        uint8_t rcon = 1;
        for (int i = 8; i < 60; ++i)
        {
            uint8_t t[4];
            memcpy(t, rk + 4 * (i - 1), 4);
            if (i % 8 == 0)
            {
                const uint8_t t0 = t[0];
                t[0]             = (uint8_t)(sbox(t[1]) ^ rcon);
                t[1]             = sbox(t[2]);
                t[2]             = sbox(t[3]);
                t[3]             = sbox(t0);
                rcon             = xtime(rcon);
            }
            else if (i % 8 == 4)
            {
                for (int j = 0; j < 4; ++j)
                    t[j] = sbox(t[j]);
            }
            for (int j = 0; j < 4; ++j)
                rk[4 * i + j] = (uint8_t)(rk[4 * (i - 8) + j] ^ t[j]);
        }
        use_hw = hw();
    }

    void encrypt(const uint8_t in[16], uint8_t out[16]) const
    {
#if defined(DIL_AES_X86) || defined(DIL_AES_ARM)
        if (use_hw)
        {
            encrypt_hw(rk, in, out);
            return;
        }
#endif
        uint8_t s[16];
        for (int i = 0; i < 16; ++i)
            s[i] = (uint8_t)(in[i] ^ rk[i]);
        for (int r = 1; r <= 14; ++r)
        {
            uint8_t t[16];
            // SubBytes and ShiftRows: byte (row, col) is s[row + 4 col].
            for (int c = 0; c < 4; ++c)
                for (int row = 0; row < 4; ++row)
                    t[row + 4 * c] = sbox(s[row + 4 * ((c + row) & 3)]);
            if (r < 14)
            {
                for (int c = 0; c < 4; ++c)
                {
                    uint8_t*      a  = t + 4 * c;
                    const uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
                    const uint8_t x  = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
                    a[0]             = (uint8_t)(a0 ^ x ^ xtime((uint8_t)(a0 ^ a1)));
                    a[1]             = (uint8_t)(a1 ^ x ^ xtime((uint8_t)(a1 ^ a2)));
                    a[2]             = (uint8_t)(a2 ^ x ^ xtime((uint8_t)(a2 ^ a3)));
                    a[3]             = (uint8_t)(a3 ^ x ^ xtime((uint8_t)(a3 ^ a0)));
                }
            }
            for (int i = 0; i < 16; ++i)
                s[i] = (uint8_t)(t[i] ^ rk[16 * r + i]);
            wipe(t, sizeof t);
        }
        memcpy(out, s, 16);
        wipe(s, sizeof s);
    }

    ~Aes256() { wipe(rk, sizeof rk); }
};

// ---- GHASH ----------------------------------------------------------------

inline uint64_t load_be64(const uint8_t* p)
{
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
        v = (v << 8) | p[i];
    return v;
}

inline void store_be64(uint8_t* p, uint64_t v)
{
    for (int i = 7; i >= 0; --i)
    {
        p[i] = (uint8_t)v;
        v >>= 8;
    }
}

inline uint64_t bmul64(uint64_t x, uint64_t y)
{
    const uint64_t x0 = x & 0x1111111111111111ULL, x1 = x & 0x2222222222222222ULL;
    const uint64_t x2 = x & 0x4444444444444444ULL, x3 = x & 0x8888888888888888ULL;
    const uint64_t y0 = y & 0x1111111111111111ULL, y1 = y & 0x2222222222222222ULL;
    const uint64_t y2 = y & 0x4444444444444444ULL, y3 = y & 0x8888888888888888ULL;
    uint64_t z0 = (x0 * y0) ^ (x1 * y3) ^ (x2 * y2) ^ (x3 * y1);
    uint64_t z1 = (x0 * y1) ^ (x1 * y0) ^ (x2 * y3) ^ (x3 * y2);
    uint64_t z2 = (x0 * y2) ^ (x1 * y1) ^ (x2 * y0) ^ (x3 * y3);
    uint64_t z3 = (x0 * y3) ^ (x1 * y2) ^ (x2 * y1) ^ (x3 * y0);
    z0 &= 0x1111111111111111ULL;
    z1 &= 0x2222222222222222ULL;
    z2 &= 0x4444444444444444ULL;
    z3 &= 0x8888888888888888ULL;
    return z0 | z1 | z2 | z3;
}

inline uint64_t rev64(uint64_t x)
{
    x = ((x & 0x5555555555555555ULL) << 1) | ((x >> 1) & 0x5555555555555555ULL);
    x = ((x & 0x3333333333333333ULL) << 2) | ((x >> 2) & 0x3333333333333333ULL);
    x = ((x & 0x0F0F0F0F0F0F0F0FULL) << 4) | ((x >> 4) & 0x0F0F0F0F0F0F0F0FULL);
    x = ((x & 0x00FF00FF00FF00FFULL) << 8) | ((x >> 8) & 0x00FF00FF00FF00FFULL);
    x = ((x & 0x0000FFFF0000FFFFULL) << 16) | ((x >> 16) & 0x0000FFFF0000FFFFULL);
    return (x << 32) | (x >> 32);
}

struct Ghash
{
    uint64_t y0 = 0, y1 = 0;
    uint64_t h0 = 0, h1 = 0, h2 = 0, h0r = 0, h1r = 0, h2r = 0;

    void init(const uint8_t h[16])
    {
        h1  = load_be64(h);
        h0  = load_be64(h + 8);
        h0r = rev64(h0);
        h1r = rev64(h1);
        h2  = h0 ^ h1;
        h2r = h0r ^ h1r;
    }

    // Blocks of 16; a short last one is padded with zeros.
    void update(const uint8_t* data, size_t len)
    {
        while (len > 0)
        {
            uint8_t        tmp[16];
            const uint8_t* src;
            if (len >= 16)
            {
                src = data;
                data += 16;
                len -= 16;
            }
            else
            {
                memcpy(tmp, data, len);
                memset(tmp + len, 0, 16 - len);
                src = tmp;
                len = 0;
            }
            y1 ^= load_be64(src);
            y0 ^= load_be64(src + 8);

            const uint64_t y0r = rev64(y0), y1r = rev64(y1);
            const uint64_t y2 = y0 ^ y1, y2r = y0r ^ y1r;

            const uint64_t z0  = bmul64(y0, h0);
            const uint64_t z1  = bmul64(y1, h1);
            uint64_t       z2  = bmul64(y2, h2);
            uint64_t       z0h = bmul64(y0r, h0r);
            uint64_t       z1h = bmul64(y1r, h1r);
            uint64_t       z2h = bmul64(y2r, h2r);
            z2 ^= z0 ^ z1;
            z2h ^= z0h ^ z1h;
            z0h = rev64(z0h) >> 1;
            z1h = rev64(z1h) >> 1;
            z2h = rev64(z2h) >> 1;

            uint64_t v0 = z0;
            uint64_t v1 = z0h ^ z2;
            uint64_t v2 = z1 ^ z2h;
            uint64_t v3 = z1h;

            v3 = (v3 << 1) | (v2 >> 63);
            v2 = (v2 << 1) | (v1 >> 63);
            v1 = (v1 << 1) | (v0 >> 63);
            v0 = (v0 << 1);

            v2 ^= v0 ^ (v0 >> 1) ^ (v0 >> 2) ^ (v0 >> 7);
            v1 ^= (v0 << 63) ^ (v0 << 62) ^ (v0 << 57);
            v3 ^= v1 ^ (v1 >> 1) ^ (v1 >> 2) ^ (v1 >> 7);
            v2 ^= (v1 << 63) ^ (v1 << 62) ^ (v1 << 57);

            y0 = v2;
            y1 = v3;
        }
    }

    void result(uint8_t out[16]) const
    {
        store_be64(out, y1);
        store_be64(out + 8, y0);
    }

    ~Ghash()
    {
        wipe(this, sizeof *this);
    }
};

// ---- GCM --------------------------------------------------------------------

inline void inc32(uint8_t ctr[16])
{
    for (int i = 15; i >= 12; --i)
        if (++ctr[i] != 0)
            break;
}

// The tag over `aad` and the ciphertext `c`.
void gcm_tag(const Aes256& aes, const uint8_t h[16], const uint8_t j0[16], const std::string& aad,
             const uint8_t* c, size_t clen, uint8_t tag[16])
{
    Ghash g;
    g.init(h);
    g.update((const uint8_t*)aad.data(), aad.size());
    g.update(c, clen);
    uint8_t lens[16];
    store_be64(lens, (uint64_t)aad.size() * 8);
    store_be64(lens + 8, (uint64_t)clen * 8);
    g.update(lens, 16);
    uint8_t s[16], ek[16];
    g.result(s);
    aes.encrypt(j0, ek);
    for (int i = 0; i < 16; ++i)
        tag[i] = (uint8_t)(s[i] ^ ek[i]);
    wipe(ek, sizeof ek);
}

void ctr_xor(const Aes256& aes, const uint8_t j0[16], const uint8_t* in, uint8_t* out, size_t n)
{
    uint8_t ctr[16], ks[16];
    memcpy(ctr, j0, 16);
    size_t off = 0;
    while (off < n)
    {
        inc32(ctr);
        aes.encrypt(ctr, ks);
        const size_t take = (n - off) < 16 ? (n - off) : 16;
        for (size_t i = 0; i < take; ++i)
            out[off + i] = (uint8_t)(in[off + i] ^ ks[i]);
        off += take;
    }
    wipe(ks, sizeof ks);
}

bool setup(const std::string& key, const std::string& nonce, Aes256& aes, uint8_t h[16], uint8_t j0[16])
{
    if (key.size() != kAesKeySize || nonce.size() != kGcmNonceSize)
        return false;
    aes.init((const uint8_t*)key.data());
    const uint8_t zero[16] = {0};
    aes.encrypt(zero, h);
    memcpy(j0, nonce.data(), 12);
    j0[12] = j0[13] = j0[14] = 0;
    j0[15]                   = 1;
    return true;
}

} // namespace

bool aes_hardware() { return hw(); }

void aes_force_software(bool on) { g_force_software = on; }

bool aes256gcm_seal(const std::string& key, const std::string& nonce, const std::string& aad,
                    const std::string& plain, std::string& sealed)
{
    Aes256  aes;
    uint8_t h[16], j0[16];
    if (!setup(key, nonce, aes, h, j0))
        return false;
    std::string out(plain.size() + kGcmTagSize, '\0');
    uint8_t*    o = (uint8_t*)&out[0];
    ctr_xor(aes, j0, (const uint8_t*)plain.data(), o, plain.size());
    gcm_tag(aes, h, j0, aad, o, plain.size(), o + plain.size());
    wipe(h, sizeof h);
    sealed.swap(out);
    return true;
}

bool aes256gcm_open(const std::string& key, const std::string& nonce, const std::string& aad,
                    const std::string& sealed, std::string& plain)
{
    if (sealed.size() < kGcmTagSize)
        return false;
    Aes256  aes;
    uint8_t h[16], j0[16];
    if (!setup(key, nonce, aes, h, j0))
        return false;
    const size_t   clen = sealed.size() - kGcmTagSize;
    const uint8_t* c    = (const uint8_t*)sealed.data();
    uint8_t        tag[16];
    gcm_tag(aes, h, j0, aad, c, clen, tag);
    wipe(h, sizeof h);
    if (!equal(tag, c + clen, kGcmTagSize))
        return false;
    std::string out(clen, '\0');
    if (clen)
        ctr_xor(aes, j0, c, (uint8_t*)&out[0], clen);
    plain.swap(out);
    return true;
}

} // namespace crypto
} // namespace dil
