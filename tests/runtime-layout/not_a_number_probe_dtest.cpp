// Numbers that are not numbers (not-a-number-probe.dil): what a NaN, an
// infinity or INT_MAX written to a property for a frame may not do -- throw,
// hang, or leave the screen wrong once the value is sane again (review
// 2026-11-14). Each test failed before its fix.
//
//   .\tests\runtime-layout\not-a-number-dtest.ps1
#include "not-a-number-probe.dil.h"

#include "dil/render/dil_draw.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cmath>
#include <limits>
#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    return o;
}

const double kNan = std::numeric_limits<double>::quiet_NaN();
const double kInf = std::numeric_limits<double>::infinity();

// Vertices of the frame just drawn that are not numbers.
int not_numbers()
{
    int bad = 0;
    for (const dil::DrawVert& v : dil::draw_list().vertices())
        if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y))
            ++bad;
    return bad;
}

} // namespace

DIL_TEST(NotANumber, a_place_that_was_nan_does_not_lose_the_children)
{
    using P = ui::NanPlace;
    const double bad[] = { kNan, kInf, -kInf };
    for (double v : bad)
    {
        Screen<P> s(opts());
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_holderY(c, v); });
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_holderX(c, v); });
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_holderY(c, 30.0); p.fn_holderX(c, 20.0); });
        s.frames(3);
        const dil::Rect in = s.find("#inner").rect();
        const dil::Rect dp = s.find("#deep").rect();
        DIL_EXPECT_COMPARE(in.x, 32.5f);     // NaN: gone with the holder, and not back with it
        DIL_EXPECT_COMPARE(in.y, 37.25f);
        DIL_EXPECT_COMPARE(dp.x, 35.5f);
        DIL_EXPECT_COMPARE(dp.y, 41.25f);

        // In a Row, where the Row gives the x and the item its own y.
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_cellY(c, v); p.fn_cellW(c, v); });
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_cellY(c, 0.0); p.fn_cellW(c, 40.0); });
        s.frames(3);
        const dil::Rect dot = s.find("#dot").rect();
        DIL_EXPECT_COMPARE(dot.x, 35.0f);
        DIL_EXPECT_COMPARE(dot.y, 205.0f);
    }
}

DIL_TEST(NotANumber, an_item_moved_far_and_back_keeps_its_children_in_place)
{
    using P = ui::NanPlace;
    const double far[] = { 1e9, -1e9, 16777217.0, 2147483647.0, 1e30, -1e30 };
    for (double v : far)
    {
        Screen<P> s(opts());
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_holderX(c, v); p.fn_holderY(c, v); });
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_holderX(c, 20.0); p.fn_holderY(c, 30.0); });
        s.frames(3);
        const dil::Rect in = s.find("#inner").rect();
        const dil::Rect dp = s.find("#deep").rect();
        DIL_EXPECT_COMPARE(in.x, 32.5f);     // 1e9: 20, the 12.5 lost to the float's step out there
        DIL_EXPECT_COMPARE(in.y, 37.25f);
        DIL_EXPECT_COMPARE(dp.x, 35.5f);
        DIL_EXPECT_COMPARE(dp.y, 41.25f);
    }
}

DIL_TEST(NotANumber, a_list_whose_margin_was_nan_shows_its_rows_again)
{
    using P = ui::NanList;
    const double bad[] = { kNan, kInf, -kInf };
    for (double v : bad)
    {
        Screen<P> s(opts());
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_margin(c, v); });
        s.frames(5);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_margin(c, 0.0); });
        s.frames(20);
        DIL_EXPECT(std::isfinite(s->at()));  // NaN, and so every row's place
        DIL_EXPECT_COMPARE(not_numbers(), 0);
        // The rows are on the screen: the view's own box holds their two colours.
        const dil::test::Bitmap b = s.grab();
        const uint8_t* px = &b.rgba[(size_t)(10 * b.w + 10) * 4];
        DIL_EXPECT(px[0] == 0xdd || px[1] == 0xdd);
    }
}

DIL_TEST(NotANumber, a_path_point_that_is_not_a_number_is_left_out)
{
    using P = ui::NanShape;
    const double bad[] = { kInf, -kInf, kNan };
    for (double v : bad)
    {
        Screen<P> s(opts());
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_lineX(c, v); });   // +-inf: "vector too long", thrown
        s.frames(3);
        DIL_EXPECT_COMPARE(not_numbers(), 0);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_quadC(c, v); });
        s.frames(3);
        DIL_EXPECT_COMPARE(not_numbers(), 0);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_lineX(c, 90.0); p.fn_quadC(c, 90.0); });
        s.frames(3);
        // Whole again: the fill's colour inside the shape.
        const dil::test::Bitmap b = s.grab();
        const uint8_t* px = &b.rgba[(size_t)(40 * b.w + 50) * 4];
        DIL_EXPECT_COMPARE((int)px[0], 0xff);
        DIL_EXPECT_COMPARE((int)px[1], 0xcc);
    }
}

