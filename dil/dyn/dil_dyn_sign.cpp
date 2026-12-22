// DIL v12 -- signed documents: Ed25519 verification (RFC 8032) and the
// SHA-512 it hashes with (FIPS 180-4), verify only.
//
// The field and group arithmetic is TweetNaCl's (Bernstein, van Gastel,
// Janssen, Lange, Schwabe, Smetsers; public domain), kept close to the
// original so it can be read against it. The curve constants it hard-codes
// are computed here from their definitions instead, once, and SHA-512's come
// from tools/dil-v12/gen_sha512_consts.py, which derives them from the primes.
// Verification touches only public data, so nothing here needs to run in
// constant time.

#include "dil/dyn/dil_dyn.h"
#include "dil/runtime/dil_builtins.h"

#include <stdlib.h>
#include <string.h>

#include <mutex>

namespace dil {
namespace dyn {
namespace {

//-----------------------------------------------------------------------------
// SHA-512
//-----------------------------------------------------------------------------

const uint64_t kH0[8] = {
    0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
    0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull,
};
const uint64_t kK[80] = {
    0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull,
    0x3956c25bf348b538ull, 0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull,
    0xd807aa98a3030242ull, 0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
    0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull, 0xc19bf174cf692694ull,
    0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
    0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
    0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull,
    0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull, 0x06ca6351e003826full, 0x142929670a0e6e70ull,
    0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
    0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
    0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull,
    0xd192e819d6ef5218ull, 0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
    0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull,
    0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull,
    0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
    0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull,
    0xca273eceea26619cull, 0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull,
    0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
    0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull, 0x431d67c49c100d4cull,
    0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull,
};

inline uint64_t ror64(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

void sha512_block(uint64_t h[8], const uint8_t* p)
{
    uint64_t w[80];
    for (int i = 0; i < 16; ++i)
    {
        uint64_t v = 0;
        for (int j = 0; j < 8; ++j)
            v = (v << 8) | p[i * 8 + j];
        w[i] = v;
    }
    for (int i = 16; i < 80; ++i)
    {
        const uint64_t s0 = ror64(w[i - 15], 1) ^ ror64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        const uint64_t s1 = ror64(w[i - 2], 19) ^ ror64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint64_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 80; ++i)
    {
        const uint64_t t1 = hh + (ror64(e, 14) ^ ror64(e, 18) ^ ror64(e, 41)) + ((e & f) ^ (~e & g)) + kK[i] + w[i];
        const uint64_t t2 = (ror64(a, 28) ^ ror64(a, 34) ^ ror64(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
        hh = g;
        g  = f;
        f  = e;
        e  = d + t1;
        d  = c;
        c  = b;
        b  = a;
        a  = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

// The hash of several pieces one after another, as if joined.
void sha512_parts(const uint8_t* const* parts, const size_t* sizes, int n, uint8_t out[64])
{
    uint64_t h[8];
    memcpy(h, kH0, sizeof h);
    uint8_t  buf[128];
    size_t   fill  = 0;
    uint64_t total = 0;
    for (int k = 0; k < n; ++k)
    {
        const uint8_t* p = parts[k];
        size_t         s = sizes[k];
        total += s;
        while (s > 0)
        {
            const size_t take = s < 128 - fill ? s : 128 - fill;
            memcpy(buf + fill, p, take);
            fill += take;
            p += take;
            s -= take;
            if (fill == 128)
            {
                sha512_block(h, buf);
                fill = 0;
            }
        }
    }
    buf[fill++] = 0x80;
    if (fill > 112)
    {
        memset(buf + fill, 0, 128 - fill);
        sha512_block(h, buf);
        fill = 0;
    }
    memset(buf + fill, 0, 128 - fill);
    const uint64_t bits = total * 8;   // the high 64 bits of the length stay 0
    for (int i = 0; i < 8; ++i)
        buf[127 - i] = (uint8_t)(bits >> (8 * i));
    sha512_block(h, buf);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j)
            out[i * 8 + j] = (uint8_t)(h[i] >> (56 - 8 * j));
}

//-----------------------------------------------------------------------------
// GF(2^255 - 19), sixteen 16-bit limbs (TweetNaCl)
//-----------------------------------------------------------------------------

typedef int64_t gf[16];

const gf gf0 = { 0 };
const gf gf1 = { 1 };

void set25519(gf r, const gf a)
{
    for (int i = 0; i < 16; ++i)
        r[i] = a[i];
}

void car25519(gf o)
{
    for (int i = 0; i < 16; ++i)
    {
        o[i] += (int64_t)1 << 16;
        const int64_t c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c * 65536;
    }
}

void sel25519(gf p, gf q, int b)
{
    const int64_t c = ~(int64_t)(b - 1);
    for (int i = 0; i < 16; ++i)
    {
        const int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

void pack25519(uint8_t* o, const gf n)
{
    gf m, t;
    for (int i = 0; i < 16; ++i)
        t[i] = n[i];
    car25519(t);
    car25519(t);
    car25519(t);
    for (int j = 0; j < 2; ++j)
    {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i)
        {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        const int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (int i = 0; i < 16; ++i)
    {
        o[2 * i]     = (uint8_t)(t[i] & 0xff);
        o[2 * i + 1] = (uint8_t)(t[i] >> 8);
    }
}

bool neq25519(const gf a, const gf b)
{
    uint8_t c[32], d[32];
    pack25519(c, a);
    pack25519(d, b);
    return memcmp(c, d, 32) != 0;
}

uint8_t par25519(const gf a)
{
    uint8_t d[32];
    pack25519(d, a);
    return d[0] & 1;
}

void unpack25519(gf o, const uint8_t* n)
{
    for (int i = 0; i < 16; ++i)
        o[i] = n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}

void A(gf o, const gf a, const gf b)
{
    for (int i = 0; i < 16; ++i)
        o[i] = a[i] + b[i];
}

void Z(gf o, const gf a, const gf b)
{
    for (int i = 0; i < 16; ++i)
        o[i] = a[i] - b[i];
}

void M(gf o, const gf a, const gf b)
{
    int64_t t[31];
    for (int i = 0; i < 31; ++i)
        t[i] = 0;
    for (int i = 0; i < 16; ++i)
        for (int j = 0; j < 16; ++j)
            t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; ++i)
        t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; ++i)
        o[i] = t[i];
    car25519(o);
    car25519(o);
}

void S(gf o, const gf a) { M(o, a, a); }

void inv25519(gf o, const gf in)
{
    gf c;
    set25519(c, in);
    for (int a = 253; a >= 0; --a)
    {
        S(c, c);
        if (a != 2 && a != 4)
            M(c, c, in);
    }
    set25519(o, c);
}

void pow2523(gf o, const gf in)
{
    gf c;
    set25519(c, in);
    for (int a = 250; a >= 0; --a)
    {
        S(c, c);
        if (a != 1)
            M(c, c, in);
    }
    set25519(o, c);
}

// The curve's constants, from their definitions (TweetNaCl writes them out).
struct Curve
{
    gf D, D2, I, X, Y;
    bool ready = false;
};

bool unpackneg(gf r[4], const uint8_t p[32], const Curve& k);

// Built once and then only read. A mutex rather than a function-local static
// initialiser: Android builds with -fno-threadsafe-statics, and a verify may
// one day run off the frame thread.
Curve      g_curve;
std::mutex g_curve_lock;

const Curve& build_curve();

const Curve& curve()
{
    std::lock_guard<std::mutex> hold(g_curve_lock);
    return build_curve();
}

const Curve& build_curve()
{
    Curve& k = g_curve;
    if (k.ready)
        return k;
    // d = -121665 / 121666
    gf n = { 0xdb41, 1 }, m = { 0xdb42, 1 }, t;
    inv25519(t, m);
    M(t, t, n);
    Z(k.D, gf0, t);
    uint8_t e[32];
    pack25519(e, k.D);
    unpack25519(k.D, e);
    A(k.D2, k.D, k.D);
    pack25519(e, k.D2);
    unpack25519(k.D2, e);
    // sqrt(-1) = 2^((p - 1) / 4), the exponent 2^253 - 5
    gf two = { 2 };
    set25519(k.I, gf1);
    for (int bit = 252; bit >= 0; --bit)
    {
        S(k.I, k.I);
        if (bit != 2)   // every bit of 2^253 - 5 but bit 2
            M(k.I, k.I, two);
    }
    pack25519(e, k.I);
    unpack25519(k.I, e);
    // The base point: y = 4/5, and the even x.
    gf four = { 4 }, five = { 5 };
    inv25519(t, five);
    M(k.Y, t, four);
    pack25519(e, k.Y);
    unpack25519(k.Y, e);
    e[31] |= 0x80;   // unpackneg hands back the x of the other sign
    gf b[4];
    unpackneg(b, e, k);
    set25519(k.X, b[0]);
    pack25519(e, k.X);
    unpack25519(k.X, e);
    k.ready = true;
    return k;
}

void add(gf p[4], gf q[4], const Curve& k)
{
    gf a, b, c, d, t, e, f, g, h;
    Z(a, p[1], p[0]);
    Z(t, q[1], q[0]);
    M(a, a, t);
    A(b, p[0], p[1]);
    A(t, q[0], q[1]);
    M(b, b, t);
    M(c, p[3], q[3]);
    M(c, c, k.D2);
    M(d, p[2], q[2]);
    A(d, d, d);
    Z(e, b, a);
    Z(f, d, c);
    A(g, d, c);
    A(h, b, a);
    M(p[0], e, f);
    M(p[1], h, g);
    M(p[2], g, f);
    M(p[3], e, h);
}

void cswap(gf p[4], gf q[4], uint8_t b)
{
    for (int i = 0; i < 4; ++i)
        sel25519(p[i], q[i], b);
}

void pack(uint8_t* r, gf p[4])
{
    gf tx, ty, zi;
    inv25519(zi, p[2]);
    M(tx, p[0], zi);
    M(ty, p[1], zi);
    pack25519(r, ty);
    r[31] ^= (uint8_t)(par25519(tx) << 7);
}

void scalarmult(gf p[4], gf q[4], const uint8_t* s, const Curve& k)
{
    set25519(p[0], gf0);
    set25519(p[1], gf1);
    set25519(p[2], gf1);
    set25519(p[3], gf0);
    for (int i = 255; i >= 0; --i)
    {
        const uint8_t b = (s[i / 8] >> (i & 7)) & 1;
        cswap(p, q, b);
        add(q, p, k);
        add(p, p, k);
        cswap(p, q, b);
    }
}

void scalarbase(gf p[4], const uint8_t* s, const Curve& k)
{
    gf q[4];
    set25519(q[0], k.X);
    set25519(q[1], k.Y);
    set25519(q[2], gf1);
    M(q[3], k.X, k.Y);
    scalarmult(p, q, s, k);
}

const int64_t L[32] = { 0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
                        0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0x10 };

void modL(uint8_t* r, int64_t x[64])
{
    int64_t carry;
    for (int i = 63; i >= 32; --i)
    {
        carry = 0;
        int j;
        for (j = i - 32; j < i - 12; ++j)
        {
            x[j] += carry - 16 * x[i] * L[j - (i - 32)];
            carry = (x[j] + 128) >> 8;
            x[j] -= carry * 256;
        }
        x[j] += carry;
        x[i] = 0;
    }
    carry = 0;
    for (int j = 0; j < 32; ++j)
    {
        x[j] += carry - (x[31] >> 4) * L[j];
        carry = x[j] >> 8;
        x[j] &= 255;
    }
    for (int j = 0; j < 32; ++j)
        x[j] -= carry * L[j];
    for (int i = 0; i < 32; ++i)
    {
        x[i + 1] += x[i] >> 8;
        r[i] = (uint8_t)(x[i] & 255);
    }
}

void reduce(uint8_t* r)
{
    int64_t x[64];
    for (int i = 0; i < 64; ++i)
        x[i] = (int64_t)r[i];
    for (int i = 0; i < 64; ++i)
        r[i] = 0;
    modL(r, x);
}

bool unpackneg(gf r[4], const uint8_t p[32], const Curve& k)
{
    gf t, chk, num, den, den2, den4, den6;
    set25519(r[2], gf1);
    unpack25519(r[1], p);
    S(num, r[1]);
    M(den, num, k.D);
    Z(num, num, r[2]);
    A(den, r[2], den);
    S(den2, den);
    S(den4, den2);
    M(den6, den4, den2);
    M(t, den6, num);
    M(t, t, den);
    pow2523(t, t);
    M(t, t, num);
    M(t, t, den);
    M(t, t, den);
    M(r[0], t, den);
    S(chk, r[0]);
    M(chk, chk, den);
    if (neq25519(chk, num))
        M(r[0], r[0], k.I);
    S(chk, r[0]);
    M(chk, chk, den);
    if (neq25519(chk, num))
        return false;
    if (par25519(r[0]) == (p[31] >> 7))
        Z(r[0], gf0, r[0]);
    M(r[3], r[0], r[1]);
    return true;
}

// S < L: a signature's scalar in canonical form (RFC 8032 5.1.7), which
// TweetNaCl leaves unchecked.
bool canonical_scalar(const uint8_t s[32])
{
    for (int i = 31; i >= 0; --i)
    {
        if (s[i] < L[i])
            return true;
        if (s[i] > L[i])
            return false;
    }
    return false;   // equal to L
}

std::string strip_space(const std::string& s)
{
    std::string r;
    for (char c : s)
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            r += c;
    return r;
}

// At namespace scope, made before main: a function's own static is set up on
// first use with no lock in a DIL build (-fno-threadsafe-statics), and a
// download's signature is checked on its worker.
std::string g_trusted;   // 32 bytes, or empty

std::string& trusted() { return g_trusted; }

} // namespace

void sha512(const void* data, size_t size, uint8_t out[64])
{
    const uint8_t* p = (const uint8_t*)data;
    sha512_parts(&p, &size, 1, out);
}

bool ed25519_verify(const uint8_t sig[64], const void* msg, size_t size, const uint8_t pk[32])
{
    const Curve& k = curve();
    gf p[4], q[4];
    if (!canonical_scalar(sig + 32) || !unpackneg(q, pk, k))
        return false;
    // h = SHA-512(R || A || M) mod L
    uint8_t        h[64];
    const uint8_t* parts[3] = { sig, pk, (const uint8_t*)msg };
    const size_t   sizes[3] = { 32, 32, size };
    sha512_parts(parts, sizes, 3, h);
    reduce(h);
    scalarmult(p, q, h, k);          // [h](-A)
    scalarbase(q, sig + 32, k);      // [S]B
    add(p, q, k);
    uint8_t t[32];
    pack(t, p);
    return memcmp(t, sig, 32) == 0;  // == R
}

static bool decode_key(const std::string& text, std::string& key32)
{
    std::string s = text;
    // PEM: the base64 between the armour lines.
    const size_t begin = s.find("-----BEGIN");
    if (begin != std::string::npos)
    {
        const size_t body = s.find('\n', begin);
        const size_t end  = s.find("-----END");
        if (body == std::string::npos || end == std::string::npos || end < body)
            return false;
        s = s.substr(body + 1, end - body - 1);
    }
    s = strip_space(s);
    std::string raw;
    const bool  hex = s.size() == 64 && s.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
    if (hex)
        for (size_t i = 0; i < 64; i += 2)
            raw += (char)strtol(s.substr(i, 2).c_str(), nullptr, 16);
    else
        raw = base64_decode(s);
    // An X.509 SubjectPublicKeyInfo for Ed25519 (what openssl writes): a fixed
    // 12-byte prefix, then the key.
    static const uint8_t kSpki[12] = { 0x30, 0x2a, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x70, 0x03, 0x21, 0x00 };
    if (raw.size() == 44 && memcmp(raw.data(), kSpki, 12) == 0)
        raw = raw.substr(12);
    if (raw.size() != 32)
        return false;
    key32 = raw;
    return true;
}

bool set_trusted_key(const std::string& key)
{
    std::string k;
    if (!decode_key(key, k))
        return false;
    trusted() = k;
    return true;
}

void clear_trusted_key() { trusted().clear(); }

bool has_trusted_key() { return !trusted().empty(); }

bool verify_signature(const std::string& bytes, const std::string& signature)
{
    if (trusted().empty())
        return false;
    // Raw (what `openssl pkeyutl -sign` writes), or base64 (a header, a text file).
    std::string sig = signature.size() == 64 ? signature : base64_decode(strip_space(signature));
    if (sig.size() != 64)
        return false;
    return ed25519_verify((const uint8_t*)sig.data(), bytes.data(), bytes.size(),
                          (const uint8_t*)trusted().data());
}

// RFC 8032's signing, the other half of ed25519_verify(): what the preview's
// layout editor signs a document with. An app never calls it, so it is never
// linked into one.
void ed25519_sign(uint8_t sig[64], const void* msg, size_t size, const uint8_t seed[32], uint8_t pk[32])
{
    const Curve& k = curve();
    uint8_t      d[64];
    sha512(seed, 32, d);
    d[0] &= 248;
    d[31] &= 127;
    d[31] |= 64;

    gf p[4];
    scalarbase(p, d, k);
    pack(pk, p);

    // r = SHA-512(prefix || M) mod L, and R = [r]B
    uint8_t        r[64];
    const uint8_t* rparts[2] = { d + 32, (const uint8_t*)msg };
    const size_t   rsizes[2] = { 32, size };
    sha512_parts(rparts, rsizes, 2, r);
    reduce(r);
    scalarbase(p, r, k);
    pack(sig, p);

    // S = (r + SHA-512(R || A || M) * a) mod L
    uint8_t        h[64];
    const uint8_t* hparts[3] = { sig, pk, (const uint8_t*)msg };
    const size_t   hsizes[3] = { 32, 32, size };
    sha512_parts(hparts, hsizes, 3, h);
    reduce(h);
    int64_t x[64] = { 0 };
    for (int i = 0; i < 32; ++i)
        x[i] = (int64_t)r[i];
    for (int i = 0; i < 32; ++i)
        for (int j = 0; j < 32; ++j)
            x[i + j] += (int64_t)h[i] * (int64_t)d[j];
    modL(sig + 32, x);
}

namespace {

std::string base64_encode(const uint8_t* p, size_t n)
{
    static const char* const k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string              out;
    for (size_t i = 0; i < n; i += 3)
    {
        const uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? (uint32_t)p[i + 1] << 8 : 0) |
                           (i + 2 < n ? (uint32_t)p[i + 2] : 0);
        out += k[(v >> 18) & 63];
        out += k[(v >> 12) & 63];
        out += i + 1 < n ? k[(v >> 6) & 63] : '=';
        out += i + 2 < n ? k[v & 63] : '=';
    }
    return out;
}

} // namespace

bool sign_document(const std::string& bytes, const std::string& private_key, std::string& signature_b64,
                   std::string& public_key_b64, std::string& error)
{
    // The PEM `openssl genpkey -algorithm ed25519` writes: a PKCS#8 wrapper of
    // 16 fixed bytes, then the 32-byte seed. Or the seed alone, in base64 or hex.
    std::string s = private_key;
    const size_t begin = s.find("-----BEGIN");
    if (begin != std::string::npos)
    {
        const size_t body = s.find('\n', begin);
        const size_t end  = s.find("-----END", body == std::string::npos ? begin : body);
        if (body == std::string::npos || end == std::string::npos)
        {
            error = "the key file's PEM armour is broken";
            return false;
        }
        s = s.substr(body + 1, end - body - 1);
    }
    s = strip_space(s);
    std::string raw;
    if (s.size() == 64 && s.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
        for (size_t i = 0; i < 64; i += 2)
            raw += (char)strtol(s.substr(i, 2).c_str(), nullptr, 16);
    else
        raw = base64_decode(s);
    static const uint8_t kPkcs8[16] = { 0x30, 0x2e, 0x02, 0x01, 0x00, 0x30, 0x05, 0x06,
                                        0x03, 0x2b, 0x65, 0x70, 0x04, 0x22, 0x04, 0x20 };
    if (raw.size() == 48 && memcmp(raw.data(), kPkcs8, 16) == 0)
        raw = raw.substr(16);
    if (raw.size() != 32)
    {
        error = "not an Ed25519 private key (a PEM from `openssl genpkey -algorithm ed25519`, "
                "or its 32-byte seed)";
        return false;
    }
    uint8_t sig[64], pk[32];
    ed25519_sign(sig, bytes.data(), bytes.size(), (const uint8_t*)raw.data(), pk);
    if (!ed25519_verify(sig, bytes.data(), bytes.size(), pk))
    {
        error = "the signature did not verify against its own key";
        return false;
    }
    signature_b64 = base64_encode(sig, 64);
    // As SubjectPublicKeyInfo, what set_trusted_key() and `openssl pkey -pubout` take.
    static const uint8_t kSpki[12] = { 0x30, 0x2a, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x70, 0x03, 0x21, 0x00 };
    uint8_t              spki[44];
    memcpy(spki, kSpki, 12);
    memcpy(spki + 12, pk, 32);
    public_key_b64 = base64_encode(spki, 44);
    return true;
}

std::unique_ptr<Tree> build_signed(const std::string& text, const std::string& signature, BuildReport& report,
                                   Store* store, const BuildLimits& limits)
{
    if (has_trusted_key() && !verify_signature(text, signature))
    {
        report.errors.push_back(signature.empty() ? "(signature): the document is not signed, and a key is set"
                                                  : "(signature): it does not match the document and the key");
        return nullptr;
    }
    return build(text, report, store, limits);
}

} // namespace dyn
} // namespace dil
