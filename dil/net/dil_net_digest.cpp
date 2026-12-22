// HTTP Digest authentication (RFC 7616, and RFC 2617's without a qop), and
// `Any`: answer whichever of Digest and Basic the server asks for.
//
// Done in dil::net, above both backends, because neither platform will do it
// for a plain request: java.net.HttpURLConnection only does it through a
// process-wide java.net.Authenticator, and WinHTTP only through
// WinHttpSetCredentials -- two different ways to be wrong about the same
// header. calibre's content server uses Digest by default over plain HTTP, so
// an app that talks to one has to.
//
// What is here: the challenge parser, MD5 and SHA-256 (nothing else in DIL
// carries a hash on the frame side -- a pin is hashed by the platform), the
// answer, and a small per-origin memory of what each server last asked. The
// memory is why a sync of 287 covers costs 287 requests and not 574: the first
// request to an origin is answered after a 401, and the rest go out already
// carrying an answer, with an nc that counts up. A server that has forgotten
// the nonce says so with a fresh challenge, which is answered once.
//
// The core reaches all of it through two function pointers (dil_net.h,
// detail::set_auth_hooks), installed by the first thing here that is called;
// an app that never sets credentials links none of this.
//
// What it does not do: auth-int (it would need the body hashed first),
// SHA-512-256, and `userhash`. A server that offers only those is not answered.
//
// Credentials are answered only to the origin the request was made to. A
// redirect to somewhere else is followed without them.

#include "dil/net/dil_net.h"
#include "dil/net/dil_net_proxy.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <vector>

namespace dil {
namespace net {

//-----------------------------------------------------------------------------
// MD5 and SHA-256
//-----------------------------------------------------------------------------

namespace {

inline uint32_t rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
inline uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

std::string hex(const uint8_t* p, size_t n)
{
    static const char* kHex = "0123456789abcdef";
    std::string        s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; ++i)
    {
        s += kHex[p[i] >> 4];
        s += kHex[p[i] & 15];
    }
    return s;
}

// The padding and length both hashes share, as a function of how their blocks
// are turned into state. `big` is the byte order of the length.
template <typename Block>
void md_pad_and_run(const std::string& in, bool big, Block block)
{
    std::string m = in;
    m += (char)(unsigned char)0x80;
    while (m.size() % 64 != 56)
        m += (char)0;
    const uint64_t bits = (uint64_t)in.size() * 8;
    for (int i = 0; i < 8; ++i)
        m += (char)(big ? (bits >> (56 - 8 * i)) & 0xff : (bits >> (8 * i)) & 0xff);
    for (size_t at = 0; at < m.size(); at += 64)
        block((const uint8_t*)m.data() + at);
}

std::string md5_hex(const std::string& in)
{
    // floor(2^32 * abs(sin(i + 1))), RFC 1321's table. Written out rather
    // than computed on first use: that was a lazily filled static, which two
    // workers answering two challenges at once could read half-made.
    static const uint32_t K[64] = {
        0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
        0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu, 0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
        0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
        0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
        0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu, 0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
        0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
        0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
        0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u, 0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
    };
    static const int S[64] = { 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                               5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                               4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                               6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21 };

    uint32_t h[4] = { 0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u };
    md_pad_and_run(in, false, [&](const uint8_t* p) {
        uint32_t w[16];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t)p[i * 4] | (uint32_t)p[i * 4 + 1] << 8 | (uint32_t)p[i * 4 + 2] << 16 |
                   (uint32_t)p[i * 4 + 3] << 24;
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; ++i)
        {
            uint32_t f;
            int      g;
            if (i < 16)      { f = (b & c) | (~b & d);  g = i; }
            else if (i < 32) { f = (d & b) | (~d & c);  g = (5 * i + 1) % 16; }
            else if (i < 48) { f = b ^ c ^ d;           g = (3 * i + 5) % 16; }
            else             { f = c ^ (b | ~d);        g = (7 * i) % 16; }
            const uint32_t next = b + rol(a + f + K[i] + w[g], S[i]);
            a = d;
            d = c;
            c = b;
            b = next;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
    });

    uint8_t out[16];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            out[i * 4 + j] = (uint8_t)(h[i] >> (8 * j));
    return hex(out, 16);
}

std::string sha256_hex(const std::string& in)
{
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
    };

