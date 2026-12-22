// Controls review PASS 13 (2026-10-08): findings probed. Each check states
// the expected behaviour; a failure is a finding, not a regression.
// See controls-1008-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1008 -Dil controls-1008-probe.dil -Cpp controls_1008_dtest.cpp
#include "controls-1008-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1008;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

std::string num(float v) { return std::to_string(v); }

} // namespace

// it counts a double click as ONE clicked and ONE doubleClicked: the second
// release is the double, never another click. With a mouse, wasDoubleClick
// suppresses trigger() on the second release (qquickabstractbutton.cpp:194);
// with touch, trigger(touchDoubleClick) says doubleClicked INSTEAD of
// clicked (trigger(), :423). Either way an onClicked beside an
// onDoubleClicked runs once per double tap.
DIL_TEST(ControlsPass13, double_tap_with_listener_clicks_once)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#db").rect();
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;

    s.tap(cx, cy);
    s.frames(2);
    s.tap(cx, cy);   // within the double-click window of the first
    s.frames(3);

    EXPECT_COMPARE((int)s->dbDoubles(), 1);
    EXPECT_COMPARE((int)s->dbClicks(), 1);
}

// ...and with nobody listening for doubleClicked, two quick taps are two
// ordinary clicks (the isDoubleClickConnected gates both device paths).
DIL_TEST(ControlsPass13, double_tap_without_listener_is_two_clicks)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#pb").rect();
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;

    s.tap(cx, cy);
    s.frames(2);
    s.tap(cx, cy);
    s.frames(3);

    EXPECT_COMPARE((int)s->pbClicks(), 2);
}

// The same rule on a delegate row: double-tapping a file row whose clicked
// selects and whose doubleClicked opens must not select twice.
DIL_TEST(ControlsPass13, delegate_double_tap_clicks_once)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#dr").rect();
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;

    s.tap(cx, cy);
    s.frames(2);
    s.tap(cx, cy);
    s.frames(3);

    EXPECT_COMPARE((int)s->drDoubles(), 1);
    EXPECT_COMPARE((int)s->drClicks(), 1);
}

// the fine print on a checkable: nextCheckState is NOT gated on the double
// (qquickabstractbutton.cpp:189), so the box turns over on BOTH releases --
// back where it began -- while clicked is still said once.
DIL_TEST(ControlsPass13, checkable_double_tap_toggles_twice_clicks_once)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#cb").rect();
    const float cx = r.x + 20.0f;   // on the box's end of the row
    const float cy = r.y + r.h * 0.5f;

    s.tap(cx, cy);
    s.frames(2);
    s.tap(cx, cy);
    s.frames(3);

    EXPECT_COMPARE((int)s->cbDoubles(), 1);
    EXPECT_COMPARE((int)s->cbClicks(), 1);
    EXPECT_COMPARE((int)s->cbToggles(), 2);
    EXPECT2(!s->cbOn(), "the double tap left the box as it was");
}

// the keySearch: a typed letter makes current the next row whose text
// starts with it, from the row after the current one, wrapping -- and says
// activated each time (setCurrentItemAtIndex(index, Activate)).
DIL_TEST(ControlsPass13, combo_typed_letter_walks_to_the_match)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_focusKs);
    s.frames(3);

    s.key('T', 0, "t");   // from "one": the next t-row is "two"
    s.frames(3);
    EXPECT_COMPARE((int)s->ksIndex(), 1);
    EXPECT_COMPARE((int)s->ksActs(), 1);

    s.key('T', 0, "t");   // on round: "three"
    s.frames(3);
    EXPECT_COMPARE((int)s->ksIndex(), 2);

    s.key('O', 0, "o");   // wraps past "four" back to "one"
    s.frames(3);
    EXPECT_COMPARE((int)s->ksIndex(), 0);
    EXPECT_COMPARE((int)s->ksActs(), 3);
}

// the Slider keyPressEvent holds the slider pressed while an arrow key is
// down (setPressed(true); the release lets it go), so the Material handle
// shows while key-stepping.
DIL_TEST(ControlsPass13, slider_shows_pressed_while_a_key_steps_it)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_focusSl);
    s.frames(3);
    EXPECT2(!s->slPressed(), "at rest it is not pressed");

    s.key_down(dil::keys::Key_Right);
    s.frames(3);
    EXPECT2(s->slPressed(), "held Right shows pressed");
    EXPECT2(s->slValue() > 0.55, "and stepped: " + num((float)s->slValue()));

    s.key_up(dil::keys::Key_Right);
    s.frames(3);
    EXPECT2(!s->slPressed(), "the release lets it go");
}

// RangeSlider orientation: stood up, the start is the bottom end. A
// press near the bottom belongs to the first handle and takes it there; one
// near the top takes the second.
DIL_TEST(ControlsPass13, vertical_range_slider_takes_a_press)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#vr").rect();
    const float cx = r.x + r.w * 0.5f;

    s.tap(cx, r.y + r.h - 1.0f);   // the bottom: the first handle's end
    s.frames(3);
    EXPECT2(s->vrFirst() < 0.05, "the first handle went to the bottom: " + num((float)s->vrFirst()));

    s.tap(cx, r.y + 1.0f);         // the top: the second handle's end
    s.frames(3);
    EXPECT2(s->vrSecond() > 0.95, "the second handle went to the top: " + num((float)s->vrSecond()));
}

// the Menu: the arrows give the current item active focus, so Space clicks
// it like any button -- the highlighted row triggers and the menu closes.
DIL_TEST(ControlsPass13, menu_space_triggers_the_highlighted_row)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_menuOpen);
    EXPECT2(s.settle(), "the open settles");
    EXPECT2(s->mnUp(), "the menu is up");

    s.key(dil::keys::Key_Down);   // highlight the first row
    s.frames(3);
    s.key_down(dil::keys::Key_Space);
    s.frames(2);
    s.key_up(dil::keys::Key_Space);
    s.frames(3);

    EXPECT_COMPARE((int)s->mnHits(), 1);
    EXPECT2(!s->mnUp(), "picking the row closed the menu");
}
