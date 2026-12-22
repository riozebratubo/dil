// DIL - QR codes: see dil_qr.h. The layout follows ISO/IEC 18004:2015; the
// tables are its Table 9 (error-correction blocks).

#include "dil/runtime/dil_qr.h"

#include <algorithm>
#include <cstdlib>

namespace dil {

namespace {

// Per level (Low, Medium, Quartile, High) and version: the error-correction
// codewords in each block, and how many blocks.
const int8_t kEccPerBlock[4][41] = {
    { -1, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28,
      28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30 },
    { -1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26,
      26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28 },
    { -1, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30,
      28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30 },
    { -1, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28,
      30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30 },
};
const int8_t kBlocks[4][41] = {
    { -1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8,
      8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25 },
    { -1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16,
      17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49 },
    { -1, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20,
      23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68 },
    { -1, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25,
      25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81 },
};
// The level's two bits in the format information.
const int kFormatBits[4] = { 1, 0, 3, 2 };

// Every module that is not a function pattern, as bits.
int raw_modules(int ver)
{
    int n = (16 * ver + 128) * ver + 64;
    if (ver >= 2)
    {
        const int align = ver / 7 + 2;
        n -= (25 * align - 10) * align - 55;
        if (ver >= 7)
            n -= 36;
    }
    return n;
}

int data_codewords(int ver, int lvl) { return raw_modules(ver) / 8 - kEccPerBlock[lvl][ver] * kBlocks[lvl][ver]; }

std::vector<int> alignment_positions(int ver)
{
    if (ver == 1)
        return {};
    const int        n    = ver / 7 + 2;
    const int        step = ver == 32 ? 26 : (ver * 4 + n * 2 + 1) / (n * 2 - 2) * 2;
    std::vector<int> out((size_t)n);
    out[0] = 6;
    for (int i = n - 1, pos = ver * 4 + 10; i >= 1; --i, pos -= step)
        out[(size_t)i] = pos;
    return out;
}

uint8_t gf_mul(uint8_t x, uint8_t y)
{
    int z = 0;
    for (int i = 7; i >= 0; --i)
    {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1) * x;
    }
    return (uint8_t)z;
}

std::vector<uint8_t> rs_divisor(int degree)
{
    std::vector<uint8_t> d((size_t)degree, 0);
    d[(size_t)degree - 1] = 1;
    uint8_t root          = 1;
    for (int i = 0; i < degree; ++i)
    {
        for (int j = 0; j < degree; ++j)
        {
            d[(size_t)j] = gf_mul(d[(size_t)j], root);
            if (j + 1 < degree)
                d[(size_t)j] ^= d[(size_t)j + 1];
        }
        root = gf_mul(root, 0x02);
    }
    return d;
}

std::vector<uint8_t> rs_remainder(const std::vector<uint8_t>& data, const std::vector<uint8_t>& divisor)
{
    std::vector<uint8_t> r(divisor.size(), 0);
    for (uint8_t b : data)
    {
        const uint8_t factor = b ^ r[0];
        r.erase(r.begin());
        r.push_back(0);
        for (size_t i = 0; i < r.size(); ++i)
            r[i] ^= gf_mul(divisor[i], factor);
    }
    return r;
}

struct Grid
{
    int                  size;
    std::vector<uint8_t> m, fn;   // the modules; whether each is a function pattern's

