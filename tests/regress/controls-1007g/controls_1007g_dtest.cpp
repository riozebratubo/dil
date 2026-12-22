// Controls review PASS 12 (2026-10-07): findings probed. Each check states
// the expected behaviour; a failure is a finding, not a regression.
// See controls-1007g-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1007g -Dil controls-1007g-probe.dil -Cpp controls_1007g_dtest.cpp
#include "controls-1007g-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdlib.h>

#include <algorithm>
#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1007g;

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

// The biggest RGB channel difference between two same-sized blocks of one
// bitmap: block `a` at (ax, ay), block `b` at (bx, by), both w by h.
int block_diff(const dil::test::Bitmap& bm, int ax, int ay, int bx, int by, int w, int h)
{
    int d = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const uint8_t* pa = &bm.rgba[((size_t)(ay + y) * bm.w + (ax + x)) * 4];
            const uint8_t* pb = &bm.rgba[((size_t)(by + y) * bm.w + (bx + x)) * 4];
            for (int i = 0; i < 3; ++i)
                d = std::max(d, abs((int)pa[i] - (int)pb[i]));
        }
    return d;
}

} // namespace

// A radio-style menu row set (checkable + autoExclusive, with the check at the
// row's trailing end as simple/material/materialyou/cupertino lay it): tapping
// the checked row keeps it (the nextCheckState locks the checked one of an
// exclusive set), and when another row takes the check, the first row's box
// unchecks WITH its item. the delegate draws the item's checked state always;
// a box left drawn checked after the item unchecked is the finding.
DIL_TEST(ControlsPass12, exclusive_menu_row_box_follows_the_item)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    EXPECT2(s->aOn(), "A starts checked");
    EXPECT2(!s->bOn(), "B starts unchecked");

    // Where each row's box is drawn: the trailing ~48 dp, centred on the row.
    const dil::Rect ra = s.find("#miA").rect();
    const dil::Rect rc = s.find("#miC").rect();
    const int bw = 44, bh = 36;
    const int ax = (int)(ra.x + ra.w) - 52, ay = (int)(ra.y + ra.h * 0.5f) - bh / 2;
    const int cx = (int)(rc.x + rc.w) - 52, cy = (int)(rc.y + rc.h * 0.5f) - bh / 2;

    dil::test::Bitmap t0 = s.grab();
    EXPECT2(t0.ok(), "the screen grabs");
    const int d0 = block_diff(t0, ax, ay, cx, cy, bw, bh);
    EXPECT2(d0 > 40, "sanity: a checked box reads different from an unchecked one (diff " +
                     num((float)d0) + ")");

    // Tap the checked row: the exclusive set keeps it checked, and the box
    // stays drawn checked (the nextCheckState; Material restores the box).
    s.tap("#miA");
    s.frames(10);
    EXPECT2(s->aOn(), "tapping the checked row of an exclusive set leaves it checked");
    dil::test::Bitmap t1 = s.grab();
    const int d1 = block_diff(t1, ax, ay, cx, cy, bw, bh);
    EXPECT2(d1 > 40, "...and its box is still drawn checked (diff " + num((float)d1) + ")");

    // Tap another row of the set: it takes the check, the first row's item
    // unchecks -- and so must its BOX. (The finding: the restore above broke
    // the box's binding, so the box kept drawing the old check.)
    s.tap("#miB");
    s.frames(10);
    EXPECT2(s->bOn(), "B took the check");
    EXPECT2(!s->aOn(), "...and A's item unchecked (the exclusive set)");
    dil::test::Bitmap t2 = s.grab();
    const int d2 = block_diff(t2, ax, ay, cx, cy, bw, bh);
    EXPECT2(d2 <= 12, "A's box is drawn unchecked, like C's (diff " + num((float)d2) +
                      "; a big one is the stale check mark)");
}

// the interactive PageIndicator answers a press with the NEAREST dot: its
// itemAt asks childAt first and then walks the children for the nearest
// centre (qquickpageindicator.cpp:131), so the gap between two dots splits at
// its middle. The probe's row: cells of 20 (dot 10, gap 10), half the gap as
// padding -- dot 0 spans x 5..15, dot 1 spans 25..35, the gap's middle is 20.
DIL_TEST(ControlsPass12, page_indicator_press_takes_the_nearest_dot)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    // Sanity: a press on a dot itself is that dot, everywhere.
    s.tap(10.0f + 50.0f, 260.0f + 10.0f);   // dot 2's centre (local x 50)
    s.frames(3);
    EXPECT_COMPARE((int)s->pgiAt(), 2);

    // The right half of the gap between dot 0 and dot 1 (local x 23: 13 dp
    // from dot 0's centre, 7 from dot 1's): the nearest dot is 1.
    s.tap(10.0f + 23.0f, 260.0f + 10.0f);
    s.frames(3);
    EXPECT_COMPARE((int)s->pgiAt(), 1);
}

// the interactive PageIndicator commits currentIndex on the RELEASE
// (handleRelease asks pressedItem; qquickpageindicator.cpp:100) and an
// ungrab commits nothing (handleUngrab only clears the dot's pressed look):
// a press a list steals for its scroll leaves the page where it was.
DIL_TEST(ControlsPass12, page_indicator_canceled_press_changes_nothing)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->pgiAt(), 0);

    s.press(1, 10.0f + 70.0f, 260.0f + 10.0f);   // over dot 3
    s.frames(2);
    s.cancel_input();                            // a list stole the gesture
    s.frames(2);
    EXPECT_COMPARE((int)s->pgiAt(), 0);
}

