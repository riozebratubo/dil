// DIL - the PNG encoder. See dil_encode.h.

#include "dil/runtime/dil_encode.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "dil/runtime/dil_deflate.h"
#include "dil/runtime/dil_local_path.h"

namespace dil {

namespace {

// CRC-32 (IEEE), for the chunks. Its own few lines rather than dil::zip's, so
// writing a PNG links no zip reader. The table is made by the compiler: a
// function-local static was not made thread-safely, as its comment said,
// since DIL builds with -fno-threadsafe-statics (/Zc:threadSafeInit-) and
// encoders run on workers (review 2026-11-02h).
struct CrcTable
{
    uint32_t v[256];
    constexpr CrcTable() : v()
    {
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            v[i] = c;
        }
    }
};
constexpr CrcTable kCrc;

uint32_t crc32(const uint8_t* p, size_t n)
{
    const uint32_t* table = kCrc.v;
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i)
        c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

void put32(std::vector<uint8_t>& v, uint32_t x)
{
    v.push_back((uint8_t)(x >> 24));
    v.push_back((uint8_t)(x >> 16));
    v.push_back((uint8_t)(x >> 8));
    v.push_back((uint8_t)x);
}

void chunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& data)
{
    put32(out, (uint32_t)data.size());
    const size_t at = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    put32(out, crc32(out.data() + at, out.size() - at));
}

inline uint8_t paeth(int a, int b, int c)
{
    const int p  = a + b - c;
    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    if (pa <= pb && pa <= pc)
        return (uint8_t)a;
    return (uint8_t)(pb <= pc ? b : c);
}

} // namespace

std::vector<uint8_t> encode_png(const uint8_t* rgba, int w, int h, int level)
{
    std::vector<uint8_t> out;
    if (!rgba || w <= 0 || h <= 0)
        return out;

    const size_t stride = (size_t)w * 4;

    // Each row filtered five ways; the one with the smallest sum of absolute
    // (signed) bytes goes in, as libpng's default heuristic chooses.
    std::vector<uint8_t> raw;
    raw.reserve((stride + 1) * (size_t)h);
    std::vector<uint8_t> cand[5];
    for (auto& c : cand)
        c.resize(stride);
    for (int y = 0; y < h; ++y)
    {
        const uint8_t* row  = rgba + stride * (size_t)y;
        const uint8_t* up   = y > 0 ? row - stride : nullptr;
        for (size_t x = 0; x < stride; ++x)
        {
            const int a = x >= 4 ? row[x - 4] : 0;
            const int b = up ? up[x] : 0;
            const int c = (up && x >= 4) ? up[x - 4] : 0;
            cand[0][x]  = row[x];
            cand[1][x]  = (uint8_t)(row[x] - a);
            cand[2][x]  = (uint8_t)(row[x] - b);
            cand[3][x]  = (uint8_t)(row[x] - ((a + b) >> 1));
            cand[4][x]  = (uint8_t)(row[x] - paeth(a, b, c));
        }
        int      best     = 0;
        uint64_t best_sum = ~0ull;
        for (int f = 0; f < 5; ++f)
        {
            uint64_t sum = 0;
            for (size_t x = 0; x < stride; ++x)
                sum += (uint64_t)std::abs((int)(int8_t)cand[f][x]);
            if (sum < best_sum)
            {
                best_sum = sum;
                best     = f;
            }
        }
        raw.push_back((uint8_t)best);
        raw.insert(raw.end(), cand[best].begin(), cand[best].end());
    }

    static const uint8_t kSig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    out.insert(out.end(), kSig, kSig + 8);

    std::vector<uint8_t> ihdr;
    put32(ihdr, (uint32_t)w);
    put32(ihdr, (uint32_t)h);
    ihdr.push_back(8);   // bit depth
    ihdr.push_back(6);   // RGBA
    ihdr.push_back(0);   // deflate
    ihdr.push_back(0);   // adaptive filtering
    ihdr.push_back(0);   // not interlaced
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", deflate::zlib_compress(raw.data(), raw.size(), level));
    chunk(out, "IEND", {});
    return out;
}

bool write_image_file(const std::string& path, const uint8_t* rgba, int w, int h, int jpeg_quality)
{
    auto ends = [&](const char* ext) {
        const size_t n = std::strlen(ext);
        if (path.size() < n)
            return false;
        for (size_t i = 0; i < n; ++i)
        {
            char c = path[path.size() - n + i];
            if (c >= 'A' && c <= 'Z')
                c = (char)(c - 'A' + 'a');
            if (c != ext[i])
                return false;
        }
        return true;
    };
    std::vector<uint8_t> bytes;
    if (ends(".png"))
        bytes = encode_png(rgba, w, h);
    else if (ends(".jpg") || ends(".jpeg"))
        bytes = encode_jpeg(rgba, w, h, jpeg_quality);
    else
        return false;
    if (bytes.empty())
        return false;
    FILE* f = open_local(path, "wb");
    if (!f)
        return false;
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    return std::fclose(f) == 0 && ok;
}

} // namespace dil
