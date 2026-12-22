// Controls review PASS 8 (2026-10-07): the pass-8 fixes, each check stating
// the expected behaviour. See controls-1007c-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1007c -Dil controls-1007c-probe.dil -Cpp controls_1007c_dtest.cpp
#include "controls-1007c-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1007c;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

} // namespace

// the number model: Tumbler { model: 24 } is 24 rows, "0" to "23".
DIL_TEST(ControlsPass8, tumbler_number_model)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->tnumCount(), 24);
    EXPECT2(s->tnumText() == "0", "the first row is \"0\"; got \"" + s->tnumText() + "\"");
    EXPECT2(s.find("text:'23'").valid(), "a row shows \"23\"");
}

// the Tumbler walks currentIndex with its values: emptied it has none (-1),
// values coming to an empty tumbler start it at the first (0).
DIL_TEST(ControlsPass8, tumbler_index_walks_with_the_model)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_twTo4);
    EXPECT2(s.settle(), "the index settles");
    EXPECT_COMPARE((int)s->twIdx(), 4);

    s.call(&Probe::fn_twEmpty);
    EXPECT2(s.settle(), "the emptied tumbler settles");
    EXPECT2((int)s->twIdx() == -1,
            "an emptied tumbler has no current row (expected: -1); got " + std::to_string((int)s->twIdx()));

    s.call(&Probe::fn_twRefill);
    EXPECT2(s.settle(), "the refilled tumbler settles");
    EXPECT2((int)s->twIdx() == 0,
            "values coming to an empty tumbler start it at 0; got " + std::to_string((int)s->twIdx()));
}

// AbstractButton::click() does nothing while the control is disabled:
// no clicked, no toggle.
DIL_TEST(ControlsPass8, disabled_click_is_a_noop)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_dbClick);
    s.call(&Probe::fn_dcbClick);
    EXPECT2(s.settle(), "the calls settle");
    EXPECT_COMPARE((int)s->dbClicks(), 0);
    EXPECT2(!s->dcbOn(), "the disabled box stays unchecked");
}

// AbstractButton says released() as the press is let go, on a CheckBox
// and a Switch as on a Button; a quick second tap says doubleClicked().
DIL_TEST(ControlsPass8, released_and_double_clicked)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect rc = s.find("#rc").rect();
    s.tap(rc.x + rc.w * 0.5f, rc.y + rc.h * 0.5f);
    s.frames(3);
    EXPECT_COMPARE((int)s->relN(), 1);

    const dil::Rect sw = s.find("#swr").rect();
    s.tap(sw.x + sw.w * 0.5f, sw.y + sw.h * 0.5f);
    s.frames(3);
    EXPECT_COMPARE((int)s->swRel(), 1);

    // Two quick taps: the second one is the double click.
    s.tap(rc.x + rc.w * 0.5f, rc.y + rc.h * 0.5f);
    s.frames(2);
    s.tap(rc.x + rc.w * 0.5f, rc.y + rc.h * 0.5f);
    s.frames(3);
    EXPECT2((int)s->dblN() >= 1,
            "two quick taps said doubleClicked; got " + std::to_string((int)s->dblN()));
}

// DelayButton is an AbstractButton: with pressAndHold connected, a held
// press says it -- and is then no click, so nothing toggles (wasHeld). The
// delay transition runs underneath either way: activated still fires at 1.
DIL_TEST(ControlsPass8, delay_button_press_and_hold)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#dhb").rect();
    s.press(0, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.frames(90);   // past the 200 ms delay and the 400 ms hold
    s.release(0, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.frames(5);
    EXPECT_COMPARE((int)s->dhbHolds(), 1);
    EXPECT_COMPARE((int)s->dhbActs(), 1);
    EXPECT_COMPARE((int)s->dhbClicks(), 0);
    EXPECT2(!s->dhbOn(), "the held press did not check it (the wasHeld)");
}

// SpinBox up.pressed: whether the + indicator has the finger.
DIL_TEST(ControlsPass8, spin_box_up_pressed)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(!s->sbUpP(), "up is not pressed at rest");
    const dil::Rect r = s.find("#sb").rect();
    s.press(0, r.x + r.w - 8.0f, r.y + r.h * 0.5f);
    s.frames(3);
    EXPECT2(s->sbUpP(), "up.pressed while the finger is on the + button");
    s.release(0, r.x + r.w - 8.0f, r.y + r.h * 0.5f);
    s.frames(3);
    EXPECT2(!s->sbUpP(), "up is not pressed after the release");
}

// ItemDelegate is an AbstractButton: autoExclusive keeps one of the
// pair checked, and the checked one stays on (nextCheckState).
DIL_TEST(ControlsPass8, item_delegate_auto_exclusive)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(s->idaOn() && !s->idbOn(), "A starts checked");
    const dil::Rect b = s.find("#idb").rect();
    s.tap(b.x + b.w * 0.5f, b.y + b.h * 0.5f);
    EXPECT2(s.settle(), "the tap settles");
    EXPECT2(s->idbOn(), "B is checked after its tap");
    EXPECT2(!s->idaOn(), "A came off: one of the set at a time");
    s.tap(b.x + b.w * 0.5f, b.y + b.h * 0.5f);
    EXPECT2(s.settle(), "the second tap settles");
    EXPECT2(s->idbOn(), "the checked one of an exclusive set stays on");
}

// it gives a RangeSlider the same implicit length as a Slider (200): left to
// itself it is that long, not as wide as whatever holds it.
DIL_TEST(ControlsPass8, range_slider_implicit_width)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(fabs(s->rsiW() - s->sliderLen()) < 0.5,
            "a bare RangeSlider is Theme.sliderLength (" + std::to_string(s->sliderLen()) +
                ") wide; got " + std::to_string(s->rsiW()));
}

// ToolTip.show("") says nothing; DIL's own show(), with no words at
// all, keeps the ones it has.
DIL_TEST(ControlsPass8, tool_tip_show_empty_clears)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_ttShow);
    s.frames(3);
    EXPECT2(s->ttText() == "words", "show(\"words\") says them; got \"" + s->ttText() + "\"");
    s.call(&Probe::fn_ttBare);
    s.frames(3);
    EXPECT2(s->ttText() == "words", "show() keeps the words it has; got \"" + s->ttText() + "\"");
    s.call(&Probe::fn_ttClear);
    s.frames(3);
    EXPECT2(s->ttText() == "", "show(\"\") says nothing; got \"" + s->ttText() + "\"");
}