// AbstractButton un-presses while the pointer is dragged off it --
// handleMove asks setPressed(contains(point)) (qquickabstractbutton.cpp:164)
// -- and presses again when it comes back; Material's ripple fades out and
// back in with it. A release outside clicks nothing either way.
DIL_TEST(ControlsPass12, dragged_off_a_button_unpresses_it)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect b = s.find("#pb").rect();
    const float cx = b.x + b.w * 0.5f, cy = b.y + b.h * 0.5f;

    s.press(1, cx, cy);
    s.frames(2);
    EXPECT2(s->pbDown(), "pressed on the button shows pressed");

    s.move(1, cx, cy + 120.0f);   // well off the button, finger still down
    s.frames(2);
    EXPECT2(!s->pbDown(), "dragged off, the button lets the pressed look go (the contains(point))");

    s.move(1, cx, cy);            // back onto it
    s.frames(2);
    EXPECT2(s->pbDown(), "back on it, it presses again");

    s.move(1, cx, cy + 120.0f);
    s.release(1, cx, cy + 120.0f);
    s.frames(2);
    EXPECT_COMPARE((int)s->pbClicks(), 0);   // a release outside is no click
}

// it stops press-and-hold once the point has moved further than the drag
// threshold FROM THE PRESS, inside the control or not
// (the distance from the press point >
// startDragDistance stops the timer) -- a finger that wanders is dragging,
// not holding. A still press holds as before.
DIL_TEST(ControlsPass12, a_wandering_press_does_not_hold)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#hrow").rect();
    const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;

    // A still press holds (sanity), and a held press is no click.
    s.press(1, cx, cy);
    for (int i = 0; i < 16; ++i) { s.advance(100); }
    s.release(1, cx, cy);
    s.frames(2);
    EXPECT_COMPARE((int)s->rowHolds(), 1);
    EXPECT_COMPARE((int)s->rowClicks(), 0);

    // A press that wandered 24 dp inside the row before resting: the hold
    // timer was stopped at the move and never comes back for this press.
    s.press(1, cx - 12.0f, cy);
    s.frames(2);
    s.move(1, cx + 12.0f, cy);    // 24 dp sideways, still well inside
    for (int i = 0; i < 16; ++i) { s.advance(100); }
    s.release(1, cx + 12.0f, cy);
    s.frames(2);
    EXPECT_COMPARE((int)s->rowHolds(), 1);   // still the one from the still press
}

// A TabButton is an AbstractButton: the pointer says released() and
// clicked(), a heard pressAndHold() makes the release no pick, and the bar
// stays where it was.
DIL_TEST(ControlsPass12, tab_button_says_what_abstract_button_says)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->tbarAt(), 0);

    s.tap("#tb2");
    s.frames(3);
    EXPECT_COMPARE((int)s->tb2Clicks(), 1);
    EXPECT_COMPARE((int)s->tb2Releases(), 1);
    EXPECT_COMPARE((int)s->tbarAt(), 1);

    // A long press someone listens for picks nothing: the hold is heard, the
    // release is no click (the wasHeld), and the bar stays on tab two.
    s.long_press("#tb1", 1600);
    s.frames(3);
    EXPECT_COMPARE((int)s->tb1Holds(), 1);
    EXPECT_COMPARE((int)s->tb1Clicks(), 0);
    EXPECT_COMPARE((int)s->tbarAt(), 1);
}

// Dial.wrap: a drag through the gap at the bottom carries the dial
// round its ends -- max to min here, said as wrapped(Dial.Clockwise) -- where
// without wrap the crossing is ignored. The dial is 100 across, its travel
// the reference's -140..140 (the dial-angles change; this case aimed at -135..135 and
// failed since): on the radius of the (85,85) diagonal, (82,88) is the +140
// end and (18,88) the -140 one.
DIL_TEST(ControlsPass12, dial_wrap_goes_round_the_ends)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    // the touch Dial (pass 15): the press moves nothing; the finger has to
    // go past the drag threshold (8 dp) before the dial follows it -- from
    // just short of the top end to the end itself.
    s.press(1, 10.0f + 75.0f, 580.0f + 72.0f);
    s.move(1, 10.0f + 82.0f, 580.0f + 88.0f);    // the top end: value 1
    s.frames(2);
    EXPECT_NEAR((float)s->dwValue(), 1.0f, 0.01f);

    s.move(1, 10.0f + 18.0f, 580.0f + 88.0f);    // across the gap to the bottom end
    s.frames(2);
    EXPECT_NEAR((float)s->dwValue(), 0.0f, 0.01f);
    EXPECT_COMPARE((int)s->dwWraps(), 1);
    EXPECT_COMPARE((int)s->dwDir(), 0);          // Dial.Clockwise

    s.release(1, 10.0f + 18.0f, 580.0f + 88.0f);
    s.frames(2);
    EXPECT_NEAR((float)s->dwValue(), 0.0f, 0.01f);
}

// Dial.Horizontal: the linear input modes are RELATIVE -- a press alone
// moves nothing (the handlePress only records the point), and the position
// follows the drag over twice the width (linearPositionAt), so half a width
// to the right is a quarter turn up.
DIL_TEST(ControlsPass12, dial_horizontal_drags_relative)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.press(1, 180.0f + 50.0f, 580.0f + 50.0f);   // dead centre
    s.frames(2);
    EXPECT_NEAR((float)s->dhValue(), 0.5f, 0.001f);   // no jump on the press

    s.move(1, 180.0f + 100.0f, 580.0f + 50.0f);   // 50 dp right of the press
    s.frames(2);
    EXPECT_NEAR((float)s->dhValue(), 0.75f, 0.01f);   // 0.5 + 50/(2*100)

    s.release(1, 180.0f + 100.0f, 580.0f + 50.0f);
    s.frames(2);
    EXPECT_NEAR((float)s->dhValue(), 0.75f, 0.01f);
}