    explicit Grid(int s) : size(s), m((size_t)s * s, 0), fn((size_t)s * s, 0) {}
    void set_fn(int x, int y, bool dark)
    {
        m[(size_t)y * size + x]  = dark ? 1 : 0;
        fn[(size_t)y * size + x] = 1;
    }
    bool get(int x, int y) const { return m[(size_t)y * size + x] != 0; }
};

void draw_format(Grid& g, int lvl, int mask)
{
    const int data = kFormatBits[lvl] << 3 | mask;
    int       rem  = data;
    for (int i = 0; i < 10; ++i)
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    const int bits = (data << 10 | rem) ^ 0x5412;
    auto      bit  = [&](int i) { return ((bits >> i) & 1) != 0; };
    const int s    = g.size;
    for (int i = 0; i <= 5; ++i)
        g.set_fn(8, i, bit(i));
    g.set_fn(8, 7, bit(6));
    g.set_fn(8, 8, bit(7));
    g.set_fn(7, 8, bit(8));
    for (int i = 9; i < 15; ++i)
        g.set_fn(14 - i, 8, bit(i));
    for (int i = 0; i < 8; ++i)
        g.set_fn(s - 1 - i, 8, bit(i));
    for (int i = 8; i < 15; ++i)
        g.set_fn(8, s - 15 + i, bit(i));
    g.set_fn(8, s - 8, true);   // the dark module
}

void draw_functions(Grid& g, int ver, int lvl)
{
    const int s = g.size;
    for (int i = 0; i < s; ++i)
    {
        g.set_fn(6, i, i % 2 == 0);
        g.set_fn(i, 6, i % 2 == 0);
    }
    auto finder = [&](int cx, int cy) {
        for (int dy = -4; dy <= 4; ++dy)
            for (int dx = -4; dx <= 4; ++dx)
            {
                const int x = cx + dx, y = cy + dy;
                if (x < 0 || x >= s || y < 0 || y >= s)
                    continue;
                const int d = std::max(std::abs(dx), std::abs(dy));
                g.set_fn(x, y, d != 2 && d != 4);
            }
    };
    finder(3, 3);
    finder(s - 4, 3);
    finder(3, s - 4);
    const std::vector<int> al = alignment_positions(ver);
    const size_t           n  = al.size();
    for (size_t i = 0; i < n; ++i)
        for (size_t j = 0; j < n; ++j)
        {
            if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0))
                continue;   // the finders are there
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx)
                    g.set_fn(al[i] + dx, al[j] + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
        }
    draw_format(g, lvl, 0);   // reserved now, written for real once the mask is chosen
    if (ver >= 7)
    {
        int rem = ver;
        for (int i = 0; i < 12; ++i)
            rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
        const long bits = (long)ver << 12 | rem;
        for (int i = 0; i < 18; ++i)
        {
            const bool d = ((bits >> i) & 1) != 0;
            const int  a = s - 11 + i % 3, b = i / 3;
            g.set_fn(a, b, d);
            g.set_fn(b, a, d);
        }
    }
}

void draw_codewords(Grid& g, const std::vector<uint8_t>& data)
{
    const int s = g.size;
    size_t    i = 0;
    for (int right = s - 1; right >= 1; right -= 2)
    {
        if (right == 6)
            right = 5;   // the vertical timing pattern
        for (int vert = 0; vert < s; ++vert)
            for (int j = 0; j < 2; ++j)
            {
                const int  x      = right - j;
                const bool upward = ((right + 1) & 2) == 0;
                const int  y      = upward ? s - 1 - vert : vert;
                if (!g.fn[(size_t)y * s + x] && i < data.size() * 8)
                {
                    g.m[(size_t)y * s + x] = (data[i >> 3] >> (7 - (i & 7))) & 1;
                    ++i;
                }
            }
    }
}

void apply_mask(Grid& g, int mask)
{
    const int s = g.size;
    for (int y = 0; y < s; ++y)
        for (int x = 0; x < s; ++x)
        {
            bool flip = false;
            switch (mask)
            {
            case 0: flip = (x + y) % 2 == 0; break;
            case 1: flip = y % 2 == 0; break;
            case 2: flip = x % 3 == 0; break;
            case 3: flip = (x + y) % 3 == 0; break;
            case 4: flip = (x / 3 + y / 2) % 2 == 0; break;
            case 5: flip = x * y % 2 + x * y % 3 == 0; break;
            case 6: flip = (x * y % 2 + x * y % 3) % 2 == 0; break;
            default: flip = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
            }
            if (flip && !g.fn[(size_t)y * s + x])
                g.m[(size_t)y * s + x] ^= 1;
        }
}

// The standard's four penalty rules (lower reads better).
long penalty(const Grid& g)
{
    const int s = g.size;
    long      p = 0;
    // Runs of five or more alike, and finder-like 1:1:3:1:1 with four light
    // modules on a side, along rows and columns.
    for (int pass = 0; pass < 2; ++pass)
        for (int a = 0; a < s; ++a)
        {
            auto at  = [&](int b) { return pass == 0 ? g.get(b, a) : g.get(a, b); };
            int  run = 1;
            for (int b = 1; b <= s; ++b)
            {
                if (b < s && at(b) == at(b - 1))
                    ++run;
                else
                {
                    if (run >= 5)
                        p += 3 + (run - 5);
                    run = 1;
                }
            }
            for (int b = 0; b + 7 <= s; ++b)
            {
                if (!(at(b) && !at(b + 1) && at(b + 2) && at(b + 3) && at(b + 4) && !at(b + 5) && at(b + 6)))
                    continue;
                auto light = [&](int from, int to) {
                    for (int k = from; k < to; ++k)
                        if (k >= 0 && k < s && at(k))
                            return false;
                    return true;
                };
                if (light(b - 4, b) || light(b + 7, b + 11))
                    p += 40;
            }
        }
    // 2x2 blocks alike.
    for (int y = 0; y + 1 < s; ++y)
        for (int x = 0; x + 1 < s; ++x)
        {
            const bool c = g.get(x, y);
            if (c == g.get(x + 1, y) && c == g.get(x, y + 1) && c == g.get(x + 1, y + 1))
                p += 3;
        }
    // Dark modules far from half.
    long dark = 0;
    for (uint8_t v : g.m)
        dark += v;
    const long total = (long)s * s;
    const long k     = (std::labs(dark * 20 - total * 10) + total - 1) / total - 1;
    p += k * 10;
    return p;
}

} // namespace

