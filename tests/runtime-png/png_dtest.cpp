// Checks dil::decode_png against what zlib wrote, ported onto dil/test.
// Same cases as png-test.cpp; each is now its own
// registered test instead of a line in one hand-rolled tally.
//
//   tests\runtime-png\png-dtest.ps1
//
// make-pngs.py writes a .png and a .rgba beside it; this decodes the first and
// compares it to the second, pixel for pixel. The bad_*.png files must be
// refused, with a message that names what was wrong. Run from the directory
// make-pngs.py wrote into (png-dtest.ps1 does this for you).
#include "dil/test/dil_test.h"

#include "dil/runtime/dil_png.h"

#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

namespace {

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

struct GoodRow { const char* tag; };

DIL_TEST_ROWS(Png, decodes, GoodRow,
    { "rgba" }, { "rgb" }, { "grey" }, { "grey_alpha" }, { "palette" }, { "stored" },
    { "fixed" }, { "runs" }, { "big" }, { "one" }, { "grey_key" }, { "rgb_key" },
    // Every depth PNG has, and Adam7 (review 2026-11-02i).
    { "grey1" }, { "grey2" }, { "grey4" }, { "grey16" }, { "grey2_key" }, { "palette1" }, { "palette2" },
    { "palette4" }, { "palette2_alpha" }, { "rgb16_key" }, { "grey_alpha16" }, { "rgba16" },
    { "adam7_rgba" }, { "adam7_palette4" }, { "adam7_grey16" }, { "adam7_one" }, { "adam7_small" })
{
    bool ok = true;
    const std::vector<uint8_t> png  = read_file(std::string(row.tag) + ".png", ok);
    const std::vector<uint8_t> want = read_file(std::string(row.tag) + ".rgba", ok);
    VERIFY2(ok && !png.empty() && want.size() >= 8, "could not read its files");

    const int want_w = (int)((want[0] << 24) | (want[1] << 16) | (want[2] << 8) | want[3]);
    const int want_h = (int)((want[4] << 24) | (want[5] << 16) | (want[6] << 8) | want[7]);

    std::vector<uint8_t> got;
    int w = 0, h = 0;
    std::string error;
    VERIFY2(dil::decode_png(png.data(), png.size(), got, w, h, error), "refused: " + error);
    COMPARE(w, want_w);
    COMPARE(h, want_h);
    COMPARE(got.size(), want.size() - 8);
    for (size_t i = 0; i < got.size(); ++i)
    {
        if (got[i] != want[i + 8])
        {
            const size_t p = i / 4;
            char         msg[128];
            snprintf(msg, sizeof(msg), "pixel %zu,%zu channel %zu is %u, expected %u",
                     p % (size_t)w, p / (size_t)w, i % 4, (unsigned)got[i], (unsigned)want[i + 8]);
            FAIL(msg);
        }
    }
}

struct BadRow { const char* tag; const char* expect; };

DIL_TEST_ROWS(Png, refuses, BadRow,
    { "bad_signature", "not a PNG" }, { "bad_depth", "bits per sample" }, { "bad_interlace", "interlace method" },
    { "bad_data", "damaged" }, { "bad_empty", "no image data" }, { "bad_index", "palette" },
    { "bad_length", "middle of a chunk" })
{
    bool ok = true;
    const std::vector<uint8_t> png = read_file(std::string(row.tag) + ".png", ok);
    VERIFY2(ok && !png.empty(), "could not read it");

    std::vector<uint8_t> got;
    int w = 0, h = 0;
    std::string error;
    const bool accepted = dil::decode_png(png.data(), png.size(), got, w, h, error);
    VERIFY2(!accepted, "was accepted");
    VERIFY2(got.empty(), "was refused but left pixels behind");
    VERIFY2(error.find(row.expect) != std::string::npos,
            "said \"" + error + "\", which does not mention \"" + std::string(row.expect) + "\"");
}

// Every prefix of a real PNG must be refused rather than read past its end.
DIL_TEST(Png, truncation)
{
    bool ok = true;
    const std::vector<uint8_t> png = read_file("rgba.png", ok);
    VERIFY2(ok && png.size() >= 16, "could not read rgba.png");

    for (size_t n = 1; n < png.size(); ++n)
    {
        std::vector<uint8_t> got;
        int w = 0, h = 0;
        std::string error;
        if (dil::decode_png(png.data(), n, got, w, h, error))
        {
            char msg[128];
            snprintf(msg, sizeof(msg), "the first %zu of %zu bytes was accepted", n, png.size());
            FAIL(msg);
        }
    }
}

// Framework review 2026-11-03d: a header naming 16384 x 16384 at 16 bits was
// inflated to its 2 GB of rows (a couple of MB of zeros deflates to that) and
// given 1 GB of RGBA on top, where bad_alloc ends the app; JPEG, WebP and GIF
// refuse that much. Refused now, before any of it is inflated.
DIL_TEST(Png, too_large_to_hold_is_refused_before_inflating)
{
    auto be32 = [](std::vector<uint8_t>& v, uint32_t x) {
        for (int s = 24; s >= 0; s -= 8)
            v.push_back((uint8_t)(x >> s));
    };
    auto chunk = [&](std::vector<uint8_t>& v, const char* type, const std::vector<uint8_t>& body) {
        be32(v, (uint32_t)body.size());
        v.insert(v.end(), type, type + 4);
        v.insert(v.end(), body.begin(), body.end());
        be32(v, 0);   // the CRC, which the decoder does not read
    };
    std::vector<uint8_t> png = { 137, 'P', 'N', 'G', '\r', '\n', 26, '\n' };
    std::vector<uint8_t> ihdr;
    be32(ihdr, 16384);
    be32(ihdr, 16384);
    ihdr.insert(ihdr.end(), { 16, 6, 0, 0, 0 });   // 16-bit RGBA
    chunk(png, "IHDR", ihdr);
    // zlib's header, then an empty final stored block: a stream that is fine
    // as far as it goes.
    chunk(png, "IDAT", { 0x78, 0x01, 0x01, 0x00, 0x00, 0xFF, 0xFF });
    chunk(png, "IEND", {});

    std::vector<uint8_t> got;
    int                  w = 0, h = 0;
    std::string          error;
    VERIFY(!dil::decode_png(png.data(), png.size(), got, w, h, error));
    EXPECT2(error.find("too large") != std::string::npos, error);
    EXPECT(got.empty());
}

// Flipping bits in the image data must not crash or run away: the decoder
// either refuses or produces an image of the size the header promised.
DIL_TEST(Png, corruption)
{
    bool ok = true;
    std::vector<uint8_t> png = read_file("big.png", ok);
    VERIFY2(ok && png.size() >= 100, "could not read big.png");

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
                char msg[128];
                snprintf(msg, sizeof(msg), "byte %zu gave %zu bytes for %dx%d", i, got.size(), w, h);
                png[i] = save;
                FAIL(msg);
            }
        }
        png[i] = save;
    }
}

} // namespace
