// A ListView's current row as the reference has it (listnav-1111-probe.dil): the
// last row under StrictlyEnforceRange, the header and footer coming into view
// with the first and last row, and stepping back from no row at all. Each
// expectation is what is expected in the comparison of 2026-11-11g; the
// comment beside a check is what DIL said before.
//
//   .\tests\runtime-models-views\listnav-1111-dtest.ps1
#include "listnav-1111-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    return o;
}

template <class T>
void to(Screen<T>& s, int row)
{
    s.call_with([&](T& p, const dil::Ctx& c) { p.fn_to(c, row); });
    s.advance(100);
}

} // namespace

DIL_TEST(ListNav1111, the_last_row_reaches_the_strict_range)
{
    using P = ui::ListNav1111Strict;
    Screen<P> s(opts());
    s.frames(4);

    // Eight rows of 40 with 10 between: the last starts at 350.
    to(s, 7);
    DIL_EXPECT_COMPARE(s->ci(), 7);
    int at = -1;
    s.call_with([&](P& p, const dil::Ctx& c) { at = p.fn_rowAtBegin(c); });
    DIL_EXPECT_COMPARE(at, 7);          // 6: the view stopped 40 short, row 7 stood at 40
    DIL_EXPECT_COMPARE(s->pos(), 350.0);   // 310

    to(s, 0);
    DIL_EXPECT_COMPARE(s->pos(), 0.0);
}

DIL_TEST(ListNav1111, the_first_and_last_row_bring_the_header_and_footer)
{
    using P = ui::ListNav1111Ends;
    Screen<P> s(opts());
    s.frames(4);

    // 40 + 40 * 55 + 25 = 2265 of content in 400: the end is at 1865.
    to(s, 39);
    DIL_EXPECT_COMPARE(s->pos(), 1865.0);   // 1840: the footer just out of sight
    DIL_EXPECT(s->atEnd());

    // A row in the middle goes no further than it must.
    to(s, 20);
    DIL_EXPECT_COMPARE(s->pos(), 40.0 + 20.0 * 55.0);

    // Up to the first row: the header shows.
    to(s, 1);
    to(s, 0);
    DIL_EXPECT_COMPARE(s->pos(), 0.0);      // 40: the header just out of sight
}

DIL_TEST(ListNav1111, stepping_back_from_no_row_picks_none)
{
    using P = ui::ListNav1111None;
    Screen<P> s(opts());
    s.frames(4);

    DIL_EXPECT_COMPARE(s->ci(), -1);
    s.key(dil::keys::Key_Up);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->ci(), -1);        // 0
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_back(c); });
    s.frames(2);
    DIL_EXPECT_COMPARE(s->ci(), -1);        // 0

    // Wrapping, back from none is the last row.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_roundBack(c); });
    s.frames(2);
    DIL_EXPECT_COMPARE(s->roundCi(), 4);

    // Down picks the first, and Up from the first stays there.
    s.key(dil::keys::Key_Down);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->ci(), 0);
    s.key(dil::keys::Key_Up);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->ci(), 0);
}

// Review 2026-11-13. 4266.67 (or thereabouts): the rows not measured yet
// counted 23.33 px each.
DIL_TEST(ListNav1111, a_view_taken_to_its_end_stands_on_a_whole_pixel)
{
    using P = ui::ListNav1113Far;
    Screen<P> s(opts());
    s.frames(4);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_end(c); });
    s.advance(200);
    const double at = s->pos();
    DIL_EXPECT(at > 1000.0);
    DIL_EXPECT_NEAR(at - (double)(long long)at, 0.0, 0.001);
}

// Review 2026-11-13. Back at row 40 (contentY 500 or so) a second later.
DIL_TEST(ListNav1111, a_view_put_somewhere_stays_there_while_the_current_row_is_far)
{
    using P = ui::ListNav1113Far;
    Screen<P> s(opts());
    s.frames(4);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickThenBegin(c, 40); });
    s.advance(2500);
    DIL_EXPECT_COMPARE(s->ci(), 40);
    DIL_EXPECT_NEAR(s->pos(), 0.0, 0.01);

    // contentY written after the row was made current stays (expected: 0)...
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickThenTop(c, 90); });
    s.advance(2500);
    DIL_EXPECT_NEAR(s->pos(), 0.0, 0.01);                   // ~1700: at row 90
    // ...and written before it, the view goes to the row.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_topThenPick(c, 60); });
    s.advance(2500);
    DIL_EXPECT(s->pos() > 500.0);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickThenBegin(c, 40); });
    s.advance(2500);

    // A finger that takes the list while it glides to the current row keeps it.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pick(c, 150); });
    s.frames(6);                                            // on its way
    s.press(0, 150.0f, 200.0f);
    s.move(0, 150.0f, 180.0f);
    s.move(0, 150.0f, 160.0f);
    s.frames(20);                                           // held still: no throw
    const double held = s->pos();
    s.release(0, 150.0f, 160.0f);
    s.advance(2500);
    DIL_EXPECT_NEAR(s->pos(), held, 1.0);                   // ~2600: gone on to row 150
}

// Review 2026-11-13. 80 throughout: the two columns as wide as the first rows.
DIL_TEST(ListNav1111, a_tables_columns_follow_the_rows_that_come_and_go)
{
    using P = ui::ListNav1113Table;
    Screen<P> s(opts());
    s.frames(4);
    DIL_EXPECT_NEAR(s->wide(), 80.0, 0.01);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_add(c, 90); });
    s.frames(4);
    DIL_EXPECT_NEAR(s->wide(), 180.0, 0.01);                // a wider row: both columns 90
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_drop(c); });
    s.frames(4);
    DIL_EXPECT_NEAR(s->wide(), 80.0, 0.01);                 // gone again
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_fresh(c, 25); });
    s.frames(4);
    DIL_EXPECT_NEAR(s->wide(), 50.0, 0.01);                 // other rows altogether
}
