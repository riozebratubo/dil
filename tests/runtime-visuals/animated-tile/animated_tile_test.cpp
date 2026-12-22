// AnimatedImage is drawn as an Image draws its picture (review 2026-11-03e):
// fillMode: Image.Tile repeats the frame over the item, where it painted one
// frame stretched over it whatever fillMode said.

#include "animated_tile.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

#include <filesystem>

#include <string>

using dil::test::Screen;
using Probe = ui::AnimatedTileProbe;

namespace {

// A 4 x 4 GIF of two frames: the first red in its top-left 2 x 2, blue elsewhere.
const unsigned char kGif[] = {
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x04, 0x00, 0x04, 0x00, 0x81, 0x00, 0x00, 0xff, 0x00, 0x00,
    0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0xff, 0x0b, 0x4e, 0x45, 0x54, 0x53,
    0x43, 0x41, 0x50, 0x45, 0x32, 0x2e, 0x30, 0x03, 0x01, 0x00, 0x00, 0x00, 0x21, 0xf9, 0x04, 0x00,
    0x0a, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x04, 0x00, 0x00, 0x08, 0x0d,
    0x00, 0x01, 0x00, 0x08, 0x10, 0x40, 0x20, 0xc1, 0x83, 0x08, 0x03, 0x04, 0x04, 0x00, 0x21, 0xf9,
    0x04, 0x01, 0x0a, 0x00, 0x01, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x81,
    0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x06, 0x00, 0x01,
    0x08, 0x04, 0x10, 0x10, 0x00, 0x3b,
};

// Written where the test runs, and named by its whole path: a relative
// source is an asset's name.
std::string gif_path()
{
    const char* path = "animated_tile.gif";
    if (FILE* f = fopen(path, "wb"))
    {
        fwrite(kGif, 1, sizeof kGif, f);
        fclose(f);
    }
    return std::filesystem::absolute(path).generic_string();
}

dil::test::ScreenOptions options()
{
    dil::test::ScreenOptions o;
    o.width  = 40;
    o.height = 40;
    return o;
}

bool red(const dil::test::Bitmap& b, int x, int y)
{
    const uint8_t* p = &b.rgba[((size_t)y * b.w + x) * 4];
    return p[0] > 128 && p[2] < 128;
}

// How often a row a quarter of the way down turns from red to blue or back.
int changes(Screen<Probe>& s, bool tiled)
{
    s->set_tiled(tiled);
    for (int i = 0; i < 50 && !s->ready(); ++i)
        s.idle(20);
    s.frames(3);
    const dil::test::Bitmap b = s.grab();
    if (!b.ok())
        return -1;
    const int y = b.h / 4;
    int       n = 0;
    for (int x = 1; x < b.w; ++x)
        n += red(b, x, y) != red(b, x - 1, y);
    return n;
}

} // namespace

DIL_TEST(AnimatedImage, tiles_as_an_image_does)
{
    Screen<Probe> s(options());
    s->set_src(gif_path());
    VERIFY(s.settle());
    const int stretched = changes(s, false);
    const int tiled     = changes(s, true);
    // Stretched, the red quarter is the left half of the row: one change.
    COMPARE(stretched, 1);
    // Tiled, a 4-pixel picture repeats across 40 dp: red and blue many times.
    EXPECT2(tiled >= 6, "tiled: " + std::to_string(tiled) + " changes across the row");
    remove("animated_tile.gif");
}
