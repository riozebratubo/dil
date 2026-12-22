// Random PNGs of every 8-bit colour type, a random filter per row, with and
// without tRNS; decoded by the old and the new decoder, which must agree.
#include "dil/runtime/dil_png.h"
#include "dil/runtime/dil_deflate.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace dil {
bool decode_png_old(const uint8_t* data, size_t size, std::vector<uint8_t>& out, int& width, int& height, std::string& error);
}

static unsigned seed = 7;
static int rnd(int n) { seed = seed * 1103515245u + 12345u; return (int)((seed >> 8) % (unsigned)n); }

static void be32(std::vector<uint8_t>& v, uint32_t x) { for (int s = 24; s >= 0; s -= 8) v.push_back((uint8_t)(x >> s)); }
static void chunk(std::vector<uint8_t>& f, const char* type, const std::vector<uint8_t>& body)
{
    be32(f, (uint32_t)body.size());
    f.insert(f.end(), type, type + 4);
    f.insert(f.end(), body.begin(), body.end());
    be32(f, 0);   // CRC: not checked
}
static int paeth(int a, int b, int c)
{
    const int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    if (pa <= pb && pa <= pc) return a;
    return pb <= pc ? b : c;
}

int main()
{
    int bad = 0, total = 0, agreed_fail = 0;
    const int types[] = { 0, 2, 3, 4, 6 };
    for (int round = 0; round < 2000; ++round)
    {
        const int colour = types[rnd(5)];
        const int ch = colour == 0 ? 1 : colour == 2 ? 3 : colour == 3 ? 1 : colour == 4 ? 2 : 4;
        const int w = 1 + rnd(40), h = 1 + rnd(40);
        const int entries = 1 + rnd(256);
        const size_t stride = (size_t)w * ch;
        std::vector<uint8_t> px(stride * h);
        for (auto& b : px) b = (uint8_t)(colour == 3 ? rnd(entries + (rnd(50) == 0 ? 3 : 0)) : rnd(256));
        if (colour != 3 && rnd(3) == 0)   // runs of equal pixels, so tRNS keys hit
            for (size_t i = ch; i < px.size(); ++i) if (rnd(2)) px[i] = px[i - ch];
        std::vector<uint8_t> filtered;
        for (int y = 0; y < h; ++y)
        {
            const int f = rnd(5);
            filtered.push_back((uint8_t)f);
            for (size_t x = 0; x < stride; ++x)
            {
                const int a = x >= (size_t)ch ? px[y * stride + x - ch] : 0;
                const int b = y ? px[(y - 1) * stride + x] : 0;
                const int c = (y && x >= (size_t)ch) ? px[(y - 1) * stride + x - ch] : 0;
                int pred = f == 0 ? 0 : f == 1 ? a : f == 2 ? b : f == 3 ? (a + b) / 2 : paeth(a, b, c);
                filtered.push_back((uint8_t)(px[y * stride + x] - pred));
            }
        }
        std::vector<uint8_t> file = { 137, 'P', 'N', 'G', '\r', '\n', 26, '\n' };
        std::vector<uint8_t> ihdr;
        be32(ihdr, (uint32_t)w); be32(ihdr, (uint32_t)h);
        ihdr.insert(ihdr.end(), { 8, (uint8_t)colour, 0, 0, 0 });
        chunk(file, "IHDR", ihdr);
        if (colour == 3)
        {
            std::vector<uint8_t> pal((size_t)entries * 3);
            for (auto& b : pal) b = (uint8_t)rnd(256);
            chunk(file, "PLTE", pal);
        }
        if (rnd(2))
        {
            std::vector<uint8_t> t;
            if (colour == 3) { t.resize((size_t)rnd(entries + 1)); for (auto& b : t) b = (uint8_t)rnd(256); }
            else if (colour == 0) t = { 0, px[0] };
            else if (colour == 2) t = { 0, px[0], 0, px[1], 0, px[2] };
            if (!t.empty() || colour == 3) chunk(file, "tRNS", t);
        }
        chunk(file, "IDAT", dil::deflate::zlib_compress(filtered.data(), filtered.size(), 6));
        chunk(file, "IEND", {});

        std::vector<uint8_t> o1, o2; int w1, h1, w2, h2; std::string e1, e2;
        const bool ok1 = dil::decode_png_old(file.data(), file.size(), o1, w1, h1, e1);
        const bool ok2 = dil::decode_png(file.data(), file.size(), o2, w2, h2, e2);
        ++total;
        if (ok1 != ok2 || o1 != o2 || e1 != e2 || (ok1 && (w1 != w2 || h1 != h2)))
        {
            ++bad;
            if (bad < 5) std::printf("MISMATCH round %d colour %d %dx%d ok %d/%d err '%s'/'%s'\n", round, colour, w, h, ok1, ok2, e1.c_str(), e2.c_str());
        }
        else if (!ok1) ++agreed_fail;
    }
    std::printf("%d synthetic PNGs, %d mismatches, %d rejected by both (palette index out of range)\n", total, bad, agreed_fail);
    return bad;
}
