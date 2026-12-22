// A sheet in an overlay that starts hidden (samples/calculator's settings,
// 2026-12-13): once the overlay is shown, the sheet's width, height and y all
// follow the overlay's size. The height stayed 0 before: one geometry watch for
// all three readers, noted by whichever ran first (dil_emit.cpp
// geo_seen_marks). rdil: tests/runtime-models-views/sheet_shown.rs.
//
//   .\tests\runtime-models-views\sheet-shown-dtest.ps1
#include "sheet-shown-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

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

} // namespace

DIL_TEST(SheetShown, every_reader_follows_the_shown_overlay)
{
    Screen<ui::SheetShownNow> s(opts());
    s.settle();
    s->set_pos(1.0);
    s.settle();
    DIL_EXPECT_COMPARE(s->sheetW(), 360.0);
    DIL_EXPECT_COMPARE(s->sheetH(), 176.0);   // 2 x 60 + 56; was 0
    DIL_EXPECT_COMPARE(s->sheetBottom(), s->rootH());   // y was the bottom
}

DIL_TEST(SheetShown, a_sheet_sliding_in_on_a_spring)
{
    Screen<ui::SheetShownSpring> s(opts());
    s.settle();
    s->set_pos(1.0);
    s.settle();
    DIL_EXPECT_COMPARE(s->sheetH(), 176.0);
    DIL_EXPECT_COMPARE(s->sheetBottom(), s->rootH());
}
