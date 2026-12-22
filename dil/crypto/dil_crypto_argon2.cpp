// dil::crypto -- Argon2id, RFC 9106 (version 0x13).
//
// Lanes are computed one after another rather than on threads: within a slice
// the lanes' segments do not depend on each other, so the order does not change
// the result, and an app deriving one key once does not need the threads.

#include "dil/crypto/dil_crypto.h"
#include "dil/crypto/dil_crypto_blake2b.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace dil {
namespace crypto {

namespace {

constexpr uint32_t kVersion     = 0x13;
constexpr uint32_t kTypeId      = 2;
constexpr uint32_t kSyncPoints  = 4;
constexpr size_t   kBlockWords  = 128;   // 1024 bytes
constexpr size_t   kAddrInBlock = 128;

struct Block
{
    uint64_t v[kBlockWords];
};

inline uint64_t rotr(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

inline uint64_t blamka(uint64_t x, uint64_t y)
{
    const uint64_t m = 0xffffffffULL;
    return x + y + 2 * ((x & m) * (y & m));
}

#define DIL_A2_G(a, b, c, d)        \
    do                              \
    {                               \
        a = blamka(a, b);           \
        d = rotr(d ^ a, 32);        \
        c = blamka(c, d);           \
        b = rotr(b ^ c, 24);        \
        a = blamka(a, b);           \
        d = rotr(d ^ a, 16);        \
        c = blamka(c, d);           \
        b = rotr(b ^ c, 63);        \
    } while (0)

#define DIL_A2_ROUND(v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15) \
    do                                                                                    \
    {                                                                                     \
        DIL_A2_G(v0, v4, v8, v12);                                                        \
        DIL_A2_G(v1, v5, v9, v13);                                                        \
        DIL_A2_G(v2, v6, v10, v14);                                                       \
        DIL_A2_G(v3, v7, v11, v15);                                                       \
        DIL_A2_G(v0, v5, v10, v15);                                                       \
        DIL_A2_G(v1, v6, v11, v12);                                                       \
        DIL_A2_G(v2, v7, v8, v13);                                                        \
        DIL_A2_G(v3, v4, v9, v14);                                                        \
    } while (0)

// next = G(prev, ref), XORed into what next held when `with_xor`.
void fill_block(const Block& prev, const Block& ref, Block& next, bool with_xor)
{
    Block r, tmp;
    for (size_t i = 0; i < kBlockWords; ++i)
        r.v[i] = ref.v[i] ^ prev.v[i];
    tmp = r;
    if (with_xor)
        for (size_t i = 0; i < kBlockWords; ++i)
            tmp.v[i] ^= next.v[i];

    uint64_t* v = r.v;
    for (int i = 0; i < 8; ++i)
    {
        uint64_t* q = v + 16 * i;
        DIL_A2_ROUND(q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7], q[8], q[9], q[10], q[11], q[12],
                     q[13], q[14], q[15]);
    }
    for (int i = 0; i < 8; ++i)
    {
        uint64_t* q = v + 2 * i;
        DIL_A2_ROUND(q[0], q[1], q[16], q[17], q[32], q[33], q[48], q[49], q[64], q[65], q[80], q[81],
                     q[96], q[97], q[112], q[113]);
    }

    for (size_t i = 0; i < kBlockWords; ++i)
        next.v[i] = tmp.v[i] ^ r.v[i];
    wipe(&r, sizeof r);
    wipe(&tmp, sizeof tmp);
}

#undef DIL_A2_ROUND
#undef DIL_A2_G

// H': a hash of any length out of BLAKE2b.
void hprime(void* out, uint32_t out_len, const void* in, size_t in_len)
{
    unsigned char* o = (unsigned char*)out;
    detail::Blake2b s;
    if (out_len <= 64)
    {
        s.init(out_len);
        s.update_le32(out_len);
        s.update(in, in_len);
        s.finish(o);
        return;
    }
    unsigned char v[64];
    s.init(64);
    s.update_le32(out_len);
    s.update(in, in_len);
    s.finish(v);
    memcpy(o, v, 32);
    o += 32;
    uint32_t left = out_len - 32;
    while (left > 64)
    {
        s.init(64);
        s.update(v, 64);
        s.finish(v);
        memcpy(o, v, 32);
        o += 32;
        left -= 32;
    }
    s.init(left);
    s.update(v, 64);
    s.finish(o);
    wipe(v, sizeof v);
}

void block_from_bytes(Block& b, const unsigned char* p)
{
    for (size_t i = 0; i < kBlockWords; ++i)
    {
        uint64_t w = 0;
        for (int j = 7; j >= 0; --j)
            w = (w << 8) | p[8 * i + j];
        b.v[i] = w;
    }
}

void block_to_bytes(unsigned char* p, const Block& b)
{
    for (size_t i = 0; i < kBlockWords; ++i)
        for (int j = 0; j < 8; ++j)
            p[8 * i + j] = (unsigned char)(b.v[i] >> (8 * j));
}

struct Instance
{
    Block*   memory         = nullptr;
    uint32_t passes         = 0;
    uint32_t lanes          = 0;
    uint32_t lane_length    = 0;
    uint32_t segment_length = 0;
    uint32_t memory_blocks  = 0;
};

void next_addresses(Block& address, Block& input, const Block& zero)
{
    ++input.v[6];
    fill_block(zero, input, address, false);
    fill_block(zero, address, address, false);
}

uint32_t index_alpha(const Instance& in, uint32_t pass, uint32_t slice, uint32_t index,
                     uint32_t pseudo_rand, bool same_lane)
{
    uint32_t area;
    if (pass == 0)
    {
        if (slice == 0)
            area = index - 1;
        else if (same_lane)
            area = slice * in.segment_length + index - 1;
        else
            area = slice * in.segment_length + (index == 0 ? (uint32_t)-1 : 0);
    }
    else
    {
        if (same_lane)
            area = in.lane_length - in.segment_length + index - 1;
        else
            area = in.lane_length - in.segment_length + (index == 0 ? (uint32_t)-1 : 0);
    }
    uint64_t rel = pseudo_rand;
    rel          = (rel * rel) >> 32;
    rel          = area - 1 - (((uint64_t)area * rel) >> 32);
    uint32_t start = 0;
    if (pass != 0)
        start = (slice == kSyncPoints - 1) ? 0 : (slice + 1) * in.segment_length;
    return (uint32_t)((start + rel) % in.lane_length);
}

void fill_segment(const Instance& in, uint32_t pass, uint32_t lane, uint32_t slice)
{
    const bool independent = pass == 0 && slice < kSyncPoints / 2;
    Block      zero, input, address;
    if (independent)
    {
        memset(&zero, 0, sizeof zero);
        memset(&input, 0, sizeof input);
        memset(&address, 0, sizeof address);
        input.v[0] = pass;
        input.v[1] = lane;
        input.v[2] = slice;
        input.v[3] = in.memory_blocks;
        input.v[4] = in.passes;
        input.v[5] = kTypeId;
    }

    uint32_t starting = 0;
    if (pass == 0 && slice == 0)
    {
        starting = 2;
        if (independent)
            next_addresses(address, input, zero);
    }

    uint32_t curr = lane * in.lane_length + slice * in.segment_length + starting;
    uint32_t prev = (curr % in.lane_length == 0) ? curr + in.lane_length - 1 : curr - 1;

    for (uint32_t i = starting; i < in.segment_length; ++i, ++curr, ++prev)
    {
        if (curr % in.lane_length == 1)
            prev = curr - 1;

        uint64_t pseudo;
        if (independent)
        {
            if (i % kAddrInBlock == 0)
                next_addresses(address, input, zero);
            pseudo = address.v[i % kAddrInBlock];
        }
        else
            pseudo = in.memory[prev].v[0];

        uint32_t ref_lane = (uint32_t)((pseudo >> 32) % in.lanes);
        if (pass == 0 && slice == 0)
            ref_lane = lane;

        const uint32_t ref_index =
            index_alpha(in, pass, slice, i, (uint32_t)(pseudo & 0xffffffffULL), ref_lane == lane);
        const Block& ref = in.memory[(size_t)in.lane_length * ref_lane + ref_index];
        fill_block(in.memory[prev], ref, in.memory[curr], pass != 0);
    }
    if (independent)
    {
        wipe(&input, sizeof input);
        wipe(&address, sizeof address);
    }
}

} // namespace

std::string argon2id(const std::string& password, const std::string& salt, const Argon2Params& p,
                     size_t out_len, const std::string& secret, const std::string& ad)
{
    if (out_len < 4 || out_len > 0xffffffffULL || salt.size() < 8 || p.t_cost < 1 ||
        p.parallelism < 1 || p.parallelism > 0xffffff || p.m_cost_kib < 8 * p.parallelism)
        return std::string();

    // H0
    unsigned char   h0[64 + 8];
    detail::Blake2b s;
    s.init(64);
    s.update_le32(p.parallelism);
    s.update_le32((uint32_t)out_len);
    s.update_le32(p.m_cost_kib);
    s.update_le32(p.t_cost);
    s.update_le32(kVersion);
    s.update_le32(kTypeId);
    s.update_le32((uint32_t)password.size());
    s.update(password.data(), password.size());
    s.update_le32((uint32_t)salt.size());
    s.update(salt.data(), salt.size());
    s.update_le32((uint32_t)secret.size());
    s.update(secret.data(), secret.size());
    s.update_le32((uint32_t)ad.size());
    s.update(ad.data(), ad.size());
    s.finish(h0);

    Instance in;
    in.passes         = p.t_cost;
    in.lanes          = p.parallelism;
    in.segment_length = p.m_cost_kib / (in.lanes * kSyncPoints);
    in.memory_blocks  = in.segment_length * in.lanes * kSyncPoints;
    in.lane_length    = in.segment_length * kSyncPoints;

    // A 32-bit build (armeabi-v7a) cannot hold 4 GiB or more: refused rather
    // than allowed to wrap into a small allocation the passes then overrun.
    if ((uint64_t)in.memory_blocks * sizeof(Block) > (uint64_t)SIZE_MAX)
    {
        wipe(h0, sizeof h0);
        return std::string();
    }
    const size_t bytes = (size_t)in.memory_blocks * sizeof(Block);
    in.memory          = (Block*)malloc(bytes);
    if (!in.memory)
    {
        wipe(h0, sizeof h0);
        return std::string();
    }

    // The first two blocks of every lane.
    unsigned char bb[1024];
    for (uint32_t l = 0; l < in.lanes; ++l)
    {
        for (uint32_t k = 0; k < 2; ++k)
        {
            for (int j = 0; j < 4; ++j)
            {
                h0[64 + j]     = (unsigned char)(k >> (8 * j));
                h0[64 + 4 + j] = (unsigned char)(l >> (8 * j));
            }
            hprime(bb, 1024, h0, sizeof h0);
            block_from_bytes(in.memory[(size_t)l * in.lane_length + k], bb);
        }
    }

    for (uint32_t pass = 0; pass < in.passes; ++pass)
        for (uint32_t slice = 0; slice < kSyncPoints; ++slice)
            for (uint32_t lane = 0; lane < in.lanes; ++lane)
                fill_segment(in, pass, lane, slice);

    // The last block of every lane, XORed together, hashed to the tag.
    Block last = in.memory[in.lane_length - 1];
    for (uint32_t l = 1; l < in.lanes; ++l)
    {
        const Block& b = in.memory[(size_t)l * in.lane_length + in.lane_length - 1];
        for (size_t i = 0; i < kBlockWords; ++i)
            last.v[i] ^= b.v[i];
    }
    block_to_bytes(bb, last);
    std::string out(out_len, '\0');
    hprime(&out[0], (uint32_t)out_len, bb, sizeof bb);

    wipe(in.memory, bytes);
    free(in.memory);
    wipe(bb, sizeof bb);
    wipe(&last, sizeof last);
    wipe(h0, sizeof h0);
    return out;
}

} // namespace crypto
} // namespace dil
