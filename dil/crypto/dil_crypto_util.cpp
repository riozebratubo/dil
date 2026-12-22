// dil::crypto -- random bytes, base64, and the hygiene helpers.

#include "dil/crypto/dil_crypto.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#ifdef _MSC_VER
#pragma comment(lib, "bcrypt")
#endif
#elif defined(__ANDROID__) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__)
#include <stdlib.h>   // arc4random_buf
#define DIL_CRYPTO_ARC4 1
#else
#include <errno.h>
#include <stdio.h>
#include <sys/random.h>
#endif

#include <cstring>

namespace dil {
namespace crypto {

bool random_bytes(void* out, size_t n)
{
    if (n == 0)
        return true;
#if defined(_WIN32)
    unsigned char* p = (unsigned char*)out;
    while (n > 0)
    {
        const ULONG chunk = n > 0x40000000u ? 0x40000000u : (ULONG)n;
        if (BCryptGenRandom(nullptr, p, chunk, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
            return false;
        p += chunk;
        n -= chunk;
    }
    return true;
#elif defined(DIL_CRYPTO_ARC4)
    arc4random_buf(out, n);
    return true;
#else
    unsigned char* p   = (unsigned char*)out;
    size_t         got = 0;
    while (got < n)
    {
        const ssize_t r = getrandom(p + got, n - got, 0);
        if (r < 0)
        {
            if (errno == EINTR)
                continue;
            break;
        }
        got += (size_t)r;
    }
    if (got == n)
        return true;
    // No getrandom (an old kernel, or a seccomp filter): the device.
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f)
        return false;
    const size_t rd = fread(p + got, 1, n - got, f);
    fclose(f);
    return rd == n - got;
#endif
}

std::string random_bytes(size_t n)
{
    std::string out(n, '\0');
    if (n && !random_bytes(&out[0], n))
        return std::string();
    return out;
}

void wipe(void* p, size_t n)
{
    volatile unsigned char* v = (volatile unsigned char*)p;
    while (n--)
        *v++ = 0;
}

void wipe(std::string& s)
{
    if (!s.empty())
        wipe(&s[0], s.size());
    s.clear();
}

bool equal(const void* a, const void* b, size_t n)
{
    const unsigned char* x = (const unsigned char*)a;
    const unsigned char* y = (const unsigned char*)b;
    unsigned             d = 0;
    for (size_t i = 0; i < n; ++i)
        d |= (unsigned)(x[i] ^ y[i]);
    return d == 0;
}

// ---- base64 -------------------------------------------------------------------

namespace {

const char kStd[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
const char kUrl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

std::string encode(const std::string& in, const char* alpha, bool pad)
{
    std::string          out;
    const unsigned char* s = (const unsigned char*)in.data();
    const size_t         n = in.size();
    out.reserve((n + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 3 <= n; i += 3)
    {
        const uint32_t v = ((uint32_t)s[i] << 16) | ((uint32_t)s[i + 1] << 8) | s[i + 2];
        out += alpha[(v >> 18) & 63];
        out += alpha[(v >> 12) & 63];
        out += alpha[(v >> 6) & 63];
        out += alpha[v & 63];
    }
    if (n - i == 1)
    {
        const uint32_t v = (uint32_t)s[i] << 16;
        out += alpha[(v >> 18) & 63];
        out += alpha[(v >> 12) & 63];
        if (pad)
            out += "==";
    }
    else if (n - i == 2)
    {
        const uint32_t v = ((uint32_t)s[i] << 16) | ((uint32_t)s[i + 1] << 8);
        out += alpha[(v >> 18) & 63];
        out += alpha[(v >> 12) & 63];
        out += alpha[(v >> 6) & 63];
        if (pad)
            out += '=';
    }
    return out;
}

int value_of(char ch, bool url)
{
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9') return ch - '0' + 52;
    if (url)
    {
        if (ch == '-') return 62;
        if (ch == '_') return 63;
    }
    else
    {
        if (ch == '+') return 62;
        if (ch == '/') return 63;
    }
    return -1;
}

// `url`: no padding allowed, no whitespace skipped. Otherwise '=' ends the
// data and '\r' '\n' are skipped.
bool decode(const std::string& text, std::string& bytes, bool url)
{
    std::string out;
    out.reserve(text.size() / 4 * 3 + 3);
    uint32_t acc  = 0;
    int      bits = 0;
    size_t   seen = 0;
    bool     done = false;
    for (char ch : text)
    {
        if (!url && (ch == '\n' || ch == '\r'))
            continue;
        if (!url && ch == '=')
        {
            done = true;
            continue;
        }
        if (done)
            return false;   // data after padding
        const int v = value_of(ch, url);
        if (v < 0)
            return false;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        ++seen;
        if (bits >= 8)
        {
            bits -= 8;
            out += (char)((acc >> bits) & 0xff);
        }
    }
    if (seen % 4 == 1)
        return false;   // one character cannot finish a byte
    // Leftover bits must be zero, or the text is not one an encoder made.
    if (bits > 0 && (acc & ((1u << bits) - 1)) != 0)
        return false;
    bytes.swap(out);
    return true;
}

} // namespace

std::string base64url_encode(const std::string& bytes) { return encode(bytes, kUrl, false); }
bool base64url_decode(const std::string& text, std::string& bytes) { return decode(text, bytes, true); }

std::string base64_encode(const std::string& bytes) { return encode(bytes, kStd, true); }
bool base64_decode(const std::string& text, std::string& bytes) { return decode(text, bytes, false); }

} // namespace crypto
} // namespace dil
