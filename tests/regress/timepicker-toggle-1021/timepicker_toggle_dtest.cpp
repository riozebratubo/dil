// TimePicker dial <-> keyboard toggle (2026-10-21, an app's alarm editor): after
// dial -> keyboard -> dial, the dial was drawn under the days row. See
// timepicker-toggle.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir timepicker-toggle-1021 -Dil timepicker-toggle.dil -Cpp timepicker_toggle_dtest.cpp
#include "timepicker-toggle.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <string>

using dil::test::Screen;
using Probe = ui::TimePickerToggle;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp
    o.dt     = 1.0f / 60.0f;
    return o;
}

std::string num(double v) { return std::to_string(v); }

std::string box(const dil::Rect& r)
{
    return num(r.x) + "," + num(r.y) + " " + num(r.w) + "x" + num(r.h);
}

void dump(Screen<Probe>& s, const char* when)
{
    printf("  %-10s picker %s  toggle %s  days %s  after %s\n", when,
           box(s.find("#picker").rect()).c_str(), box(s.find("#toggle").rect()).c_str(),
           box(s.find("#days").rect()).c_str(), box(s.find("#after").rect()).c_str());
    // Inside: the picker's body Column and its children (header row, then the
    // dial Item or the keyboard Row).
    auto all = s.find_all("#picker > Column");
    for (auto& f : all)
        printf("             body %s\n", box(f.rect()).c_str());
    auto kids = s.find_all("#picker > Column > *");
    for (auto& f : kids)
        printf("               child %s\n", box(f.rect()).c_str());
}

// What follows the picker starts below its bottom, every time.
void check_order(Screen<Probe>& s, const std::string& when)
{
    const dil::Rect p = s.find("#picker").rect();
    const dil::Rect t = s.find("#toggle").rect();
    const dil::Rect d = s.find("#days").rect();
    EXPECT2(t.y >= p.y + p.h - 0.5f,
            when + ": the toggle row at y " + num(t.y) + " starts above the picker's bottom "
            + num(p.y + p.h) + " (picker " + box(p) + ")");
    EXPECT2(d.y >= t.y + t.h - 0.5f,
            when + ": the days row at y " + num(d.y) + " starts above the toggle's bottom "
            + num(t.y + t.h));
}

} // namespace

DIL_TEST(TimePickerToggle, dial_keyboard_dial_moves_what_follows)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dump(s, "dial");
    check_order(s, "dial");
    const float dialH = s.find("#picker").rect().h;

    s.tap("#toggle");
    EXPECT2(s.settle(), "settles after the first toggle");
    dump(s, "keyboard");
    check_order(s, "keyboard");
    EXPECT2(s.find("#picker").rect().h < dialH,
            "the keyboard picker is shorter than the dial one (" + num(s.find("#picker").rect().h)
            + " vs " + num(dialH) + ")");

    s.tap("#toggle");
    EXPECT2(s.settle(), "settles after the second toggle");
    dump(s, "dial again");
    check_order(s, "dial again");
    EXPECT2(s.find("#picker").rect().h > dialH - 0.5f,
            "back on the dial, the picker is as tall as at first (" + num(s.find("#picker").rect().h)
            + " vs " + num(dialH) + ")");

    // And a third and fourth time, as a person flips back and forth.
    s.tap("#toggle");
    EXPECT2(s.settle(), "settles after the third toggle");
    s.tap("#toggle");
    EXPECT2(s.settle(), "settles after the fourth toggle");
    dump(s, "dial x2");
    check_order(s, "dial x2");
}

// The tapped flips with incremental layout off: a whole-tree pass every frame.
// Right here and wrong above says a missing mark; wrong here too, a measure.
DIL_TEST(TimePickerToggle, tapped_flips_full_layout)
{
    dil::set_incremental_layout(false);
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const float dialH = s.find("#picker").rect().h;
    s.tap("#toggle");
    EXPECT2(s.settle(), "settles after the first toggle");
    s.tap("#toggle");
    EXPECT2(s.settle(), "settles after the second toggle");
    dump(s, "full dial");
    check_order(s, "full: dial again");
    EXPECT2(s.find("#picker").rect().h > dialH - 0.5f,
            "full layout: back on the dial, the picker is as tall as at first ("
            + num(s.find("#picker").rect().h) + " vs " + num(dialH) + ")");
    dil::set_incremental_layout(true);
}

// The same flips written from outside (no tap), as an app's own button does
// through a binding.
DIL_TEST(TimePickerToggle, dial_keyboard_dial_written)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s->set_im("keyboard");
    EXPECT2(s.settle(), "settles on keyboard");
    check_order(s, "written keyboard");
    s->set_im("dial");
    EXPECT2(s.settle(), "settles on dial");
    dump(s, "written dial");
    check_order(s, "written dial");
}
