// dil::crypto -- BLAKE2b (RFC 7693), streaming, for dil_crypto's own use:
// blake2b() and Argon2id's H and H'. Internal; apps use dil_crypto.h.
#pragma once

#include <cstddef>
#include <cstdint>

namespace dil {
namespace crypto {
namespace detail {

struct Blake2b
{
    uint64_t      h[8];
    uint64_t      t[2];
    unsigned char buf[128];
    size_t        used;
    size_t        out_len;

    // `out_len` 1..64, `key_len` 0..64.
    void init(size_t out_len, const void* key = nullptr, size_t key_len = 0);
    void update(const void* data, size_t n);
    void update_le32(uint32_t v);
    void finish(void* out);   // writes out_len bytes, then wipes the state
};

} // namespace detail
} // namespace crypto
} // namespace dil
