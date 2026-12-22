// Mutation fuzzing of DIL's AVIF path (dil_avif.cpp over dav1d, dil_heif.cpp):
// grids, alpha, transforms and sequences fed broken boxes and broken AV1.
// DIL's own code is built with AddressSanitizer (avif-test/CMakeLists.txt's
// avif-fuzz target); dav1d is not, being fuzzed upstream. Every decode may
// refuse; none may crash.
//
//   tests\media-image-formats\avif-test.ps1 -Fuzz 300

#include "dil/runtime/dil_avif.h"
#include "dil/runtime/dil_heif.h"

#include <stdio.h>
#include <stdlib.h>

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

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        printf("usage: avif-fuzz <iterations> <file.avif>...\n");
        return 2;
    }
    const int iterations = atoi(argv[1]);
    std::mt19937 rng(777);
    int decoded = 0, refused = 0;
    for (int a = 2; a < argc; ++a)
    {
        std::vector<unsigned char> seed;
        if (!read_file(argv[a], seed) || seed.empty())
            continue;
        for (int i = 0; i < iterations; ++i)
        {
            std::vector<unsigned char> d = seed;
            const int rounds = 1 + (int)(rng() % 3);
            for (int k = 0; k < rounds; ++k)
            {
                const size_t at = rng() % d.size();
                switch (rng() % 4)
                {
                case 0: d[at] ^= (unsigned char)(1u << (rng() % 8)); break;
                case 1: d[at] = (unsigned char)rng(); break;
                case 2: d.resize(at + 1); break;
                default:
                    // Box headers live near the front: hit them more often.
                    d[rng() % (d.size() < 600 ? d.size() : 600)] = (unsigned char)rng();
                    break;
                }
            }
            std::string err;
            std::vector<unsigned char> px;
            int w = 0, h = 0;
            if (dil::decode_avif(d.data(), d.size(), px, w, h, err))
                ++decoded;
            else
                ++refused;
            std::unique_ptr<dil::FrameReader> r = dil::open_avif(d.data(), d.size(), err);
            if (r)
                for (int f = 0; f < r->frame_count() && f < 6; ++f)
                    if (!r->next(err))
                        break;
            int n = 0;
            dil::heif::info(d.data(), d.size(), w, h, n, err);
        }
        printf("%s done\n", argv[a]);
    }
    printf("decoded %d, refused %d, no crash\n", decoded, refused);
    return 0;
}
