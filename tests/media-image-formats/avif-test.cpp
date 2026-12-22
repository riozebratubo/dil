// Checks DIL's AVIF decoder against libavif's (through Pillow), frame by frame.
//
//   tests\media-image-formats\avif-test.ps1
//
// The AV1 is decoded by dav1d on both sides, so the pictures differ only in
// how YUV becomes RGB and how chroma is upsampled: each frame is held to a
// PSNR (make-avifs.py sets it), colour and alpha apart, rather than to an
// exact match. Sizes, frame counts and what heif::info says are exact.

#include "dil/runtime/dil_avif.h"
#include "dil/runtime/dil_heif.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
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

// PSNR of the colour (channels 0-2) and of the alpha, in dB; 99 for identical.
void psnr(const unsigned char* a, const unsigned char* b, size_t pixels, double& colour, double& alpha,
          double& mean_abs)
{
    double se = 0, sa = 0, abs_sum = 0;
    for (size_t i = 0; i < pixels; ++i)
    {
        for (int k = 0; k < 3; ++k)
        {
            const double d = (double)a[i * 4 + k] - (double)b[i * 4 + k];
            se += d * d;
            abs_sum += d < 0 ? -d : d;
        }
        const double d = (double)a[i * 4 + 3] - (double)b[i * 4 + 3];
        sa += d * d;
    }
    const double mc = se / (pixels * 3.0), ma = sa / (double)pixels;
    colour = mc <= 0 ? 99.0 : 10.0 * log10(255.0 * 255.0 / mc);
    alpha  = ma <= 0 ? 99.0 : 10.0 * log10(255.0 * 255.0 / ma);
    mean_abs = abs_sum / (pixels * 3.0);
}

void one(const std::string& dir, const std::string& line)
{
    std::istringstream in(line);
    std::string name, file;
    int frames = 0, w = 0, h = 0;
    double min_psnr = 0;
    in >> name >> frames >> w >> h >> min_psnr >> file;

    std::vector<unsigned char> data;
    if (!read_file(dir + "/" + file, data))
    {
        check(false, name + ": cannot read the file");
        return;
    }

    std::string err;
    int iw = 0, ih = 0, in_frames = 0;
    check(dil::heif::info(data.data(), data.size(), iw, ih, in_frames, err), name + ": info " + err);
    check(iw == w && ih == h, name + ": info size " + std::to_string(iw) + "x" + std::to_string(ih) +
                                  ", wanted " + std::to_string(w) + "x" + std::to_string(h));
    check(in_frames == frames, name + ": info frames " + std::to_string(in_frames));

    const auto t0 = std::chrono::steady_clock::now();
    std::unique_ptr<dil::FrameReader> r = dil::open_avif(data.data(), data.size(), err);
    check(r != nullptr, name + ": open " + err);
    if (!r)
        return;
    check(r->width() == w && r->height() == h, name + ": size " + std::to_string(r->width()) + "x" +
                                                   std::to_string(r->height()));
    check(r->frame_count() == frames, name + ": frame count " + std::to_string(r->frame_count()));

    double worst_c = 99, worst_a = 99, worst_mean = 0;
    for (int i = 0; i < r->frame_count() && i < frames; ++i)
    {
        if (!r->next(err))
        {
            check(false, name + " frame " + std::to_string(i) + ": " + err);
            return;
        }
        std::vector<unsigned char> want;
        if (!read_file(dir + "/" + name + "." + std::to_string(i) + ".rgba", want) ||
            want.size() != (size_t)w * h * 4 || r->width() != w || r->height() != h)
        {
            check(false, name + " frame " + std::to_string(i) + ": no reference of its size");
            return;
        }
        double c = 0, a = 0, m = 0;
        psnr(r->canvas(), want.data(), (size_t)w * h, c, a, m);
        if (c < worst_c) worst_c = c;
        if (a < worst_a) worst_a = a;
        if (m > worst_mean) worst_mean = m;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    char buf[256];
    snprintf(buf, sizeof(buf), "%-58s %4dx%-4d %3d fr  colour %5.1f dB  alpha %5.1f dB  mean|d| %.2f  %6.0f ms",
             name.c_str(), w, h, frames, worst_c, worst_a, worst_mean, ms);
    const bool ok = worst_c >= min_psnr && worst_a >= min_psnr;
    printf("%s %s\n", ok ? "ok  " : "FAIL", buf);
    check(ok, name + ": PSNR under " + std::to_string((int)min_psnr));

    // The still the Image element shows: the primary picture, or frame 0.
    if (name.find("_vs_png") == std::string::npos)
    {
        std::vector<unsigned char> px;
        int sw = 0, sh = 0;
        check(dil::decode_avif(data.data(), data.size(), px, sw, sh, err), name + ": decode_avif " + err);
        check(sw == w && sh == h, name + ": decode_avif size");
    }
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        printf("usage: avif-test <dir made by make-avifs.py>\n");
        return 2;
    }
    std::ifstream list(std::string(argv[1]) + "/list.txt");
    std::string line;
    while (std::getline(list, line))
        if (!line.empty())
            one(argv[1], line);

    // Junk and truncation: refused, never crashed on.
    {
        std::vector<unsigned char> file, px;
        int w = 0, h = 0;
        std::string err;
        if (read_file(std::string(argv[1]) + "/p_alpha.avif", file))
        {
            for (size_t cut = 8; cut < file.size(); cut += file.size() / 13 + 1)
                dil::decode_avif(file.data(), cut, px, w, h, err);
            for (size_t i = 0; i < file.size(); i += file.size() / 50 + 1)
            {
                std::vector<unsigned char> copy = file;
                copy[i] ^= 0x5A;
                dil::decode_avif(copy.data(), copy.size(), px, w, h, err);
            }
        }
        check(true, "truncated and corrupted files survived");
    }

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
