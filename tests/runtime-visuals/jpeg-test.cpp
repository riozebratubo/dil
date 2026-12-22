// Checks DIL's JPEG decoder against reference RGBA that something else wrote.
//
//   tests\runtime-visuals\jpeg-test.ps1
//
// The script makes each picture twice with System.Drawing: once as a .jpg for
// DIL to decode, and once as a raw .rgba of the *same* JPEG decoded by Windows,
// which is the reference. A lossy format cannot be compared with the original
// bitmap, but two decoders of the same file have to agree: the transform and
// the quantisation are in the file, so the only differences left are rounding
// in the inverse transform and how chroma is upsampled.
//
// Also checks the shrink-on-decode path, and that a truncated or corrupted file
// is refused rather than read past.

#include "dil/runtime/dil_jpeg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

namespace {

int checks = 0, failures = 0;

void check(bool ok, const char* what)
{
    ++checks;
    if (ok)
        return;
    ++failures;
    printf("FAIL %s\n", what);
}

bool read_file(const char* path, std::vector<unsigned char>& out)
{
    FILE* f = fopen(path, "rb");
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

// How far apart two decodings are: the mean absolute difference per channel,
// and the worst single channel.
void compare(const std::vector<unsigned char>& a, const std::vector<unsigned char>& b,
             double& mean, int& worst)
{
    double sum = 0.0;
    worst = 0;
    size_t n = 0;
    for (size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4)
        for (int k = 0; k < 3; ++k)
        {
            const int d = (int)a[i + k] - (int)b[i + k];
            const int m = d < 0 ? -d : d;
            sum += m;
            if (m > worst)
                worst = m;
            ++n;
        }
    mean = n ? sum / (double)n : 0.0;
}

void one(const std::string& dir, const char* name, int w, int h, double mean_limit,
         int worst_limit)
{
    std::vector<unsigned char> jpg, want;
    const std::string jpath = dir + "/" + name + ".jpg";
    const std::string rpath = dir + "/" + name + ".rgba";
    if (!read_file(jpath.c_str(), jpg) || !read_file(rpath.c_str(), want))
    {
        printf("FAIL %s: cannot read the pair\n", name);
        ++failures;
        ++checks;
        return;
    }

    std::vector<unsigned char> got;
    int gw = 0, gh = 0;
    std::string err;
    const bool ok = dil::decode_jpeg(jpg.data(), jpg.size(), got, gw, gh, err);
    if (!ok)
    {
        printf("FAIL %s: %s\n", name, err.c_str());
        ++failures;
        ++checks;
        return;
    }

    char label[256];
    snprintf(label, sizeof(label), "%s: %d x %d", name, w, h);
    check(gw == w && gh == h, label);
    if (gw != w || gh != h)
        return;

    double mean = 0.0;
    int    worst = 0;
    compare(got, want, mean, worst);
    snprintf(label, sizeof(label), "%s: mean %.3f <= %.3f, worst %d <= %d",
             name, mean, mean_limit, worst, worst_limit);
    check(mean <= mean_limit && worst <= worst_limit, label);
    printf("     %-14s %4d x %-4d  mean %.3f  worst %d\n", name, gw, gh, mean, worst);
}

void shrink(const std::string& dir, const char* name, int full_w, int full_h)
{
    std::vector<unsigned char> jpg;
    if (!read_file((dir + "/" + name + ".jpg").c_str(), jpg))
        return;

    // `shift` is the power of two the picture is expected to come out at (1, 2,
    // 4 or 8 times smaller); the size is the full size divided by that, rounded up.
    struct Want { int max_w, max_h, shift; };
    const Want wants[] = {
        { full_w,      full_h,      0 },
        { full_w / 2,  full_h / 2,  1 },
        { full_w / 4,  full_h / 4,  2 },
        { full_w / 8,  full_h / 8,  3 },
        { 1,           1,           3 },   // never past an eighth
        { full_w / 2,  0,           1 },   // one axis asked for, the other left alone
        { 0,           full_h / 4,  2 },
        { 0,           0,           0 },   // nothing asked: the whole picture
        { full_w,      full_h / 8,  0 },   // the axis that needs the most decides
        { full_w * 2,  full_h * 2,  0 },   // bigger than the picture is never a reason to enlarge
    };
    for (const Want& want : wants)
    {
        std::vector<unsigned char> got;
        int gw = 0, gh = 0;
        std::string err;
        const bool ok = dil::decode_jpeg(jpg.data(), jpg.size(), got, gw, gh, err,
                                         want.max_w, want.max_h);
        const int step = 1 << want.shift;
        const int w = (full_w + step - 1) >> want.shift;
        const int h = (full_h + step - 1) >> want.shift;
        char label[200];
        snprintf(label, sizeof(label), "%s: asked for %d x %d, got %d x %d (wanted %d x %d)",
                 name, want.max_w, want.max_h, gw, gh, w, h);
        check(ok && gw == w && gh == h, label);
        check(got.size() == (size_t)gw * gh * 4, "the buffer is the size it says");
    }
}

void broken(const std::string& dir, const char* name)
{
    std::vector<unsigned char> jpg;
    if (!read_file((dir + "/" + name + ".jpg").c_str(), jpg))
        return;

    // Every prefix. A file cut before its last MCU has to be refused; one cut
    // only in the bytes after the picture is complete is another matter, and
    // accepting that is right -- so what is checked is that nothing short is
    // accepted.
    int    refused = 0, prefixes = 0;
    size_t first_ok = jpg.size();
    for (size_t n = 1; n < jpg.size(); n += 1 + jpg.size() / 200)
    {
        std::vector<unsigned char> got;
        int gw = 0, gh = 0;
        std::string err;
        ++prefixes;
        if (!dil::decode_jpeg(jpg.data(), n, got, gw, gh, err))
        {
            ++refused;
        }
        else if (n < first_ok)
        {
            first_ok = n;
            check(got.size() == (size_t)gw * gh * 4, "a prefix that decodes produces a whole picture");
        }
    }
    char label[160];
    snprintf(label, sizeof(label),
             "truncation: %d of %d prefixes refused; the shortest accepted is %d%% of the file",
             refused, prefixes, (int)(first_ok * 100 / jpg.size()));
    check(first_ok * 100 >= jpg.size() * 97, label);
    printf("     %s\n", label);

    // One byte flipped anywhere: it may decode or it may not, but it must not
    // crash and must not claim a size it did not produce.
    int survived = 0, tries = 0;
    for (size_t i = 0; i < jpg.size(); i += 1 + jpg.size() / 400)
    {
        std::vector<unsigned char> copy = jpg;
        copy[i] ^= 0xA5;
        std::vector<unsigned char> got;
        int gw = 0, gh = 0;
        std::string err;
        ++tries;
        const bool ok = dil::decode_jpeg(copy.data(), copy.size(), got, gw, gh, err);
        if (!ok || got.size() == (size_t)gw * gh * 4)
            ++survived;
    }
    snprintf(label, sizeof(label), "corruption: survived %d of %d flipped bytes",
             survived, tries);
    check(survived == tries, label);
}

// Three components with no JFIF or Adobe marker, called R, G and B, are RGB
// planes, as libjpeg reads them: the same file with its JFIF marker taken out
// and its components renamed has to come out as the YCbCr planes themselves,
// untransformed, where the original came out converted.
void rgb_named(const std::string& dir, const char* name)
{
    std::vector<unsigned char> jpg;
    if (!read_file((dir + "/" + name + ".jpg").c_str(), jpg))
        return;
    std::vector<unsigned char> ycc;
    int w0 = 0, h0 = 0;
    std::string err;
    const bool ok0 = dil::decode_jpeg(jpg.data(), jpg.size(), ycc, w0, h0, err);

    bool sof = false;
    for (size_t i = 2; i + 4 <= jpg.size() && jpg[i] == 0xFF;)
    {
        const unsigned char m   = jpg[i + 1];
        const size_t        len = (size_t)(jpg[i + 2] << 8 | jpg[i + 3]);
        if (m == 0xE0)
        {
            jpg.erase(jpg.begin() + (long)i, jpg.begin() + (long)(i + 2 + len));
            continue;
        }
        if ((m == 0xC0 || m == 0xC2) && jpg[i + 9] == 3)
        {
            jpg[i + 10] = 'R';
            jpg[i + 13] = 'G';
            jpg[i + 16] = 'B';
            sof         = true;
        }
        if (m == 0xDA)
        {
            static const unsigned char ids[3] = { 'R', 'G', 'B' };
            for (int k = 0; k < jpg[i + 4] && k < 3; ++k)
                jpg[i + 5 + 2 * k] = ids[k];
            break;
        }
        i += 2 + len;
    }

    std::vector<unsigned char> rgb;
    int w1 = 0, h1 = 0;
    const bool ok1 = dil::decode_jpeg(jpg.data(), jpg.size(), rgb, w1, h1, err);
    bool same = sof && ok0 && ok1 && w0 == w1 && h0 == h1 && ycc.size() == rgb.size();
    auto clamp = [](int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); };
    for (size_t i = 0; same && i < rgb.size(); i += 4)
    {
        // The decoder's own YCbCr conversion, on the planes the renamed file gave.
        const int y = rgb[i], cb = rgb[i + 1] - 128, cr = rgb[i + 2] - 128, yf = y * 65536 + 32768;
        same = ycc[i] == clamp((yf + cr * 91881) >> 16) && ycc[i + 1] == clamp((yf - cb * 22554 - cr * 46802) >> 16) &&
               ycc[i + 2] == clamp((yf + cb * 116130) >> 16);
    }
    check(same, "components called R, G, B with no JFIF marker are RGB, not YCbCr");
}

} // namespace

int main(int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";

    // Windows' own decoder is the reference. The limits are what two correct
    // decoders differ by once both interpolate chroma: rounding in the inverse
    // transform, and nothing else.
    one(dir, "gradient", 160, 120, 0.5, 6);
    one(dir, "sharp",    128, 128, 0.5, 6);
    one(dir, "photo",    240,  80, 0.5, 6);
    one(dir, "grey",     100, 100, 0.5, 6);

    shrink(dir, "photo", 240, 80);
    broken(dir, "sharp");
    rgb_named(dir, "photo");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