QrCode encode_qr(const std::string& text, QrLevel level)
{
    QrCode    out;
    int       lvl = (int)level;
    const int len = (int)text.size();
    int       ver = 1;
    for (; ver <= 40; ++ver)
    {
        const int count_bits = ver <= 9 ? 8 : 16;
        if (4 + count_bits + len * 8 <= data_codewords(ver, lvl) * 8)
            break;
    }
    if (ver > 40)
        return out;
    // A better level while it still fits this version.
    for (int better = lvl + 1; better <= 3; ++better)
        if (4 + (ver <= 9 ? 8 : 16) + len * 8 <= data_codewords(ver, better) * 8)
            lvl = better;

    // The bit stream: byte mode, the count, the bytes, a terminator, padding.
    const int            capacity = data_codewords(ver, lvl);
    std::vector<uint8_t> bits;
    auto push = [&](uint32_t v, int n) {
        for (int i = n - 1; i >= 0; --i)
            bits.push_back((v >> i) & 1);
    };
    push(0x4, 4);
    push((uint32_t)len, ver <= 9 ? 8 : 16);
    for (unsigned char c : text)
        push(c, 8);
    push(0, std::min(4, capacity * 8 - (int)bits.size()));
    push(0, (8 - (int)bits.size() % 8) % 8);
    std::vector<uint8_t> data;
    for (size_t i = 0; i < bits.size(); i += 8)
    {
        uint8_t b = 0;
        for (int j = 0; j < 8; ++j)
            b = (uint8_t)(b << 1 | bits[i + j]);
        data.push_back(b);
    }
    for (uint8_t pad = 0xEC; (int)data.size() < capacity; pad ^= 0xEC ^ 0x11)
        data.push_back(pad);

    // Split into blocks, each with its error correction, then interleaved.
    const int nblocks   = kBlocks[lvl][ver];
    const int ecc_len   = kEccPerBlock[lvl][ver];
    const int raw       = raw_modules(ver) / 8;
    const int nshort    = nblocks - raw % nblocks;
    const int short_len = raw / nblocks;
    const std::vector<uint8_t>         divisor = rs_divisor(ecc_len);
    std::vector<std::vector<uint8_t>> blocks;
    for (int i = 0, k = 0; i < nblocks; ++i)
    {
        const int            n = short_len - ecc_len + (i < nshort ? 0 : 1);
        std::vector<uint8_t> b(data.begin() + k, data.begin() + k + n);
        k += n;
        const std::vector<uint8_t> ecc = rs_remainder(b, divisor);
        if (i < nshort)
            b.push_back(0);   // a place, skipped below
        b.insert(b.end(), ecc.begin(), ecc.end());
        blocks.push_back(std::move(b));
    }
    std::vector<uint8_t> all;
    for (size_t i = 0; i < blocks[0].size(); ++i)
        for (int j = 0; j < nblocks; ++j)
            if ((int)i != short_len - ecc_len || j >= nshort)
                all.push_back(blocks[(size_t)j][i]);

    const int size = 17 + 4 * ver;
    Grid      g(size);
    draw_functions(g, ver, lvl);
    draw_codewords(g, all);
    long best = -1;
    int  best_mask = 0;
    for (int mask = 0; mask < 8; ++mask)
    {
        Grid t = g;
        apply_mask(t, mask);
        draw_format(t, lvl, mask);
        const long p = penalty(t);
        if (best < 0 || p < best)
        {
            best      = p;
            best_mask = mask;
        }
    }
    apply_mask(g, best_mask);
    draw_format(g, lvl, best_mask);
    out.version = ver;
    out.size    = size;
    out.mask    = best_mask;
    out.modules = g.m;
    return out;
}

void qr_to_rgba(const QrCode& qr, int scale, std::vector<uint8_t>& rgba, int& width, int& height, int border)
{
    if (!qr.valid() || scale < 1)
    {
        rgba.clear();
        width = height = 0;
        return;
    }
    width = height = (qr.size + 2 * border) * scale;
    rgba.assign((size_t)width * height * 4, 255);
    for (int y = 0; y < qr.size; ++y)
        for (int x = 0; x < qr.size; ++x)
        {
            if (!qr.dark(x, y))
                continue;
            for (int py = 0; py < scale; ++py)
            {
                uint8_t* row = &rgba[(((size_t)(y + border) * scale + py) * width + (size_t)(x + border) * scale) * 4];
                for (int px = 0; px < scale; ++px, row += 4)
                    row[0] = row[1] = row[2] = 0;
            }
        }
}

} // namespace dil
