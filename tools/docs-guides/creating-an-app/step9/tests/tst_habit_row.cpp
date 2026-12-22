// ui/habit_row.dil from C++: the same component the TestCase drives, through
// dil::test::Screen<T>, for a test that wants C++ state set up first.

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "habit_row.dil.h"

#include <string>

DIL_TEST(HabitRowScreen, check_box_says_check)
{
    dil::test::ScreenOptions opts;
    opts.width  = 360;
    opts.height = 120;
    dil::test::Screen<ui::HabitRow> s(opts);
    s->set_name("Walk");
    s.settle();                          // frames until nothing moves
    auto checks = s.spy("check");        // the component's own callback
    auto opens  = s.spy("open");
    s.tap("CheckBox");
    COMPARE(checks->count(), 1);
    COMPARE(opens->count(), 0);
}

DIL_TEST(HabitRowScreen, streak_line_follows_the_streak)
{
    dil::test::Screen<ui::HabitRow> s;
    s->set_name("Read");
    s.settle();
    COMPARE(s.find("Label:nth(1)").text(), std::string("No streak yet"));
    // A setter called between frames asks for no frame of its own, so settle()
    // alone would return at once: draw one, then let it settle.
    s->set_streak(12);
    s.frame();
    s.settle();
    COMPARE(s.find("Label:nth(1)").text(), std::string("12 day(s) in a row"));
}
