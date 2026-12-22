// Image against the reference (image-1112-probe.dil has the cases): a mirrored
// tiling, a mirrored Image.Pad in a box narrower than its picture, and the
// side PreserveAspectFit works out. The comment beside a check is what DIL
// drew before.
//
//   .\tests\runtime-visuals\image-1112-dtest.ps1
#include "image-1112-probe.dil.h"

#include "dil/support/dil_desktop.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cstdint>
#include <cstdio>
#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 100.0f;
    o.height = 60.0f;
    o.scale  = 1.0f;
    return o;
}

// The picture is beside this file, wherever the test runs from.
void pictures()
{
    const std::string f = __FILE__;
    dil::desktop::add_asset_root(f.substr(0, f.find_last_of("/\\")));
}

const uint32_t kRed = 0xff0000, kGreen = 0x00ff00, kBlue = 0x0000ff;

uint32_t at(const dil::test::Bitmap& b, int x, int y)
{
    const size_t i = ((size_t)y * (size_t)b.w + (size_t)x) * 4;
    return ((uint32_t)b.rgba[i] << 16) | ((uint32_t)b.rgba[i + 1] << 8) | (uint32_t)b.rgba[i + 2];
}

} // namespace

// Unmirrored, the top row is R R G G | R R G G | R R; the reference turns all ten over:
// R R | G G R R | G G R R.
DIL_TEST(Image1112, a_mirrored_tiling_turns_over_all_that_shows)
{
    pictures();
    Screen<ui::Image1112> s(opts());
    s.settle();
    s.frames(2);
    const dil::test::Bitmap b = s.grab();
    DIL_EXPECT(b.ok());
    if (!b.ok())
        return;
    DIL_EXPECT(at(b, 0, 0) == kRed);     // green: each tile turned where it lay
    DIL_EXPECT(at(b, 2, 0) == kGreen);   // red
    DIL_EXPECT(at(b, 9, 0) == kRed);     // green

    // Down the box, nine rows: R R B B R R B B R turned over is R B B R R B B R R.
    DIL_EXPECT(at(b, 20, 0) == kRed);    // blue
    DIL_EXPECT(at(b, 20, 1) == kBlue);
    DIL_EXPECT(at(b, 20, 8) == kRed);    // blue
}

// The picture's top row is R R G G; its right three, R G G, mirrored: G G R.
DIL_TEST(Image1112, a_mirrored_pad_turns_over_what_shows)
{
    pictures();
    Screen<ui::Image1112> s(opts());
    s.settle();
    s.frames(2);
    const dil::test::Bitmap b = s.grab();
    DIL_EXPECT(b.ok());
    if (!b.ok())
        return;
    DIL_EXPECT(at(b, 40, 0) == kGreen);
    DIL_EXPECT(at(b, 41, 0) == kGreen);   // red: the left three of the whole picture mirrored, G R R
    DIL_EXPECT(at(b, 42, 0) == kRed);
}

DIL_TEST(Image1112, aspect_fit_works_out_the_side_left_to_it)
{
    pictures();
    Screen<ui::Image1112> s(opts());
    s.settle();
    s.frames(2);
    DIL_EXPECT_NEAR(s->narrowHeight(), 2.0, 0.001);   // 4: the picture's own
    DIL_EXPECT_NEAR(s->lowWidth(), 1.0, 0.001);       // 4
    // Given larger than the picture, it is not enlarged; and another fill
    // mode leaves the side its own.
    DIL_EXPECT_NEAR(s->wideHeight(), 4.0, 0.001);
    DIL_EXPECT_NEAR(s->wholeHeight(), 4.0, 0.001);
}
