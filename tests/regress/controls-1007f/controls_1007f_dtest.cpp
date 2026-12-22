// Controls review PASS 11 (2026-10-07): findings probed. Each check states
// the expected behaviour; a failure is a finding, not a regression.
// See controls-1007f-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1007f -Dil controls-1007f-probe.dil -Cpp controls_1007f_dtest.cpp
//   .\tests\regress\dtest-run.ps1 -Dir controls-1007f -Dil controls-1007f-probe.dil -Cpp controls_1007f_dtest.cpp -Style material2
#include "controls-1007f-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdlib.h>

#include <algorithm>
#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1007f;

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

// How far apart two bitmaps' RGB are at one pixel (the biggest channel).
int px_diff(const dil::test::Bitmap& a, const dil::test::Bitmap& b, int x, int y)
{
    const uint8_t* pa = &a.rgba[((size_t)y * a.w + x) * 4];
    const uint8_t* pb = &b.rgba[((size_t)y * b.w + x) * 4];
    int d = 0;
    for (int i = 0; i < 3; ++i)
        d = std::max(d, abs((int)pa[i] - (int)pb[i]));
    return d;
}

} // namespace

// the keyReleaseEvent asks `pressed` -- which only its own keyPressEvent
// set -- before it clicks: a Space release whose press the button never saw
// does nothing. The press-then-release still clicks once (the gate must not
// eat the ordinary key click).
DIL_TEST(ControlsPass11, space_release_without_its_press_does_not_click)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_focusA);
    s.frames(3);

    s.key_up(dil::keys::Key_Space);   // a release out of nowhere
    s.frames(3);
    EXPECT_COMPARE((int)s->aClicks(), 0);

    s.key_down(dil::keys::Key_Space);
    s.frames(3);
    s.key_up(dil::keys::Key_Space);
    s.frames(3);
    EXPECT_COMPARE((int)s->aClicks(), 1);
}

// Focus moved while Space is held: the button it left lets the key go
// without clicking (the reference un-presses on focus-out), and the one it reached
// never saw the press, so the release clicks nothing anywhere.
DIL_TEST(ControlsPass11, focus_moved_mid_hold_clicks_nothing)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_focusA);
    s.frames(3);
    s.key_down(dil::keys::Key_Space);
    s.frames(3);
    s.call(&Probe::fn_focusB);   // a popup, Tab, the app: focus moves mid-hold
    s.frames(3);
    s.key_up(dil::keys::Key_Space);
    s.frames(3);
    EXPECT_COMPARE((int)s->aClicks(), 0);
    EXPECT_COMPARE((int)s->bClicks(), 0);
}

// the keyPressEvent sets pressPoint to centerPressPoint(), so the Material
// ripple of a Space press grows from the control's middle. The check: hold
// Space six frames and compare pixels an equal distance left and right (and
// above and below) of the pill's centre -- a centred wave covers each pair
// alike, one growing from the top-left corner reaches the left one first.
DIL_TEST(ControlsPass11, keyboard_ripple_grows_from_the_middle)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_focusRip);
    s.frames(3);   // the focus veil is up before the first grab

    const dil::Rect b = s.find("#krip").rect();
    dil::test::Bitmap before = s.grab();
    EXPECT2(before.ok(), "the screen grabs");

    s.key_down(dil::keys::Key_Space);
    s.frames(6);   // the wave is ~23 px out from a centred origin
    dil::test::Bitmap during = s.grab();
    EXPECT2(during.ok(), "the pressed screen grabs");
    s.key_up(dil::keys::Key_Space);
    s.frames(40);   // the ripple and its fade finish

    const int cx = (int)(b.x + b.w * 0.5f);
    const int cy = (int)(b.y + b.h * 0.5f);
    const int dl = px_diff(before, during, cx - 10, cy);
    const int dr = px_diff(before, during, cx + 10, cy);
    const int du = px_diff(before, during, cx, cy - 8);
    const int dd = px_diff(before, during, cx, cy + 8);
    EXPECT2(abs(dl - dr) <= 2,
            "pixels 10 dp left and right of the middle changed alike: left " +
            num((float)dl) + ", right " + num((float)dr));
    EXPECT2(abs(du - dd) <= 2,
            "pixels 8 dp above and below the middle changed alike: above " +
            num((float)du) + ", below " + num((float)dd));
}

