// Fix0101e: the behaviour the eighth controls audit (2027-01-01) fixed -- a
// BottomSheet's first opening slides; CheckBox, RadioButton and ToolButton
// are a whole number of dp high; a control that moves by itself stops where
// it cannot be seen; a focused read-only field asks for no frames; a tint and
// an outline written alone are used; a finger going up from a Dial's middle
// scrolls the page around it.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-0101e -Dil fix-0101e-probe.dil -Cpp fix_0101e_probe_dtest.cpp
#include "fix-0101e-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cmath>

using dil::test::Screen;
using P = ui::Fix0101eProbe;
using S = Screen<P>;

namespace {
dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}
// Whether the screen comes to rest within two seconds of frames.
bool rests(S& s)
{
    s.frame();
    for (int i = 0; i < 120; ++i)
    {
        if (s.at_rest(dil::take_frame_wants()))
            return true;
        s.frame();
    }
    return false;
}
bool whole(double v) { return std::fabs(v - std::floor(v + 0.5)) < 0.01; }
} // namespace

DIL_TEST(Fix0101e, a_sheets_first_opening_slides)
{
    S s(opts());
    s.frames(3);
    for (int round = 0; round < 2; ++round)
    {
        s->set_cmd(1);
        s.frames(5);
        const double part = s->sheetH();
        s.frames(40);
        const double full = s->sheetH();
        VERIFY(full > 100.0);
        // A few frames in it is on its way, not there: the first opening
        // used to be at its whole height by the second frame.
        VERIFY2(part > 1.0 && part < full - 20.0, round ? "the second opening" : "the first opening");
        s->set_cmd(2);
        s.frames(40);
        VERIFY(s->sheetH() < 1.0);
    }
}

DIL_TEST(Fix0101e, whole_heights_and_one_label_start)
{
    S s(opts());
    s.frames(3);
    VERIFY(whole(s->checkH()));
    VERIFY(whole(s->radioH()));
    VERIFY(whole(s->toolH()));
    COMPARE((double)s->checkH(), (double)s->radioH());
    // The two labels start at the same place, whatever the ring's size.
    VERIFY(std::fabs((double)s->checkLabel() - (double)s->radioLabel()) < 0.01);
}

DIL_TEST(Fix0101e, out_of_sight_is_at_rest)
{
    {
        S s(opts());
        s.frames(3);
        s->set_farBusy(true);
        s->set_barBusy(true);
        VERIFY2(rests(s), "a BusyIndicator and a ProgressBar scrolled out of a list");
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_farTo(c, 780.0f); });
        VERIFY2(!rests(s), "scrolled into sight they move");
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_farTo(c, 0.0f); });
        VERIFY2(rests(s), "and out again they stop");
    }
    {
        S s(opts());
        s.frames(3);
        s->set_pageBusy(true);
        VERIFY2(rests(s), "a BusyIndicator on a SwipeView's other page");
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_pageTo(c, 1); });
        VERIFY2(!rests(s), "its page turned to");
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_pageTo(c, 0); });
        VERIFY2(rests(s), "and away again");
    }
    {
        S s(opts());
        s.frames(3);
        s->set_clearBusy(true);
        VERIFY2(rests(s), "a BusyIndicator in a box of opacity 0");
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_clearTo(c, 0.5f); });
        VERIFY2(!rests(s), "the box half shown");
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_clearTo(c, 0.0f); });
        VERIFY2(rests(s), "and clear again");
    }
}

DIL_TEST(Fix0101e, a_read_only_field_with_the_focus_is_at_rest)
{
    S s(opts());
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusReadOnly(c); });
    VERIFY(rests(s));
}

DIL_TEST(Fix0101e, a_tint_and_an_outline_written_alone)
{
    S s(opts());
    s.frames(3);
    VERIFY(s->tinted());
    VERIFY(!s->plainTinted());
    COMPARE((double)s->rimWidth(), 1.0);
    COMPARE((double)s->plainRim(), 0.0);
}

DIL_TEST(Fix0101e, a_finger_up_from_a_dials_middle_scrolls_the_page)
{
    S s(opts());
    s.frames(3);
    // The dial's middle: the page at (20, 300), the dial at (50, 100) in it, 200 square.
    const float x = 20.0f + 50.0f + 100.0f, y = 300.0f + 100.0f + 100.0f;
    s.press(1, x, y);
    for (int i = 1; i <= 12; ++i)
    {
        s.idle(20);
        s.move(1, x, y - 10.0f * (float)i);
    }
    s.idle(200);
    s.release(1, x, y - 120.0f);
    s.frames(30);
    VERIFY(s->pageY() > 60.0);
    COMPARE((double)s->dialValue(), 50.0);

    // Sideways from the middle it is the dial's, and the page stays.
    S t(opts());
    t.frames(3);
    t.press(1, x, y);
    for (int i = 1; i <= 6; ++i)
    {
        t.idle(20);
        t.move(1, x + 10.0f * (float)i, y);
    }
    t.idle(200);
    t.release(1, x + 60.0f, y);
    t.frames(30);
    COMPARE((double)t->pageY(), 0.0);
    VERIFY(t->dialValue() != 50.0);
}
