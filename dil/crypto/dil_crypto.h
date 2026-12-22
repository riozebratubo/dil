// dil::crypto -- the few primitives an app needs to keep data of its own
// encrypted: random bytes, a password-hashing function to turn a passphrase
// into a key, and an authenticated cipher to seal data with that key.
//
//   random_bytes   the operating system's generator (BCryptGenRandom,
//                  getrandom/arc4random_buf, /dev/urandom)
//   sha256, hmac   FIPS 180-4, RFC 2104
//   sha1, md5      FIPS 180-4, RFC 1321 (file checksums only, see below)
//   blake2b        RFC 7693, 1..64 bytes out, optionally keyed
//   argon2id       RFC 9106, version 0x13
//   aes256gcm      NIST SP 800-38D, 96-bit nonces, 128-bit tags
//   base64url      RFC 4648 section 5, without padding
//
// Portable C++: nothing here depends on a platform's crypto library, so a
// sealed blob is byte-for-byte the same whichever platform made it, and opens
// on any other. AES runs on the CPU's AES instructions where it has them
// (AES-NI on x86, the ARMv8 Cryptography Extensions on arm64) and otherwise on
// a constant-time software path; GHASH is constant-time everywhere. Nothing
// branches on, or indexes memory by, a secret.
//
// Own translation units, so an app that names none of this links none of it.
// Any thread; nothing here has state but the cached CPU-feature probe.
//
// Byte strings are std::string, as dil::secret and dil::net carry them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace dil {
namespace crypto {

// ---- random ----------------------------------------------------------------

// `n` bytes from the operating system's generator. False only when the
// platform refused, which on a working system it does not.
bool        random_bytes(void* out, size_t n);
std::string random_bytes(size_t n);   // empty when the platform refused

// ---- hashes ----------------------------------------------------------------

std::string sha256(const std::string& data);   // 32 bytes
std::string hmac_sha256(const std::string& key, const std::string& data);

// MD5 (RFC 1321) and SHA-1 (FIPS 180-4): broken against an attacker, so never
// for anything secret or signed -- only to name a file's content the way
// download pages, SFV/md5sum lists and git still do.
std::string md5(const std::string& data);    // 16 bytes
std::string sha1(const std::string& data);   // 20 bytes

// The same hashes fed piece by piece (a file read a buffer at a time):
// update() any number of times, then finish() once, which hands the digest
// and leaves the object spent (make a new one for the next).
class Sha256
{
public:
    void        update(const void* data, size_t n);
    std::string finish();   // 32 bytes

private:
    void          block(const unsigned char* p);
    uint32_t      h_[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    unsigned char buf_[64];
    size_t        used_  = 0;
    uint64_t      total_ = 0;
};

class Sha1
{
public:
    void        update(const void* data, size_t n);
    std::string finish();   // 20 bytes

private:
    void          block(const unsigned char* p);
    uint32_t      h_[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    unsigned char buf_[64];
    size_t        used_  = 0;
    uint64_t      total_ = 0;
};

class Md5
{
public:
    void        update(const void* data, size_t n);
    std::string finish();   // 16 bytes

private:
    void          block(const unsigned char* p);
    uint32_t      h_[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
    unsigned char buf_[64];
    size_t        used_  = 0;
    uint64_t      total_ = 0;
};

// BLAKE2b with `out_len` (1..64) bytes out; `key` up to 64 bytes ("" unkeyed).
std::string blake2b(const std::string& data, size_t out_len, const std::string& key = std::string());

// ---- password hashing -----------------------------------------------------

struct Argon2Params
{
    uint32_t t_cost      = 3;       // passes
    uint32_t m_cost_kib  = 65536;   // memory, KiB (64 MiB)
    uint32_t parallelism = 1;       // lanes; computed one after another
};

// Argon2id(password, salt) -> `out_len` bytes. `secret` and `ad` are RFC 9106's
// optional K and X. Empty on invalid parameters (salt under 8 bytes, m_cost
// under 8 * parallelism, ...) or when the memory could not be had.
std::string argon2id(const std::string& password, const std::string& salt, const Argon2Params& p,
                     size_t out_len, const std::string& secret = std::string(),
                     const std::string& ad = std::string());

// ---- authenticated encryption --------------------------------------------

constexpr size_t kAesKeySize   = 32;
constexpr size_t kGcmNonceSize = 12;
constexpr size_t kGcmTagSize   = 16;

// AES-256-GCM. seal: ciphertext followed by the 16-byte tag. open: false (and
// `plain` untouched) when the key, nonce, AAD or data is not what sealed it.
// Empty strings are fine for `aad` and `plain`. False on a key or nonce of the
// wrong size.
bool aes256gcm_seal(const std::string& key, const std::string& nonce, const std::string& aad,
                    const std::string& plain, std::string& sealed);
bool aes256gcm_open(const std::string& key, const std::string& nonce, const std::string& aad,
                    const std::string& sealed, std::string& plain);

// Whether AES runs on the CPU's own instructions here (for tests and logs).
bool aes_hardware();

// Tests only: run AES in software even where the CPU has the instructions.
// Not thread-safe; set it before anything else seals or opens.
void aes_force_software(bool on);

// ---- encoding ---------------------------------------------------------------

std::string base64url_encode(const std::string& bytes);
// False on a character outside the alphabet or an impossible length.
bool base64url_decode(const std::string& text, std::string& bytes);

// Standard base64 with padding (what GitHub's blob API speaks); the decoder
// skips '\n' and '\r', which GitHub puts every 60 characters.
std::string base64_encode(const std::string& bytes);
bool        base64_decode(const std::string& text, std::string& bytes);

// ---- hygiene ----------------------------------------------------------------

// Zero memory in a way the compiler may not remove.
void wipe(void* p, size_t n);
void wipe(std::string& s);

// Compare in time that depends only on the length.
bool equal(const void* a, const void* b, size_t n);

} // namespace crypto
} // namespace dil