    uint32_t h[8] = { 0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                      0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u };
    md_pad_and_run(in, true, [&](const uint8_t* p) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 |
                   (uint32_t)p[i * 4 + 2] << 8 | (uint32_t)p[i * 4 + 3];
        for (int i = 16; i < 64; ++i)
        {
            const uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i]              = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t v[8];
        memcpy(v, h, sizeof v);
        for (int i = 0; i < 64; ++i)
        {
            const uint32_t S1  = ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25);
            const uint32_t ch  = (v[4] & v[5]) ^ (~v[4] & v[6]);
            const uint32_t t1  = v[7] + S1 + ch + K[i] + w[i];
            const uint32_t S0  = ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22);
            const uint32_t maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
            const uint32_t t2  = S0 + maj;
            v[7] = v[6];
            v[6] = v[5];
            v[5] = v[4];
            v[4] = v[3] + t1;
            v[3] = v[2];
            v[2] = v[1];
            v[1] = v[0];
            v[0] = t1 + t2;
        }
        for (int i = 0; i < 8; ++i)
            h[i] += v[i];
    });

    uint8_t out[32];
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 4; ++j)
            out[i * 4 + j] = (uint8_t)(h[i] >> (24 - 8 * j));
    return hex(out, 32);
}

} // namespace

// Public for the tests, which check both against the published vectors.
std::string digest_md5_hex(const std::string& bytes) { return md5_hex(bytes); }
std::string digest_sha256_hex(const std::string& bytes) { return sha256_hex(bytes); }

//-----------------------------------------------------------------------------
// Reading a challenge
//-----------------------------------------------------------------------------

namespace {

char lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

std::string lower(std::string s)
{
    for (char& c : s)
        c = lc(c);
    return s;
}

bool is_space(char c) { return c == ' ' || c == '\t'; }

enum class Algo
{
    None,        // unsupported
    Md5,
    Md5Sess,
    Sha256,
    Sha256Sess
};

struct Challenge
{
    bool        digest = false;   // else Basic
    bool        known  = true;    // Digest or Basic; anything else is dropped after parsing
    std::string realm;
    std::string nonce;
    std::string opaque;
    Algo        algorithm  = Algo::Md5;
    std::string algorithm_name = "MD5";   // as the server spelled it, sent back as it was
    bool        has_qop    = false;       // the challenge offered a qop at all
    bool        qop_auth   = false;       // ...and auth is one of them
    bool        stale      = false;
    bool        userhash   = false;

