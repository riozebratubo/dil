// WebSocket framing (RFC 6455 section 5): a client's frames out, masked; a
// server's frames in, from bytes that arrive in any pieces; and the two small
// things the handshake needs -- SHA-1, for Sec-WebSocket-Accept, and a UTF-8
// check for text.
//
// Portable, and used wherever DIL does the framing itself: Android, and the
// host suite. On Windows WinHTTP frames, and this is not linked.

#include "dil/net/dil_net_ws_backend.h"

#include <string.h>

#include <random>

namespace dil {
namespace net {
namespace ws {
namespace detail {

namespace {

inline uint32_t rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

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

} // namespace

std::string sha1(const std::string& in)
{
    uint32_t h[5] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 };

    std::string    m    = in;
    const uint64_t bits = (uint64_t)in.size() * 8;
    m += (char)(uint8_t)0x80u;
    while (m.size() % 64 != 56)
        m += '\0';
    for (int i = 7; i >= 0; --i)
        m += (char)((bits >> (8 * i)) & 0xff);

    for (size_t off = 0; off < m.size(); off += 64)
    {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = ((uint32_t)(uint8_t)m[off + i * 4] << 24) | ((uint32_t)(uint8_t)m[off + i * 4 + 1] << 16) |
                   ((uint32_t)(uint8_t)m[off + i * 4 + 2] << 8) | (uint32_t)(uint8_t)m[off + i * 4 + 3];
        for (int i = 16; i < 80; ++i)
            w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i)
        {
            uint32_t f, k;
            if (i < 20)      { f = (b & c) | (~b & d);           k = 0x5a827999; }
            else if (i < 40) { f = b ^ c ^ d;                    k = 0x6ed9eba1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d);  k = 0x8f1bbcdc; }
            else             { f = b ^ c ^ d;                    k = 0xca62c1d6; }
            const uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }

    std::string out;
    for (uint32_t v : h)
        for (int i = 3; i >= 0; --i)
            out += (char)((v >> (8 * i)) & 0xff);
    return out;
}

std::string accept_for(const std::string& key)
{
    return base64_encode(sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
}

bool valid_utf8(const std::string& s)
{
    size_t i = 0;
    while (i < s.size())
    {
        const uint8_t c = (uint8_t)s[i];
        if (c < 0x80)
        {
            ++i;
            continue;
        }
        int      n  = 0;
        uint32_t cp = 0;
        if ((c & 0xe0) == 0xc0)      { n = 1; cp = c & 0x1f; }
        else if ((c & 0xf0) == 0xe0) { n = 2; cp = c & 0x0f; }
        else if ((c & 0xf8) == 0xf0) { n = 3; cp = c & 0x07; }
        else
            return false;
        if (i + (size_t)n >= s.size())
            return false;   // the sequence runs past the end
        for (int k = 1; k <= n; ++k)
        {
            const uint8_t x = (uint8_t)s[i + (size_t)k];
            if ((x & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (x & 0x3f);
        }
        static const uint32_t kLeast[4] = { 0, 0x80, 0x800, 0x10000 };
        if (cp < kLeast[n] || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            return false;
        i += (size_t)n + 1;
    }
    return true;
}

std::string utf8_prefix(const std::string& s, size_t max)
{
    if (s.size() <= max)
        return s;
    // Back off the continuation bytes, so the cut falls before a lead byte.
    size_t n = max;
    while (n > 0 && ((uint8_t)s[n] & 0xc0) == 0x80)
        --n;
    return s.substr(0, n);
}

bool valid_close_code(int code)
{
    return (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1014) || (code >= 3000 && code <= 4999);
}

std::string encode_frame(Opcode op, const std::string& payload, bool fin, const std::string& mask_in)
{
    const std::string mask = mask_in.size() == 4 ? mask_in : random_bytes(4);
    std::string       f;
    f += (char)((fin ? 0x80 : 0) | (op & 0x0f));
    const uint64_t n = payload.size();
    if (n < 126)
        f += (char)(0x80 | n);
    else if (n <= 0xffff)
    {
        f += '\xfe';
        f += (char)((n >> 8) & 0xff);
        f += (char)(n & 0xff);
    }
    else
    {
        f += '\xff';
        for (int i = 7; i >= 0; --i)
            f += (char)((n >> (8 * i)) & 0xff);
    }
    f += mask;
    const size_t at = f.size();
    f += payload;
    for (size_t i = 0; i < payload.size(); ++i)
        f[at + i] = (char)(f[at + i] ^ mask[i & 3]);
    return f;
}

int FrameReader::next(Frame& f, size_t max_payload, int& code, std::string& why)
{
    // Compact now and then, so a long-lived connection does not keep every
    // byte it ever read.
    if (at_ > 64 * 1024 && at_ * 2 > buf_.size())
    {
        buf_.erase(0, at_);
        at_ = 0;
    }
    const size_t avail = buf_.size() - at_;
    if (avail < 2)
        return 0;
    const uint8_t* p   = (const uint8_t*)buf_.data() + at_;
    const bool     fin = (p[0] & 0x80) != 0;
    if (p[0] & 0x70)
    {
        code = ProtocolError;
        why  = "a frame with reserved bits set (no extension was agreed)";
        return -1;
    }
    const Opcode op     = (Opcode)(p[0] & 0x0f);
    const bool   masked = (p[1] & 0x80) != 0;
    uint64_t     len    = p[1] & 0x7f;
    size_t       head   = 2;
    if (len == 126)
    {
        if (avail < 4)
            return 0;
        len  = ((uint64_t)p[2] << 8) | p[3];
        head = 4;
    }
    else if (len == 127)
    {
        if (avail < 10)
            return 0;
        len = 0;
        for (int i = 0; i < 8; ++i)
            len = (len << 8) | p[2 + i];
        head = 10;
    }
    if (masked)
    {
        code = ProtocolError;
        why  = "the server masked a frame, which a server must not";
        return -1;
    }
    const bool control = (op & 0x08) != 0;
    if (control && (len > 125 || !fin))
    {
        code = ProtocolError;
        why  = "a control frame that is fragmented or longer than 125 bytes";
        return -1;
    }
    if (op != Continuation && op != OpText && op != OpBinary && op != OpClose && op != OpPing && op != OpPong)
    {
        code = ProtocolError;
        why  = "an opcode no version of the protocol defines";
        return -1;
    }
    if (len > (uint64_t)max_payload)
    {
        code = TooBig;
        why  = "a frame of " + std::to_string((unsigned long long)len) + " bytes, over the limit";
        return -1;
    }
    // By subtraction: with a limit as large as size_t (an app that set no
    // ceiling), head + len wrapped for a 2^64 - 1 length and passed.
    if (avail < head || avail - head < len)
        return 0;
    f.fin = fin;
    f.op  = op;
    f.payload.assign(buf_.data() + at_ + head, (size_t)len);
    at_ += head + (size_t)len;
    if (at_ == buf_.size())
    {
        buf_.clear();
        at_ = 0;
    }
    return 1;
}

} // namespace detail
} // namespace ws
} // namespace net
} // namespace dil
