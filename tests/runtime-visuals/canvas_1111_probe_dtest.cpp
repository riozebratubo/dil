// The Canvas against the reference's (canvas-1111-probe.dil), from the comparison of
// 2026-11-11f: a stroke that lies on itself is painted once, and
// roundedRect() leaves the path where the does.
//
//   .\tests\runtime-visuals\canvas-1111-dtest.ps1
#include "canvas-1111-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"

#include <stdlib.h>

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 320.0f;
    o.height = 220.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

int grey(const dil::test::Bitmap& bm, int x, int y)
{
    if (!bm.ok() || x < 0 || y < 0 || x >= bm.w || y >= bm.h)
        return -1;
    return bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4];
}

std::string two(int a, int b) { return std::to_string(a) + " and " + std::to_string(b); }

} // namespace

DIL_TEST(Cv1111, a_see_through_line_that_crosses_itself_is_one_shape)
{
    Screen<ui::Cv1111> s(opts());
    s.frames(4);
    const dil::test::Bitmap bm = s.grab();
    DIL_VERIFY2(bm.ok(), "the screen grabs");
    // Half black over white. The first leg alone at (25, 50); the last leg
    // comes down through it at (50, 50).
    const int arm = grey(bm, 25, 50), crossed = grey(bm, 50, 50);
    DIL_EXPECT2(abs(arm - 128) < 8, "the line alone is " + std::to_string(arm) + "; want about 128");
    DIL_EXPECT2(abs(arm - crossed) < 6,
                "the line alone and where it crosses itself: " + two(arm, crossed) + "; want the same (it was 64 there)");
}

DIL_TEST(Cv1111, lines_of_one_path_that_cross_are_one_shape)
{
    Screen<ui::Cv1111> s(opts());
    s.frames(4);
    const dil::test::Bitmap bm = s.grab();
    DIL_VERIFY2(bm.ok(), "the screen grabs");
    // The grid's Canvas is at x 100: its lines cross at (30, 30) of it.
    const int arm = grey(bm, 170, 30), crossed = grey(bm, 130, 30);
    DIL_EXPECT2(abs(arm - 128) < 8, "a line alone is " + std::to_string(arm) + "; want about 128");
    DIL_EXPECT2(abs(arm - crossed) < 6, "a line alone and where two cross: " + two(arm, crossed) + "; want the same");
}

DIL_TEST(Cv1111, a_mode_that_adds_up_adds_a_stroke_once)
{
    Screen<ui::Cv1111> s(opts());
    s.frames(4);
    const dil::test::Bitmap bm = s.grab();
    DIL_VERIFY2(bm.ok(), "the screen grabs");
    // #404040 added to black: 64, also where the line crosses itself (128).
    const int arm = grey(bm, 225, 50), crossed = grey(bm, 250, 50);
    DIL_EXPECT2(abs(arm - 64) < 6, "the line alone is " + std::to_string(arm) + "; want about 64");
    DIL_EXPECT2(abs(arm - crossed) < 6, "the line alone and where it crosses itself: " + two(arm, crossed) + "; want the same");
}

DIL_TEST(Cv1111, a_rounded_rect_is_left_on_its_left_side)
{
    Screen<ui::Cv1111> s(opts());
    s.frames(4);
    DIL_EXPECT2(s->startHit(), "(15, 48) is not in the triangle a lineTo after roundedRect() makes; the starts at (50, 50)");
    DIL_EXPECT2(!s->startMiss(), "(30, 25) is in it: the path was left on the top edge");
}

DIL_TEST(Cv1111, a_canvas_that_moves_keeps_its_stroke)
{
    using P = ui::Cv1111;
    Screen<P> s(opts());
    s.frames(4);
    {
        const dil::test::Bitmap bm = s.grab();
        DIL_VERIFY2(bm.ok(), "the screen grabs");
        // The canvas is at (210, 110): its line alone at (10, 30) of it, crossed at (30, 30).
        DIL_EXPECT2(abs(grey(bm, 220, 140) - 128) < 8 && abs(grey(bm, 240, 140) - 128) < 8,
                    "before the move: " + two(grey(bm, 220, 140), grey(bm, 240, 140)) + "; want about 128 at both");
    }
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_moveDown(c); });
    s.frames(4);
    const dil::test::Bitmap bm = s.grab();
    DIL_VERIFY2(bm.ok(), "the screen grabs");
    // 40 further down now.
    DIL_EXPECT2(abs(grey(bm, 220, 180) - 128) < 8 && abs(grey(bm, 240, 180) - 128) < 8,
                "after the move: " + two(grey(bm, 220, 180), grey(bm, 240, 180)) + "; want about 128 at both");
    DIL_EXPECT2(grey(bm, 220, 120) > 240, "where its top was: " + std::to_string(grey(bm, 220, 120)) + "; want white");
}
