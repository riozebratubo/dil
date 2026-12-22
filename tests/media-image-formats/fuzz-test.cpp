// Mutation fuzzing of the decoders that read untrusted bytes: WebP (every
// frame of an animation), the frame-at-a-time GIF reader, and the HEIF
// container (what dilc and the AVIF/HEIC paths parse). Built with
// AddressSanitizer by fuzz-test.ps1: a read or a write out of bounds stops the
// run with its stack, which is the failure this looks for. Every decode may
// refuse; none may crash.
//
//   tests\media-image-formats\fuzz-test.ps1 [-Iterations 20000]

#include "dil/runtime/dil_gif.h"
#include "dil/runtime/dil_heif.h"
#include "dil/runtime/dil_webp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <random>
#include <string>
#include <vector>

namespace {

bool read_file(const std::string& path, std::vector<unsigned char>& out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize((size_t)(n > 0 ? n : 0));
    const size_t got = n > 0 ? fread(out.data(), 1, (size_t)n, f) : 0;
    fclose(f);
    return got == out.size();
}

void mutate(std::vector<unsigned char>& d, std::mt19937& rng)
{
    if (d.empty())
        return;
    const int kind = (int)(rng() % 6);
    const size_t at = rng() % d.size();
    switch (kind)
    {
    case 0: d[at] ^= (unsigned char)(1u << (rng() % 8)); break;            // a bit
    case 1: d[at] = (unsigned char)rng(); break;                           // a byte
    case 2: d.resize(at + 1); break;                                       // cut short
    case 3:                                                                // a size field
        for (int k = 0; k < 4 && at + k < d.size(); ++k)
            d[at + k] = (unsigned char)(rng() % 3 == 0 ? 0xFF : rng());
        break;
    case 4:                                                                // a run of zeros
        for (size_t k = at; k < d.size() && k < at + 1 + rng() % 64; ++k)
            d[k] = 0;
        break;
    default:                                                               // a block repeated
    {
        const size_t len = 1 + rng() % 32;
        if (at + len < d.size())
            d.insert(d.begin() + (long)at, d.begin() + (long)at, d.begin() + (long)(at + len));
        break;
    }
    }
}

int g_decoded = 0, g_refused = 0;

void exercise(const std::vector<unsigned char>& d)
{
    std::string err;
    if (dil::is_webp(d.data(), d.size()))
    {
        int w = 0, h = 0, n = 0;
        dil::webp_info(d.data(), d.size(), w, h, n, err);
        std::unique_ptr<dil::FrameReader> r = dil::open_webp(d.data(), d.size(), err);
        if (!r)
        {
            ++g_refused;
            return;
        }
        for (int i = 0; i < r->frame_count() + 1; ++i)
            if (!r->next(err))
            {
                ++g_refused;
                return;
            }
        r->seek(0, err);
        ++g_decoded;
    }
    else if (dil::is_gif(d.data(), d.size()))
    {
        std::unique_ptr<dil::FrameReader> r = dil::open_gif(d.data(), d.size(), err);
        if (!r)
        {
            ++g_refused;
            return;
        }
        for (int i = 0; i < r->frame_count() + 1; ++i)
            if (!r->next(err))
            {
                ++g_refused;
                return;
            }
        ++g_decoded;
    }
    else
    {
        int w = 0, h = 0, n = 0;
        if (dil::heif::info(d.data(), d.size(), w, h, n, err))
            ++g_decoded;
        else
            ++g_refused;
        dil::heif::File f;
        if (dil::heif::parse(d.data(), d.size(), f, err))
            for (const dil::heif::Item& it : f.items)
            {
                std::vector<uint8_t> bytes;
                dil::heif::item_bytes(f, it, d.data(), d.size(), bytes, err);
                int pr = 0, tr = 0, mx = 0;
                bool full = false;
                dil::heif::hevc_colour(it.props, pr, tr, mx, full);
                std::vector<uint8_t> px((size_t)16 * 9 * 4, 7);
                int pw = 16, ph = 9;
                dil::heif::apply_transforms(it.props, px, pw, ph);
            }
    }
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        printf("usage: fuzz-test <iterations> <file>...\n");
        return 2;
    }
    const int iterations = atoi(argv[1]);
    std::vector<std::vector<unsigned char>> seeds;
    for (int i = 2; i < argc; ++i)
    {
        std::vector<unsigned char> d;
        if (read_file(argv[i], d) && !d.empty() && d.size() < (2u << 20))
            seeds.push_back(std::move(d));
    }
    printf("%zu seeds, %d iterations each\n", seeds.size(), iterations);
    std::mt19937 rng(12345);
    for (size_t s = 0; s < seeds.size(); ++s)
        for (int i = 0; i < iterations; ++i)
        {
            std::vector<unsigned char> d = seeds[s];
            const int rounds = 1 + (int)(rng() % 4);
            for (int k = 0; k < rounds; ++k)
                mutate(d, rng);
            exercise(d);
        }
    printf("decoded %d, refused %d, no crash\n", g_decoded, g_refused);
    return 0;
}