    // Whether there is anything here that can be answered.
    bool usable() const
    {
        if (!digest)
            return true;
        if (algorithm == Algo::None || nonce.empty() || userhash)
            return false;
        return !has_qop || qop_auth;   // auth-int alone cannot be answered
    }
};

// The header value is a list of challenges: a scheme, then name=value
// parameters, and the next scheme starts at the next token with no '=' after
// it. Everything is comma separated, which is what makes it more than a split.
std::vector<Challenge> parse_challenges(const Headers& h, const char* header = "WWW-Authenticate")
{
    std::vector<Challenge> out;

    for (const std::string& value : h.all(header))
    {
        size_t i = 0;
        const size_t n = value.size();
        Challenge*   cur = nullptr;

        auto skip = [&]() {
            while (i < n && (is_space(value[i]) || value[i] == ','))
                ++i;
        };

        for (;;)
        {
            skip();
            if (i >= n)
                break;

            // A token, then either '=' (a parameter of the current challenge)
            // or something else (a new scheme).
            const size_t start = i;
            while (i < n && !is_space(value[i]) && value[i] != '=' && value[i] != ',')
                ++i;
            const std::string token = value.substr(start, i - start);
            if (token.empty())
            {
                ++i;   // a stray '=' or the like; never stand still
                continue;
            }

            size_t j = i;
            while (j < n && is_space(value[j]))
                ++j;

            if (j < n && value[j] == '=' && cur)
            {
                i = j + 1;
                while (i < n && is_space(value[i]))
                    ++i;

                std::string val;
                if (i < n && value[i] == '"')
                {
                    ++i;
                    while (i < n && value[i] != '"')
                    {
                        if (value[i] == '\\' && i + 1 < n)
                            ++i;
                        val += value[i++];
                    }
                    if (i < n)
                        ++i;   // the closing quote
                }
                else
                {
                    const size_t vs = i;
                    while (i < n && value[i] != ',' && !is_space(value[i]))
                        ++i;
                    val = value.substr(vs, i - vs);
                }

                const std::string name = lower(token);
                if (name == "realm")
                    cur->realm = val;
                else if (name == "nonce")
                    cur->nonce = val;
                else if (name == "opaque")
                    cur->opaque = val;
                else if (name == "stale")
                    cur->stale = lower(val) == "true";
                else if (name == "userhash")
                    cur->userhash = lower(val) == "true";
                else if (name == "algorithm")
                {
                    cur->algorithm_name = val;
                    const std::string a = lower(val);
                    cur->algorithm = a == "md5"            ? Algo::Md5
                                     : a == "md5-sess"     ? Algo::Md5Sess
                                     : a == "sha-256"      ? Algo::Sha256
                                     : a == "sha-256-sess" ? Algo::Sha256Sess
                                                           : Algo::None;
                }
                else if (name == "qop")
                {
                    cur->has_qop = true;
                    // "auth,auth-int": a list inside the quoted value.
                    size_t k = 0;
                    while (k <= val.size())
                    {
                        size_t e = val.find(',', k);
                        if (e == std::string::npos)
                            e = val.size();
                        std::string q = val.substr(k, e - k);
                        while (!q.empty() && is_space(q.front()))
                            q.erase(q.begin());
                        while (!q.empty() && is_space(q.back()))
                            q.pop_back();
                        if (lower(q) == "auth")
                            cur->qop_auth = true;
                        k = e + 1;
                    }
                }
                continue;
            }

            // A scheme. Anything but Digest and Basic is not for us, but is
            // still a boundary, so the parameters after it are not misread.
            const std::string scheme = lower(token);
            out.emplace_back();
            cur         = &out.back();
            cur->digest = scheme == "digest";
            cur->known  = cur->digest || scheme == "basic";
        }
    }

    for (size_t i = 0; i < out.size();)
    {
        if (out[i].known)
            ++i;
        else
            out.erase(out.begin() + (long)i);
    }
    return out;
}

// The strongest Digest challenge that can be answered, or null.
const Challenge* best_digest(const std::vector<Challenge>& all)
{
    const Challenge* best   = nullptr;
    int              best_r = -1;
    for (const Challenge& c : all)
    {
        if (!c.digest || !c.usable())
            continue;
        const int rank = (c.algorithm == Algo::Sha256 || c.algorithm == Algo::Sha256Sess) ? 2 : 1;
        if (rank > best_r)
        {
            best   = &c;
            best_r = rank;
        }
    }
    return best;
}

const Challenge* first_basic(const std::vector<Challenge>& all)
{
    for (const Challenge& c : all)
        if (!c.digest)
            return &c;
    return nullptr;
}

//-----------------------------------------------------------------------------
// The answer
//-----------------------------------------------------------------------------

std::string quote(const std::string& s)
{
    std::string out = "\"";
    for (char c : s)
    {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    out += '"';
    return out;
}

std::string hash_hex(Algo a, const std::string& in)
{
    return (a == Algo::Sha256 || a == Algo::Sha256Sess) ? sha256_hex(in) : md5_hex(in);
}

// A client nonce. Not a secret -- the server is sent it -- but it should not
// repeat and should not be guessable from the last one, so it is a hash of a
// counter, the clock and an address, which is unpredictable enough for what a
// cnonce protects against (a chosen-plaintext attack on the password).
std::string make_cnonce()
{
    static std::atomic<uint64_t> counter{ 0x243f6a8885a308d3ull };
    const uint64_t               n = counter.fetch_add(0x9e3779b97f4a7c15ull);
    const auto                   t = std::chrono::steady_clock::now().time_since_epoch().count();
    char                         buf[80];
    snprintf(buf, sizeof buf, "%llx:%llx:%p", (unsigned long long)n, (unsigned long long)t,
             (const void*)&counter);
    return sha256_hex(buf).substr(0, 16);
}

// What one server last asked, and how far the nc has counted since.
struct Entry
{
    std::string key;    // origin + '\n' + user
    Challenge   ch;
    uint32_t    nc = 0;
    uint64_t    stamp = 0;   // for evicting the least recently used
};

struct Cache
{
    std::mutex         m;
    std::vector<Entry> items;
    uint64_t           clock = 0;
};

// Namespace scope, not a function-local static: DIL is built with
// -fno-threadsafe-statics, and the first to reach this is a worker thread --
// possibly two at once. Built before main instead, while there is one thread.
Cache g_cache;

Cache& learnt() { return g_cache; }

constexpr size_t kCacheMax = 32;

// scheme://host:port with the port always spelled, so that http://h and
// http://h:80 are one server.
std::string origin_of(const std::string& url)
{
    Url u;
    if (!Url::parse(url, u))
        return std::string();
    return u.scheme + "://" + u.host + ":" + std::to_string(u.effective_port());
}

// What goes on the request line, which is what `uri` has to say. The hop's URL
// is the one already escaped for the wire (perform_hops' escape_wire()), and
// every backend sends its path and query as they stand -- WinHTTP too, with
// its own escaping turned off (review 2026-11-21b B2).
std::string target_of(const std::string& url)
{
    Url u;
    if (!Url::parse(url, u))
        return "/";
    std::string t = u.path.empty() ? "/" : u.path;
    if (!u.query.empty())
        t += "?" + u.query;
    return t;
}

// The Authorization header value for one challenge. `nc` is the count to use
// and is ignored without a qop.
std::string digest_response_of(const Challenge& c, const std::string& user,
                               const std::string& password, const std::string& method,
                               const std::string& uri, uint32_t nc, const std::string& cnonce)
{
    std::string ha1 = hash_hex(c.algorithm, user + ":" + c.realm + ":" + password);
    if (c.algorithm == Algo::Md5Sess || c.algorithm == Algo::Sha256Sess)
        ha1 = hash_hex(c.algorithm, ha1 + ":" + c.nonce + ":" + cnonce);
    const std::string ha2 = hash_hex(c.algorithm, method + ":" + uri);

    char nc_text[16];
    snprintf(nc_text, sizeof nc_text, "%08x", nc);

    if (c.has_qop)
        return hash_hex(c.algorithm, ha1 + ":" + c.nonce + ":" + nc_text + ":" + cnonce +
                                         ":auth:" + ha2);
    return hash_hex(c.algorithm, ha1 + ":" + c.nonce + ":" + ha2);
}

std::string digest_header(const Challenge& c, const std::string& user, const std::string& password,
                          const std::string& method, const std::string& uri, uint32_t nc)
{
    const std::string cnonce   = make_cnonce();
    const std::string response = digest_response_of(c, user, password, method, uri, nc, cnonce);

    char nc_text[16];
    snprintf(nc_text, sizeof nc_text, "%08x", nc);

    std::string h = "Digest username=" + quote(user) + ", realm=" + quote(c.realm) +
                    ", nonce=" + quote(c.nonce) + ", uri=" + quote(uri) +
                    ", algorithm=" + c.algorithm_name;
    if (c.has_qop)
        h += std::string(", qop=auth, nc=") + nc_text + ", cnonce=" + quote(cnonce);
    h += ", response=" + quote(response);
    if (!c.opaque.empty())
        h += ", opaque=" + quote(c.opaque);
    return h;
}

Entry* find_entry(Cache& c, const std::string& key)
{
    for (Entry& e : c.items)
        if (e.key == key)
            return &e;
    return nullptr;
}

void forget(const std::string& key)
{
    Cache&                      c = learnt();
    std::lock_guard<std::mutex> lock(c.m);
    for (size_t i = 0; i < c.items.size(); ++i)
        if (c.items[i].key == key)
        {
            c.items.erase(c.items.begin() + (long)i);
            return;
        }
}

void remember(const std::string& key, const Challenge& ch)
{
    Cache&                      c = learnt();
    std::lock_guard<std::mutex> lock(c.m);
    Entry*                      e = find_entry(c, key);
    if (!e)
    {
        if (c.items.size() >= kCacheMax)
        {
            size_t oldest = 0;
            for (size_t i = 1; i < c.items.size(); ++i)
                if (c.items[i].stamp < c.items[oldest].stamp)
                    oldest = i;
            c.items.erase(c.items.begin() + (long)oldest);
        }
        c.items.emplace_back();
        e      = &c.items.back();
        e->key = key;
    }
    e->ch    = ch;
    e->nc    = 0;
    e->stamp = ++c.clock;
}

// The hop's Authorization from what is remembered about its origin, or false
// if nothing is.
bool pre(const Request& original, Request& hop)
{
    const std::string origin = origin_of(hop.url);
    if (origin.empty() || origin != origin_of(original.url))
        return false;

    const std::string key = origin + "\n" + original.auth_user;
    Challenge         ch;
    uint32_t          nc = 0;
    {
        Cache&                      c = learnt();
        std::lock_guard<std::mutex> lock(c.m);
        Entry*                      e = find_entry(c, key);
        if (!e)
            return false;
        e->stamp = ++c.clock;
        // A Basic challenge learnt by an Any request is not this request's to
        // answer when it asked for Digest alone: the password would go out in
        // the clear where the app chose Digest to keep it from doing so.
        if (!e->ch.digest && original.auth_scheme != AuthScheme::Any)
            return false;
        ch       = e->ch;
        nc       = ++e->nc;
    }

    if (!ch.digest)
        hop.headers.set("Authorization",
                        "Basic " + base64_encode(original.auth_user + ":" + original.auth_password));
    else
        hop.headers.set("Authorization",
                        digest_header(ch, original.auth_user, original.auth_password,
                                      method_name(hop.method), target_of(hop.url), nc));
    return true;
}

// After a 401.
bool answer(const Request& original, Request& hop, const Response& out, bool preauthorized,
            int tries)
{
    const std::string origin = origin_of(hop.url);
    if (origin.empty() || origin != origin_of(original.url))
        return false;   // never to somewhere a redirect led

    // A request whose body cannot be sent again cannot be answered: the first
    // send drained it and DIL cannot rewind the app's callback.
    if (original.body_source && !original.body_open)
        return false;

    const std::string key = origin + "\n" + original.auth_user;

    const std::vector<Challenge> all = parse_challenges(out.headers);
    const Challenge*             pick = best_digest(all);
    if (!pick && original.auth_scheme == AuthScheme::Any)
        pick = first_basic(all);
    if (!pick)
    {
        forget(key);
        return false;   // nothing the server asked for is something we speak
    }

    // A fresh answer was already given and it was refused. That is the wrong
    // password -- unless the server says the nonce merely went stale, which is
    // its way of asking for the same answer over a new nonce.
    if (tries >= 1 && !preauthorized)
    {
        if (!(pick->digest && pick->stale && tries < 2))
        {
            forget(key);   // what the cache holds did not work
            return false;
        }
    }

    remember(key, *pick);

    uint32_t nc = 0;
    {
        Cache&                      c = learnt();
        std::lock_guard<std::mutex> lock(c.m);
        Entry*                      e = find_entry(c, key);
        nc                            = e ? ++e->nc : 1;
    }

    if (!pick->digest)
        hop.headers.set("Authorization",
                        "Basic " + base64_encode(original.auth_user + ":" + original.auth_password));
    else
        hop.headers.set("Authorization",
                        digest_header(*pick, original.auth_user, original.auth_password,
                                      method_name(hop.method), target_of(hop.url), nc));
    return true;
}

void install() { detail::set_auth_hooks(&pre, &answer); }

} // namespace

// The `response` value for a set of facts, exactly as an Authorization header
// carries it -- for the tests, which check it against the examples in the RFCs.
std::string digest_response(const std::string& algorithm, const std::string& user,
                            const std::string& realm, const std::string& password,
                            const std::string& method, const std::string& uri,
                            const std::string& nonce, uint32_t nc, const std::string& cnonce,
                            bool with_qop)
{
    Challenge c;
    c.digest = true;
    c.realm  = realm;
    c.nonce  = nonce;
    c.has_qop = with_qop;
    const std::string a = lower(algorithm);
    c.algorithm = a == "sha-256"      ? Algo::Sha256
                  : a == "sha-256-sess" ? Algo::Sha256Sess
                  : a == "md5-sess"     ? Algo::Md5Sess
                                        : Algo::Md5;
    return digest_response_of(c, user, password, method, uri, nc, cnonce);
}

// A proxy's Digest challenge, answered: the same parse and the same hashes as
// a server's, read from Proxy-Authenticate. The proxy's nonce count is the
// caller's -- one conversation's -- rather than kept here per origin.
namespace detail {

std::string digest_proxy_answer(const Headers& challenge, const std::string& user,
                                const std::string& password, const std::string& method,
                                const std::string& uri, int& nc)
{
    const std::vector<Challenge> all  = parse_challenges(challenge, "Proxy-Authenticate");
    const Challenge*             pick = best_digest(all);
    if (!pick)
        return std::string();
    return digest_header(*pick, user, password, method, uri, (uint32_t)++nc);
}

} // namespace detail

// Forget everything learnt from any server: a logout, or a test.
void digest_forget_all()
{
    Cache&                      c = learnt();
    std::lock_guard<std::mutex> lock(c.m);
    c.items.clear();
}

size_t digest_cache_size()
{
    Cache&                      c = learnt();
    std::lock_guard<std::mutex> lock(c.m);
    return c.items.size();
}

void enable_digest() { install(); }

Request& Request::digest(const std::string& user, const std::string& password)
{
    install();
    auth_scheme   = AuthScheme::Digest;
    auth_user     = user;
    auth_password = password;
    return *this;
}

Request& Request::any_auth(const std::string& user, const std::string& password)
{
    install();
    auth_scheme   = AuthScheme::Any;
    auth_user     = user;
    auth_password = password;
    return *this;
}

Client& Client::digest(const std::string& user, const std::string& password)
{
    install();
    auth_scheme   = AuthScheme::Digest;
    auth_user     = user;
    auth_password = password;
    return *this;
}

Client& Client::any_auth(const std::string& user, const std::string& password)
{
    install();
    auth_scheme   = AuthScheme::Any;
    auth_user     = user;
    auth_password = password;
    return *this;
}

} // namespace net
} // namespace dil
