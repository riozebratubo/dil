// dil::crypto known answers: the RFC / NIST vectors, then vectors.inc
// (make_vectors.py: hashlib, hmac and `cryptography`, i.e. OpenSSL). AES-GCM is
// run twice, on the CPU's instructions and forced into software. Ends with
// the time Argon2id takes at an app' parameters (t=3, 64 MiB, p=1).
//
// Prints one line per failure and a summary; exit code = failures.
//
// Built for Windows by crypto-vectors.ps1; for the phone by crypto-vectors-android.ps1.

#include "dil/crypto/dil_crypto.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>

using namespace dil::crypto;

namespace {

struct HashCase
{
    const char* msg;
    const char* digest;
};
struct KeyedCase
{
    const char* key;
    const char* msg;
    int         out_len;
    const char* digest;
};
struct Argon2Case
{
    unsigned    t, m, p;
    const char *pw, *salt, *secret, *ad, *tag;
};
struct GcmCase
{
    const char *key, *nonce, *aad, *plain, *sealed;
};

#include "vectors.inc"

int failures = 0;
int passes   = 0;

std::string unhex(const char* h)
{
    std::string out;
    for (size_t i = 0; h[i] && h[i + 1]; i += 2)
    {
        auto v = [](char ch) { return ch <= '9' ? ch - '0' : (ch | 0x20) - 'a' + 10; };
        out += (char)((v(h[i]) << 4) | v(h[i + 1]));
    }
    return out;
}

std::string hex(const std::string& b)
{
    static const char* d = "0123456789abcdef";
    std::string        out;
    for (unsigned char ch : b)
    {
        out += d[ch >> 4];
        out += d[ch & 15];
    }
    return out;
}

void check(bool ok, const char* what, int i, const std::string& got = std::string(),
           const std::string& want = std::string())
{
    if (ok)
    {
        ++passes;
        return;
    }
    ++failures;
    printf("FAIL %s #%d\n", what, i);
    if (!got.empty() || !want.empty())
        printf("   got  %s\n   want %s\n", got.c_str(), want.c_str());
}

void fixed_vectors()
{
    // FIPS 180-4 / RFC 4231 case 2.
    check(hex(sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "sha256 abc", 0, hex(sha256("abc")));
    // RFC 1321 A.5, FIPS 180-4 examples.
    check(hex(md5("abc")) == "900150983cd24fb0d6963f7d28e17f72", "md5 abc", 0, hex(md5("abc")));
    check(hex(md5("")) == "d41d8cd98f00b204e9800998ecf8427e", "md5 empty", 0, hex(md5("")));
    check(hex(sha1("abc")) == "a9993e364706816aba3e25717850c26c9cd0d89d", "sha1 abc", 0, hex(sha1("abc")));
    check(hex(sha1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
              "84983e441c3bd26ebaae4aa1f95129e5e54670f1",
          "sha1 448 bits", 0);
    check(hex(hmac_sha256("Jefe", "what do ya want for nothing?")) ==
              "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",
          "hmac rfc4231", 2);

    // RFC 7693 appendix A.
    check(hex(blake2b("abc", 64)) ==
              "ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d1"
              "7d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923",
          "blake2b abc", 0, hex(blake2b("abc", 64)));

    // RFC 9106 section 5.3.
    Argon2Params p;
    p.t_cost       = 3;
    p.m_cost_kib   = 32;
    p.parallelism  = 4;
    const std::string tag = argon2id(std::string(32, '\x01'), std::string(16, '\x02'), p, 32,
                                     std::string(8, '\x03'), std::string(12, '\x04'));
    check(hex(tag) == "0d640df58d78766c08c037a34a8b53c9d01ef0452d75b65eb52520e96b01e659",
          "argon2id rfc9106", 0, hex(tag), "0d640df58d78766c08c037a34a8b53c9d01ef0452d75b65eb52520e96b01e659");

    // GCM spec test cases 13 and 14 (AES-256).
    std::string s;
    aes256gcm_seal(std::string(32, '\0'), std::string(12, '\0'), "", "", s);
    check(hex(s) == "530f8afbc74536b9a963b4f1c4cb738b", "gcm tc13", 13, hex(s));
    aes256gcm_seal(std::string(32, '\0'), std::string(12, '\0'), "", std::string(16, '\0'), s);
    check(hex(s) == "cea7403d4d606b6e074ec5d3baf39d18d0d1c8a799996bf0265b98b5d48ab919", "gcm tc14", 14,
          hex(s));
}

void generated_vectors()
{
    int i = 0;
    for (const HashCase& h : kSha256)
    {
        const std::string got = hex(sha256(unhex(h.msg)));
        check(got == h.digest, "sha256", i++, got, h.digest);
    }
    i = 0;
    for (const HashCase& h : kMd5)
    {
        const std::string got = hex(md5(unhex(h.msg)));
        check(got == h.digest, "md5", i++, got, h.digest);
    }
    i = 0;
    for (const HashCase& h : kSha1)
    {
        const std::string got = hex(sha1(unhex(h.msg)));
        check(got == h.digest, "sha1", i++, got, h.digest);
    }
    i = 0;
    for (const KeyedCase& h : kHmac)
    {
        const std::string got = hex(hmac_sha256(unhex(h.key), unhex(h.msg)));
        check(got == h.digest, "hmac", i++, got, h.digest);
    }
    i = 0;
    for (const KeyedCase& h : kBlake2b)
    {
        const std::string got = hex(blake2b(unhex(h.msg), (size_t)h.out_len, unhex(h.key)));
        check(got == h.digest, "blake2b", i++, got, h.digest);
    }
    i = 0;
    for (const Argon2Case& a : kArgon2)
    {
        Argon2Params p;
        p.t_cost              = a.t;
        p.m_cost_kib          = a.m;
        p.parallelism         = a.p;
        const std::string want = a.tag;
        const std::string got =
            hex(argon2id(unhex(a.pw), unhex(a.salt), p, want.size() / 2, unhex(a.secret), unhex(a.ad)));
        check(got == want, "argon2id", i++, got, want);
    }
}

void gcm_vectors(const char* lane)
{
    int i = 0;
    for (const GcmCase& g : kGcm)
    {
        const std::string key = unhex(g.key), nonce = unhex(g.nonce), aad = unhex(g.aad);
        const std::string plain = unhex(g.plain), want = g.sealed;
        std::string       sealed, opened;
        const bool        ok = aes256gcm_seal(key, nonce, aad, plain, sealed);
        char              what[64];
        snprintf(what, sizeof what, "gcm seal (%s)", lane);
        check(ok && hex(sealed) == want, what, i, hex(sealed).substr(0, 80), want.substr(0, 80));

        snprintf(what, sizeof what, "gcm open (%s)", lane);
        check(aes256gcm_open(key, nonce, aad, unhex(g.sealed), opened) && opened == plain, what, i);

        // Every kind of tampering fails, and leaves `opened` alone.
        std::string bad = unhex(g.sealed);
        bad[bad.size() / 2] ^= 1;
        opened = "untouched";
        snprintf(what, sizeof what, "gcm tamper data (%s)", lane);
        check(!aes256gcm_open(key, nonce, aad, bad, opened) && opened == "untouched", what, i);
        std::string bad_aad = aad + "x";
        snprintf(what, sizeof what, "gcm tamper aad (%s)", lane);
        check(!aes256gcm_open(key, nonce, bad_aad, unhex(g.sealed), opened), what, i);
        std::string bad_nonce = nonce;
        bad_nonce[0] ^= 0x80;
        snprintf(what, sizeof what, "gcm tamper nonce (%s)", lane);
        check(!aes256gcm_open(key, bad_nonce, aad, unhex(g.sealed), opened), what, i);
        ++i;
    }
}

void misc()
{
    // The streaming hashers fed in pieces of every size from 1 to 130 (across
    // and inside the 64-byte blocks) give what one call over the whole gives.
    {
        std::string data;
        for (int k = 0; k < 3001; ++k)
            data += (char)(k * 131 + (k >> 3));
        for (size_t piece = 1; piece <= 130; ++piece)
        {
            Md5    m;
            Sha1   s1;
            Sha256 s2;
            for (size_t at = 0; at < data.size(); at += piece)
            {
                const size_t n = std::min(piece, data.size() - at);
                m.update(data.data() + at, n);
                s1.update(data.data() + at, n);
                s2.update(data.data() + at, n);
            }
            check(m.finish() == md5(data), "md5 streamed", (int)piece);
            check(s1.finish() == sha1(data), "sha1 streamed", (int)piece);
            check(s2.finish() == sha256(data), "sha256 streamed", (int)piece);
        }
    }
    // base64url round trips at every length mod 3, and bad input.
    for (int n = 0; n < 70; ++n)
    {
        const std::string b = random_bytes((size_t)n);
        std::string       back;
        check((int)b.size() == n && base64url_decode(base64url_encode(b), back) && back == b, "b64url rt", n);
        check(base64_decode(base64_encode(b), back) && back == b, "b64 rt", n);
    }
    std::string out;
    check(!base64url_decode("ab+c", out), "b64url rejects +", 0);
    check(!base64url_decode("a", out), "b64url rejects 1 char", 0);
    check(!base64url_decode("ab=", out), "b64url rejects padding", 0);
    check(base64_decode("aGVs\nbG8=", out) && out == "hello", "b64 skips newline", 0);
    check(base64url_encode(std::string("\xfb\xff", 2)) == "-_8", "b64url alphabet", 0, base64url_encode("\xfb\xff"));
    check(random_bytes(32) != random_bytes(32), "random differs", 0);

    // Wrong sizes are refused, not crashed on.
    std::string s;
    check(!aes256gcm_seal(std::string(31, 'k'), std::string(12, 'n'), "", "x", s), "gcm short key", 0);
    check(!aes256gcm_seal(std::string(32, 'k'), std::string(16, 'n'), "", "x", s), "gcm long nonce", 0);
    check(!aes256gcm_open(std::string(32, 'k'), std::string(12, 'n'), "", "short", s), "gcm short sealed", 0);
    Argon2Params p;
    p.m_cost_kib = 4;
    check(argon2id("pw", "saltsalt", p, 32).empty(), "argon2 tiny memory refused", 0);
    p.m_cost_kib = 64;
    check(argon2id("pw", "short", p, 32).empty(), "argon2 short salt refused", 0);
}

double ms_since(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

int main(int argc, char** argv)
{
    const bool quick = argc > 1 && strcmp(argv[1], "--quick") == 0;

    fixed_vectors();
    generated_vectors();
    misc();

    const bool hw = aes_hardware();
    gcm_vectors(hw ? "hardware" : "software");
    if (hw)
    {
        aes_force_software(true);
        fixed_vectors();
        gcm_vectors("software");
        aes_force_software(false);
    }

    printf("aes hardware: %s\n", hw ? "yes" : "no");
    printf("%d passed, %d failed\n", passes, failures);

    if (!quick)
    {
        // What the app does once per device: t=3, 64 MiB, one lane.
        Argon2Params p;
        auto         t0 = std::chrono::steady_clock::now();
        const std::string k = argon2id("correct horse battery staple", std::string(16, 's'), p, 32);
        printf("argon2id t=3 m=64MiB p=1: %.0f ms (%s)\n", ms_since(t0), k.size() == 32 ? "ok" : "FAILED");

        // Sealing speed, both lanes.
        const std::string key = random_bytes(32), nonce = random_bytes(12), data(1 << 20, 'x');
        std::string       sealed;
        for (int lane = 0; lane < (hw ? 2 : 1); ++lane)
        {
            aes_force_software(lane == 1);
            t0 = std::chrono::steady_clock::now();
            aes256gcm_seal(key, nonce, "", data, sealed);
            printf("aes-256-gcm 1 MiB (%s): %.1f ms\n", lane == 0 && hw ? "hardware" : "software", ms_since(t0));
        }
        aes_force_software(false);
    }
    return failures;
}
