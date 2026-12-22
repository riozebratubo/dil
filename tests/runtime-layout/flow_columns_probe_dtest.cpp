// Review 2026-11-21d: Flow::implicit_size re-measured only at the width, but a
// TopToBottom Flow wraps at its height: its implicit width stayed one column
// however many it drew, and the Row it was in put the next item over the
// second column.
//
//   .\tests\runtime-layout\flow-columns-dtest.ps1
#include "flow-columns-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 200.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    return o;
}

std::string num(float v) { return std::to_string((int)(v + 0.5f)); }

} // namespace

DIL_TEST(FlowColumns, top_to_bottom_is_as_wide_as_its_columns)
{
    Screen<ui::FlowColumnsProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    // Six 20 px squares at 60 px high: two columns of three.
    DIL_EXPECT_COMPARE(num(s.find("#cols").rect().w), std::string("40"));
    DIL_EXPECT_COMPARE(num(s.find("#after").rect().x), std::string("40"));

    // Shorter: three columns of two.
    s->set_flowHeight(40);
    DIL_EXPECT2(s.settle(), "settles again");
    DIL_EXPECT_COMPARE(num(s.find("#after").rect().x), std::string("60"));

    // Tall enough for one column.
    s->set_flowHeight(200);
    DIL_EXPECT2(s.settle(), "settles again");
    DIL_EXPECT_COMPARE(num(s.find("#after").rect().x), std::string("20"));
}

// What the bug showed in: whatever reads the Flow's implicit size.
DIL_TEST(FlowColumns, implicit_width_counts_the_columns)
{
    Screen<ui::FlowColumnsProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(num((float)s->colsImplicit()), std::string("40"));
    // A RowLayout sizes it by its implicit width: four squares at 40 high
    // are two columns, and what follows comes after both.
    DIL_EXPECT_COMPARE(num(s.find("#laid").rect().w), std::string("40"));
    DIL_EXPECT_COMPARE(num(s.find("#laidAfter").rect().x), std::string("40"));
}

DIL_TEST(FlowColumns, left_to_right_still_wraps_on_width)
{
    Screen<ui::FlowColumnsProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    // Three 20 px squares at 50 px wide: two lines.
    DIL_EXPECT_COMPARE(num(s.find("#lines").rect().h), std::string("40"));
    DIL_EXPECT_COMPARE(num(s.find("#below").rect().y), std::string("140"));
}
