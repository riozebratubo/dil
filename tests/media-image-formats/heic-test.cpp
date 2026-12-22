// Checks DIL's HEIC path on Windows (WIC) against libheif's decode.
//
//   tests\media-image-formats\heic-test.ps1
//
// Needs the HEIF Image Extensions and the HEVC Video Extensions installed;
// without them every file has to fail with the message that names them, and
// the test says so instead of failing.

#include "dil/runtime/dil_heic.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

int checks = 0, failures = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (ok)
        return;
    ++failures;
    printf("FAIL %s\n", what.c_str());
}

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
    if (argc < 2)
    {
        printf("usage: heic-test <dir made by make-heics.py>\n");
        return 2;
    }
    const std::string dir = argv[1];
    std::ifstream list(dir + "/list.txt");
    std::string line;
    bool no_codec = false;
    while (std::getline(list, line))
    {
        if (line.empty())
            continue;
        std::istringstream in(line);
        std::string name, extra;
        int w = 0, h = 0;
        double min_psnr = 0;
        in >> name >> w >> h >> min_psnr >> extra;
        const bool opaque = extra == "opaque";

        std::vector<unsigned char> file, want, got;
        read_file(dir + "/" + name + ".heic", file);
        read_file(dir + "/" + name + ".rgba", want);
        int gw = 0, gh = 0;
        std::string err;
        if (!dil::decode_heic(file.data(), file.size(), got, gw, gh, err))
        {
            if (err.find("Microsoft Store") != std::string::npos)
            {
                no_codec = true;
                printf("skip %s: %s\n", name.c_str(), err.c_str());
                continue;
            }
            check(false, name + ": " + err);
            continue;
        }
        check(gw == w && gh == h, name + ": " + std::to_string(gw) + "x" + std::to_string(gh) + ", wanted " +
                                      std::to_string(w) + "x" + std::to_string(h));
        if (FILE* f = fopen((dir + "/" + name + ".got.rgba").c_str(), "wb"))
        {
            fwrite(got.data(), 1, got.size(), f);
            fclose(f);
        }
        if (gw != w || gh != h || want.size() != got.size())
            continue;
        if (opaque)
        {
            // WIC does not read a HEIC's alpha plane: the picture is opaque.
            bool all = true;
            for (size_t i = 3; i < got.size(); i += 4)
                all = all && got[i] == 255;
            printf("%s %-12s %4dx%-4d opaque, as WIC draws it\n", all ? "ok  " : "FAIL", name.c_str(), w, h);
            check(all, name + ": opaque");
            continue;
        }
        double se = 0, sa = 0;
        for (size_t i = 0; i < got.size(); i += 4)
        {
            for (int k = 0; k < 3; ++k)
            {
                const double d = (double)got[i + k] - want[i + k];
                se += d * d;
            }
            const double d = (double)got[i + 3] - want[i + 3];
            sa += d * d;
        }
        const double px = (double)(got.size() / 4);
        const double pc = se <= 0 ? 99 : 10 * log10(255.0 * 255.0 * px * 3 / se);
        const double pa = sa <= 0 ? 99 : 10 * log10(255.0 * 255.0 * px / sa);
        const bool ok = pc >= min_psnr && pa >= min_psnr;
        printf("%s %-12s %4dx%-4d colour %5.1f dB  alpha %5.1f dB\n", ok ? "ok  " : "FAIL", name.c_str(), w, h, pc, pa);
        check(ok, name + ": PSNR under " + std::to_string((int)min_psnr));
    }
    if (no_codec)
        printf("the HEIF / HEVC extensions are not installed: decoding was not checked\n");

    {
        std::vector<unsigned char> px;
        int w = 0, h = 0;
        std::string err;
        const unsigned char junk[] = "\0\0\0\x18" "ftypheic\0\0\0\0mif1heic";
        check(!dil::decode_heic(junk, sizeof(junk) - 1, px, w, h, err) && !err.empty(), "junk refused");
    }
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
