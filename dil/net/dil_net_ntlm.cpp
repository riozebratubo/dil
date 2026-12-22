// NTLM, for a proxy that asks for it (MS-NLMP).
//
// Only the client's half, and only the NTLMv2 response: a NEGOTIATE_MESSAGE
// goes out, the proxy answers with a CHALLENGE_MESSAGE, and the
// AUTHENTICATE_MESSAGE carries the NTLMv2 proof -- an HMAC-MD5 keyed by the
// hash of the password over the proxy's challenge, a client challenge, a
// timestamp and the proxy's own target information. No LM, no NTLMv1, no
// signing or sealing: HTTP authentication uses none of it.
//
// MD4 is here because NTLM is the only thing that wants it; MD5 is the Digest
// unit's (digest_md5_hex), which an app answering a proxy links anyway.
// Checked against MS-NLMP 4.2.4's worked example by tests/net-http's suite.
//
// Its own translation unit, reached only from the proxy authentication in
// dil_net_proxyauth.cpp.

#include "dil/net/dil_net_proxy.h"

#include <string.h>
#include <time.h>

#include <random>

namespace dil {
namespace net {
namespace detail {
namespace ntlm {

namespace {

inline uint32_t rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

void put16(std::string& s, uint16_t v)
{
    s += (char)(v & 0xff);
    s += (char)(v >> 8);
}

void put32(std::string& s, uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        s += (char)((v >> (8 * i)) & 0xff);
}

uint16_t get16(const std::string& s, size_t at)
{
    return (uint16_t)((uint8_t)s[at] | ((uint8_t)s[at + 1] << 8));
}

uint32_t get32(const std::string& s, size_t at)
{
    return (uint32_t)(uint8_t)s[at] | ((uint32_t)(uint8_t)s[at + 1] << 8) |
           ((uint32_t)(uint8_t)s[at + 2] << 16) | ((uint32_t)(uint8_t)s[at + 3] << 24);
}

std::string unhex(const std::string& hex)
{
    std::string out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2)
    {
        auto v = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
        out += (char)((v(hex[i]) << 4) | v(hex[i + 1]));
    }
    return out;
}

std::string md5(const std::string& bytes) { return unhex(digest_md5_hex(bytes)); }

std::string random_bytes(size_t n)
{
    std::random_device rd;
    std::string        out;
    while (out.size() < n)
    {
        const uint32_t v = rd();
        for (int i = 0; i < 4 && out.size() < n; ++i)
            out += (char)((v >> (8 * i)) & 0xff);
    }
    return out;
}

// Now, as Windows counts: tenths of a microsecond since 1601.
int64_t filetime_now() { return ((int64_t)time(nullptr) + 11644473600ll) * 10000000ll; }

// Flags this client asks for: Unicode, NTLM, the target's name and
// information, and the session security the server will insist on anyway.
constexpr uint32_t kUnicode          = 0x00000001;
constexpr uint32_t kOem              = 0x00000002;
constexpr uint32_t kRequestTarget    = 0x00000004;
constexpr uint32_t kNtlm             = 0x00000200;
constexpr uint32_t kAlwaysSign       = 0x00008000;
constexpr uint32_t kExtendedSecurity = 0x00080000;
constexpr uint32_t kTargetInfo       = 0x00800000;
constexpr uint32_t k128              = 0x20000000;
constexpr uint32_t k56               = 0x80000000;

const char kSignature[8] = { 'N', 'T', 'L', 'M', 'S', 'S', 'P', '\0' };

} // namespace

//-----------------------------------------------------------------------------
// The hashes
//-----------------------------------------------------------------------------

std::string md4(const std::string& in)
{
    uint32_t a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;

    std::string m = in;
    const uint64_t bits = (uint64_t)in.size() * 8;
    m += (char)(uint8_t)0x80u;
    while (m.size() % 64 != 56)
        m += '\0';
    for (int i = 0; i < 8; ++i)
        m += (char)((bits >> (8 * i)) & 0xff);

    for (size_t off = 0; off < m.size(); off += 64)
    {
        uint32_t x[16];
        for (int i = 0; i < 16; ++i)
            x[i] = get32(m, off + (size_t)i * 4);
        uint32_t a = a0, b = b0, c = c0, d = d0;

        auto f = [](uint32_t x_, uint32_t y, uint32_t z) { return (x_ & y) | (~x_ & z); };
        auto g = [](uint32_t x_, uint32_t y, uint32_t z) { return (x_ & y) | (x_ & z) | (y & z); };
        auto h = [](uint32_t x_, uint32_t y, uint32_t z) { return x_ ^ y ^ z; };

        static const int r1[4] = { 3, 7, 11, 19 };
        for (int i = 0; i < 16; ++i)
        {
            const uint32_t t = rol(a + f(b, c, d) + x[i], r1[i % 4]);
            a = d; d = c; c = b; b = t;
        }
        static const int r2[4] = { 3, 5, 9, 13 };
        static const int o2[16] = { 0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15 };
        for (int i = 0; i < 16; ++i)
        {
            const uint32_t t = rol(a + g(b, c, d) + x[o2[i]] + 0x5a827999u, r2[i % 4]);
            a = d; d = c; c = b; b = t;
        }
        static const int r3[4] = { 3, 9, 11, 15 };
        static const int o3[16] = { 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };
        for (int i = 0; i < 16; ++i)
        {
            const uint32_t t = rol(a + h(b, c, d) + x[o3[i]] + 0x6ed9eba1u, r3[i % 4]);
            a = d; d = c; c = b; b = t;
        }
        a0 += a; b0 += b; c0 += c; d0 += d;
    }

    std::string out;
    put32(out, a0);
    put32(out, b0);
    put32(out, c0);
    put32(out, d0);
    return out;
}

std::string hmac_md5(const std::string& key_in, const std::string& data)
{
    std::string key = key_in.size() > 64 ? md5(key_in) : key_in;
    key.resize(64, '\0');
    std::string ipad(64, '\0'), opad(64, '\0');
    for (size_t i = 0; i < 64; ++i)
    {
        ipad[i] = (char)(key[i] ^ 0x36);
        opad[i] = (char)(key[i] ^ 0x5c);
    }
    return md5(opad + md5(ipad + data));
}

std::string utf16le(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size();)
    {
        const uint8_t c  = (uint8_t)s[i];
        uint32_t      cp = c;
        int           n  = 0;
        if (c >= 0xf0)      { cp = c & 0x07; n = 3; }
        else if (c >= 0xe0) { cp = c & 0x0f; n = 2; }
        else if (c >= 0xc0) { cp = c & 0x1f; n = 1; }
        ++i;
        for (int k = 0; k < n && i < s.size(); ++k, ++i)
            cp = (cp << 6) | ((uint8_t)s[i] & 0x3f);
        if (cp >= 0x10000)
        {
            cp -= 0x10000;
            put16(out, (uint16_t)(0xd800 + (cp >> 10)));
            put16(out, (uint16_t)(0xdc00 + (cp & 0x3ff)));
        }
        else
            put16(out, (uint16_t)cp);
    }
    return out;
}

// NTOWFv2: HMAC-MD5 keyed by MD4 of the password, over the upper-cased user
// name and the domain as given. Upper-casing is ASCII's: a name outside it is
// compared as typed, which is what a proxy with such users would need told.
std::string ntowf_v2(const std::string& user, const std::string& domain, const std::string& password)
{
    std::string upper = user;
    for (char& c : upper)
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
    return hmac_md5(md4(utf16le(password)), utf16le(upper + domain));
}

std::string nt_proof(const std::string& ntowf, const std::string& server8, const std::string& temp)
{
    return hmac_md5(ntowf, server8 + temp);
}

std::string lm_v2(const std::string& ntowf, const std::string& server8, const std::string& client8)
{
    return hmac_md5(ntowf, server8 + client8) + client8;
}

//-----------------------------------------------------------------------------
// The messages
//-----------------------------------------------------------------------------

std::string negotiate_message()
{
    std::string m(kSignature, 8);
    put32(m, 1);
    put32(m, kUnicode | kOem | kRequestTarget | kNtlm | kAlwaysSign | kExtendedSecurity | k128 | k56);
    // Domain and workstation: empty security buffers.
    for (int i = 0; i < 2; ++i)
    {
        put16(m, 0);
        put16(m, 0);
        put32(m, 0);
    }
    return m;
}

bool authenticate_message(const std::string& challenge, const std::string& user, const std::string& domain,
                          const std::string& password, const std::string& workstation, std::string& out,
                          const std::string& client8_in, int64_t filetime)
{
    if (challenge.size() < 32 || memcmp(challenge.data(), kSignature, 8) != 0 || get32(challenge, 8) != 2)
        return false;
    const uint32_t    flags   = get32(challenge, 20);
    const std::string server8 = challenge.substr(24, 8);

    std::string target_info;
    if ((flags & kTargetInfo) && challenge.size() >= 48)
    {
        const uint16_t len = get16(challenge, 40);
        const uint32_t off = get32(challenge, 44);
        // Each bound on its own: the sum can wrap where size_t is 32 bits, and
        // a proxy's offset is not to be trusted with this process's stack.
        if (off <= challenge.size() && len <= challenge.size() - off)
            target_info = challenge.substr(off, len);
    }

    // The proxy's own clock, when it sent one (MsvAvTimestamp, AvId 7): then
    // the LM response is left empty, as MS-NLMP 3.1.5.1.2 says.
    bool server_time = false;
    for (size_t at = 0; at + 4 <= target_info.size();)
    {
        const uint16_t id  = get16(target_info, at);
        const uint16_t len = get16(target_info, at + 2);
        if (id == 0)
            break;
        if (id == 7 && len == 8 && at + 12 <= target_info.size() && filetime < 0)
        {
            // Unsigned while it is put together: the server's eight bytes may
            // set the top bit, and a signed shift past it is undefined.
            uint64_t bits = 0;
            for (int i = 7; i >= 0; --i)
                bits = (bits << 8) | (uint8_t)target_info[at + 4 + (size_t)i];
            filetime = (int64_t)bits;
            server_time = true;
        }
        at += 4 + (size_t)len;
    }
    if (filetime < 0)
        filetime = filetime_now();

    const std::string client8 = client8_in.size() == 8 ? client8_in : random_bytes(8);
    const std::string ntowf   = ntowf_v2(user, domain, password);

    std::string temp;
    temp += (char)1;
    temp += (char)1;
    put16(temp, 0);
    put32(temp, 0);
    for (int i = 0; i < 8; ++i)
        temp += (char)(((uint64_t)filetime >> (8 * i)) & 0xff);
    temp += client8;
    put32(temp, 0);
    temp += target_info;
    put32(temp, 0);

    const std::string nt = nt_proof(ntowf, server8, temp) + temp;
    const std::string lm = server_time ? std::string(24, '\0') : lm_v2(ntowf, server8, client8);

    const std::string d  = utf16le(domain);
    const std::string u  = utf16le(user);
    const std::string ws = utf16le(workstation);

    // 64 bytes of header (no version, no MIC), then the payload in order.
    std::string m(kSignature, 8);
    put32(m, 3);
    uint32_t offset  = 64;
    auto     buffer  = [&](const std::string& field) {
        put16(m, (uint16_t)field.size());
        put16(m, (uint16_t)field.size());
        put32(m, offset);
        offset += (uint32_t)field.size();
    };
    buffer(lm);
    buffer(nt);
    buffer(d);
    buffer(u);
    buffer(ws);
    buffer(std::string());   // no session key
    put32(m, (flags & (kUnicode | kNtlm | kAlwaysSign | kExtendedSecurity | kTargetInfo | k128 | k56)) |
                 kUnicode | kNtlm);
    m += lm;
    m += nt;
    m += d;
    m += u;
    m += ws;
    out = m;
    return true;
}

} // namespace ntlm
} // namespace detail
} // namespace net
} // namespace dil