// A ComboBox open with nothing highlighted (currentIndex -1, which the reference
// keeps): Up does nothing -- the decrementCurrentIndex asks index > 0 --
// and Down highlights the first row.
DIL_TEST(ControlsPass11, combo_up_from_no_highlight_does_nothing)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_comboOpen);
    EXPECT2(s.settle(), "the list settles");
    EXPECT2(s->cupOpen(), "the list is open");
    EXPECT_COMPARE((int)s->cupLit(), -1);

    s.key(dil::keys::Key_Up);
    s.frames(3);
    EXPECT_COMPARE((int)s->cupLit(), -1);

    s.key(dil::keys::Key_Down);
    s.frames(3);
    EXPECT_COMPARE((int)s->cupLit(), 0);

    // the Home and End while the list is open: the first and the last row.
    s.key(dil::keys::Key_End);
    s.frames(3);
    EXPECT_COMPARE((int)s->cupLit(), 3);
    s.key(dil::keys::Key_Home);
    s.frames(3);
    EXPECT_COMPARE((int)s->cupLit(), 0);
}

// A tapped Switch's thumb slides to its end (the reference animates the indicator; DIL
// animates `position`, 140 ms): right after the tap it is on its way, neither
// still at 0 nor already at 1. It jumped when the Behavior's `!area.pressed`
// gate -- a binding, one recompute behind -- was still false as the toggle
// landed.
DIL_TEST(ControlsPass11, switch_tap_slides_the_thumb)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#swt").rect();
    s.tap(r.x + 20.0f, r.y + r.h * 0.5f);   // the indicator's end of the row
    EXPECT2(s->swtOn(), "the tap toggles it on");
    EXPECT2(s->swtPos() > 0.0 && s->swtPos() < 1.0,
            "its position is on its way: " + num((float)s->swtPos()));
    s.frames(20);
    EXPECT2(s->swtPos() > 0.99, "and arrives: " + num((float)s->swtPos()));
}

// ItemDelegate is an AbstractButton: a tap says released() then
// clicked(), and the second tap of a double says doubleClicked() too (DIL's
// MouseArea says it on the second release).
DIL_TEST(ControlsPass11, item_delegate_says_released_and_double_clicked)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#row").rect();
    const float cx = r.x + r.w * 0.5f;
    const float cy = r.y + r.h * 0.5f;

    s.tap(cx, cy);
    s.frames(3);
    EXPECT_COMPARE((int)s->rowClicks(), 1);
    EXPECT_COMPARE((int)s->rowReleases(), 1);

    s.tap(cx, cy);   // within the double-click window of the first
    s.frames(3);
    EXPECT_COMPARE((int)s->rowDoubles(), 1);
    EXPECT_COMPARE((int)s->rowReleases(), 2);
}

// CheckDelegate and SwipeDelegate, the same released() on a tap -- the
// SwipeDelegate's from whichever of its areas took the press.
DIL_TEST(ControlsPass11, other_delegates_say_released)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect cd = s.find("#cdRow").rect();
    s.tap(cd.x + cd.w * 0.5f, cd.y + cd.h * 0.5f);
    s.frames(3);
    EXPECT_COMPARE((int)s->cdReleases(), 1);

    const dil::Rect sd = s.find("#sdRow").rect();
    s.tap(sd.x + sd.w * 0.5f, sd.y + sd.h * 0.5f);
    s.frames(3);
    EXPECT_COMPARE((int)s->sdClicks(), 1);
    EXPECT_COMPARE((int)s->sdReleases(), 1);
}
