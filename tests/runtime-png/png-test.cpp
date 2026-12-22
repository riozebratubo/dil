// Checks dil::decode_png against what zlib wrote.
//
//   tests\runtime-png\png-test.ps1
//
// make-pngs.py writes a .png and a .rgba beside it; this decodes the first and
// compares it to the second, pixel for pixel. The bad_*.png files must be
// refused, with a message that names what was wrong.
#include "dil/runtime/dil_png.h"

#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

namespace {

int failures = 0;
int checks   = 0;

std::vector<uint8_t> read_file(const std::string& path, bool& ok)
{
    std::vector<uint8_t> out;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
    {
        ok = false;
        return out;
    }
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize((size_t)(size < 0 ? 0 : size));
    if (!out.empty() && fread(out.data(), 1, out.size(), f) != out.size())
        ok = false;
    fclose(f);
    return out;
}

void good(const std::string& dir, const char* name)
{
    ++checks;

    bool ok = true;
    const std::vector<uint8_t> png = read_file(dir + "/" + name + ".png", ok);
    const std::vector<uint8_t> want = read_file(dir + "/" + name + ".rgba", ok);
    if (!ok || png.empty() || want.size() < 8)
    {
        printf("FAIL %-12s could not read its files\n", name);
        ++failures;
        return;
    }

    const int want_w = (int)((want[0] << 24) | (want[1] << 16) | (want[2] << 8) | want[3]);
    const int want_h = (int)((want[4] << 24) | (want[5] << 16) | (want[6] << 8) | want[7]);

    std::vector<uint8_t> got;
    int w = 0, h = 0;
    std::string error;
    if (!dil::decode_png(png.data(), png.size(), got, w, h, error))
    {
        printf("FAIL %-12s refused: %s\n", name, error.c_str());
        ++failures;
        return;
    }
    if (w != want_w || h != want_h)
    {
        printf("FAIL %-12s decoded %dx%d, expected %dx%d\n", name, w, h, want_w, want_h);
        ++failures;
        return;
    }
    if (got.size() != want.size() - 8)
    {
        printf("FAIL %-12s decoded %zu bytes, expected %zu\n",
               name, got.size(), want.size() - 8);
        ++failures;
        return;
    }
    for (size_t i = 0; i < got.size(); ++i)
    {
        if (got[i] != want[i + 8])
        {
            const size_t p = i / 4;
            printf("FAIL %-12s pixel %zu,%zu channel %zu is %u, expected %u\n",
                   name, p % (size_t)w, p / (size_t)w, i % 4,
                   (unsigned)got[i], (unsigned)want[i + 8]);
            ++failures;
            return;
        }
    }
    printf("ok   %-12s %dx%d\n", name, w, h);
}

void bad(const std::string& dir, const char* name, const char* expect)
{
    ++checks;

    bool ok = true;
    const std::vector<uint8_t> png = read_file(dir + "/" + name + ".png", ok);
    if (!ok || png.empty())
    {
        printf("FAIL %-16s could not read it\n", name);
        ++failures;
        return;
    }

    std::vector<uint8_t> got;
    int w = 0, h = 0;
    std::string error;
    if (dil::decode_png(png.data(), png.size(), got, w, h, error))
    {
        printf("FAIL %-16s was accepted\n", name);
        ++failures;
        return;
    }
    if (!got.empty())
    {
        printf("FAIL %-16s was refused but left pixels behind\n", name);
        ++failures;
        return;
    }
    if (error.find(expect) == std::string::npos)
    {
        printf("FAIL %-16s said \"%s\", which does not mention \"%s\"\n",
               name, error.c_str(), expect);
        ++failures;
        return;
    }
    printf("ok   %-16s refused: %s\n", name, error.c_str());
}

void truncations(const std::string& dir)
{
    // Every prefix of a real PNG must be refused rather than read past its end.
    bool ok = true;
    const std::vector<uint8_t> png = read_file(dir + "/rgba.png", ok);
    if (!ok || png.size() < 16)
    {
        printf("FAIL truncation   could not read rgba.png\n");
        ++failures;
        return;
    }

    ++checks;
    for (size_t n = 1; n < png.size(); ++n)
    {
        std::vector<uint8_t> got;
        int w = 0, h = 0;
        std::string error;
        if (dil::decode_png(png.data(), n, got, w, h, error))
        {
            printf("FAIL truncation   the first %zu of %zu bytes was accepted\n",
                   n, png.size());
            ++failures;
            return;
        }
    }
    printf("ok   truncation   all %zu prefixes refused\n", png.size() - 1);
}

void corruption(const std::string& dir)
{
    // Flipping bits in the image data must not crash or run away: the decoder
    // either refuses or produces an image of the size the header promised.
    bool ok = true;
    std::vector<uint8_t> png = read_file(dir + "/big.png", ok);
    if (!ok || png.size() < 100)
    {
        printf("FAIL corruption   could not read big.png\n");
        ++failures;
        return;
    }

    ++checks;
    for (size_t i = 40; i < png.size(); i += 7)
    {
        const uint8_t save = png[i];
        png[i] = (uint8_t)(save ^ 0xA5);

        std::vector<uint8_t> got;
        int w = 0, h = 0;
        std::string error;
        if (dil::decode_png(png.data(), png.size(), got, w, h, error))
        {
            if (got.size() != (size_t)w * (size_t)h * 4)
            {
                printf("FAIL corruption   byte %zu gave %zu bytes for %dx%d\n",
                       i, got.size(), w, h);
                ++failures;
                png[i] = save;
                return;
            }
        }
        png[i] = save;
    }
    printf("ok   corruption   survived every flipped byte\n");
}

} // namespace

int main(int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";

    good(dir, "rgba");
    good(dir, "rgb");
    good(dir, "grey");
    good(dir, "grey_alpha");
    good(dir, "palette");
    good(dir, "stored");
    good(dir, "fixed");
    good(dir, "runs");
    good(dir, "big");
    good(dir, "one");
    good(dir, "grey_key");
    good(dir, "rgb_key");

    bad(dir, "bad_signature", "not a PNG");
    for (const char* t : { "grey1", "grey2", "grey4", "grey16", "grey2_key", "palette1", "palette2", "palette4",
                           "palette2_alpha", "rgb16_key", "grey_alpha16", "rgba16", "adam7_rgba", "adam7_palette4",
                           "adam7_grey16", "adam7_one", "adam7_small" })
        good(dir, t);

    bad(dir, "bad_depth", "bits per sample");
    bad(dir, "bad_interlace", "interlace method");
    bad(dir, "bad_data", "damaged");
    bad(dir, "bad_empty", "no image data");
    bad(dir, "bad_index", "palette");
    bad(dir, "bad_length", "middle of a chunk");

    truncations(dir);
    corruption(dir);

    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