DIL_TEST(NotANumber, a_scale_or_rotation_that_is_not_a_number_draws_nothing)
{
    using P = ui::NanShape;
    const double bad[] = { kNan, kInf, -kInf };
    for (double v : bad)
    {
        Screen<P> s(opts());
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_scaleTo(c, v); });
        s.frames(3);
        DIL_EXPECT_COMPARE(not_numbers(), 0);   // every vertex under the item
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_scaleTo(c, 1.0); p.fn_turnTo(c, v); });
        s.frames(3);
        DIL_EXPECT_COMPARE(not_numbers(), 0);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_turnTo(c, 0.0); });
        s.frames(3);
        const dil::test::Bitmap b = s.grab();
        const uint8_t* px = &b.rgba[(size_t)(50 * b.w + 200) * 4];
        DIL_EXPECT_COMPARE((int)px[0], 0xcc);   // drawn again
        DIL_EXPECT_COMPARE((int)px[1], 0x00);
    }
}

DIL_TEST(NotANumber, more_columns_than_an_array_holds_is_one_row)
{
    using P = ui::NanColumns;
    Screen<P> s(opts());
    s.frames(3);
    const int most = std::numeric_limits<int>::max();
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_layoutColumns(c, most); });   // bad_alloc, or minutes
    s.frames(3);
    DIL_EXPECT_COMPARE(s.find("#g0").rect().y, s.find("#g2").rect().y);
    DIL_EXPECT(s.find("#g2").rect().x > s.find("#g1").rect().x);

    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_gridColumns(c, most); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s.find("#r2").rect().y, 80.0f);
    DIL_EXPECT_COMPARE(s.find("#r2").rect().x, 70.0f);

    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_masonryColumns(c, most); });   // never came back
    s.frames(3);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_masonryColumns(c, 3); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s->shown(), 12);
}

DIL_TEST(NotANumber, what_draws_with_a_number_that_is_not_one_is_left_out)
{
    using P = ui::NanDrawn;
    const double bad[] = { kNan, kInf, -kInf };
    for (double v : bad)
    {
        Screen<P> s(opts());
        s.frames(3);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_radiusTo(c, v); });
        s.frames(3);
        DIL_EXPECT_COMPARE(not_numbers(), 0);   // NaN: the rounded corners' vertices
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_spacingTo(c, v); });
        s.frames(3);
        DIL_EXPECT_COMPARE(not_numbers(), 0);   // every glyph after the first
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_lineTo(c, v); });
        s.frames(3);
        DIL_EXPECT_COMPARE(not_numbers(), 0);   // the gradient's coordinates
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_radiusTo(c, 6.0); p.fn_spacingTo(c, 0.0); p.fn_lineTo(c, 0.0); });
        s.frames(3);
        // Drawn again: the rectangle's fill, and the gradient's red end.
        const dil::test::Bitmap b = s.grab();
        const uint8_t* px = &b.rgba[(size_t)(35 * b.w + 50) * 4];
        DIL_EXPECT_COMPARE((int)px[0], 0xcc);
        DIL_EXPECT_COMPARE((int)px[1], 0x88);
        const uint8_t* g = &b.rgba[(size_t)(150 * b.w + 12) * 4];
        DIL_EXPECT((int)g[0] > 200 && (int)g[2] < 60);
    }
}

DIL_TEST(NotANumber, a_page_indicator_makes_no_more_dots_than_it_shows)
{
    using P = ui::NanPages;
    Screen<P> s(opts());
    s.frames(3);
    const float five = (float)s->wide();
    DIL_EXPECT_COMPARE(s->first(), 0);

    // A million pages: nine dots, the current page in the middle of them.
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_pages(c, 1000000); p.fn_page(c, 500000); });   // a million elements
    s.frames(3);
    DIL_EXPECT_COMPARE(s->first(), 499996);
    DIL_EXPECT((float)s->wide() < five * 2.0f);
    DIL_EXPECT((float)s->wide() > five);

    // A press on the first dot is the page it stands for.
    const float y = (float)s.find("#pi").rect().h * 0.5f;
    s.press(0, 9.0f, y, dil::PointerDevice::Mouse);
    s.frames(2);
    s.release(0, 9.0f, y, dil::PointerDevice::Mouse);
    s.frames(3);
    DIL_EXPECT_COMPARE(s->log(), std::string("499996 "));
    DIL_EXPECT_COMPARE(s->current(), 499996);

    // At either end the run stops at the end.
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_page(c, 999999); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s->first(), 999991);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_page(c, 0); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s->first(), 0);

    // Fewer pages than dots: one each, as before.
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_pages(c, 5); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s->first(), 0);
    DIL_EXPECT_COMPARE((float)s->wide(), five);
}
