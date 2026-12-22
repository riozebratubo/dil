// A PathView against the reference (pathview-1112-probe.dil). Each expectation
// is what is expected in the comparison of 2026-11-12c.
//
//   .\tests\runtime-models-views\pathview-1112-dtest.ps1
#include "pathview-1112-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 100.0f;
    o.scale  = 1.0f;
    return o;
}

template <class P>
int at(Screen<P>& s, int x)
{
    int r = -2;
    s.call_with([&](P& p, const dil::Ctx& c) { r = p.fn_at(c, x); });
    return r;
}

} // namespace

// The view did not move at all: ApplyRange was NoHighlightRange with a name.
DIL_TEST(PathView1112, apply_range_brings_the_current_row_into_the_range)
{
    using P = ui::PathView1112Apply;
    Screen<P> s(opts());
    s.settle();
    s.advance(100);
    DIL_EXPECT_COMPARE(at(s, 200), 0);                       // row 0 rests at the range, half way
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_next(c); });
    s.advance(400);
    DIL_EXPECT_COMPARE(s->current(), 1);
    DIL_EXPECT_NEAR(s->offset(), 7.0, 0.01);
    DIL_EXPECT_COMPARE(at(s, 200), 1);
    // Back, the long way round or not, it rests at the range's start again.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pick(c, 6); });
    s.advance(400);
    DIL_EXPECT_COMPARE(s->current(), 6);
    DIL_EXPECT_COMPARE(at(s, 200), 6);
}

// Ten rows and four of them on the path: the current row is brought onto it.
DIL_TEST(PathView1112, the_current_row_is_brought_onto_the_path)
{
    using P = ui::PathView1112Few;
    Screen<P> s(opts());
    s.settle();
    s.advance(100);
    DIL_EXPECT_COMPARE(at(s, 105), 1);                       // rows 0..3 at 0, 100, 200, 300
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pick(c, 2); });
    s.advance(100);
    DIL_EXPECT_NEAR(s->offset(), 0.0, 0.01);                 // on the path already: nothing moves
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pick(c, 7); });
    s.advance(100);
    DIL_EXPECT_COMPARE(s->current(), 7);
    DIL_EXPECT_NEAR(s->offset(), 7.0, 0.01);                 // 0: row 7 had no copy at all
    DIL_EXPECT_COMPARE(at(s, 305), 6);                       // forward: at the path's end, 6 before it
}

DIL_TEST(PathView1112, snap_position_is_the_range_start)
{
    using P = ui::PathView1112Position;
    Screen<P> s(opts());
    s.settle();
    s.advance(100);
    // The row at the range's start, where the current row rests (it was
    // Beginning: the path's start, three rows away).
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_snap(c, 2); });
    s.advance(100);
    DIL_EXPECT_NEAR(s->offset(), 4.0, 0.01);
    DIL_EXPECT_COMPARE(s->current(), 2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_begin(c, 2); });
    s.advance(100);
    DIL_EXPECT_NEAR(s->offset(), 1.0, 0.01);                 // 6 - 2 - floor(6 * 0.5)
    // Every row is on the path: Contain has nothing to bring onto it.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_put(c, 0.5); });
    s.advance(100);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_contain(c, 0); });
    s.advance(100);
    DIL_EXPECT_NEAR(s->offset(), 0.5, 0.01);                 // 0: moved to an end of the range
    // With fewer on the path than there are, a row that shows is still left
    // alone, and one that does not is moved to the nearer end.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_fewer(c); });
    s.advance(100);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_put(c, 0.5); p.fn_contain(c, 0); });
    s.advance(100);
    DIL_EXPECT_NEAR(s->offset(), 0.5, 0.01);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_put(c, 2.0); p.fn_contain(c, 0); });
    s.advance(100);
    DIL_EXPECT_NEAR(s->offset(), 1.0, 0.01);                 // the last place shown
}
