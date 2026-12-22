// A TapHandler's passive grab and what takes the press under it (2026-10-06).
// A default TapHandler used to lose its tap whenever anything else took the
// press -- a backdrop MouseArea under a button was enough -- where the reference's
// passive grab outlives it and both hear the release. Now only the tap's own
// item or one around it (a list a press caught coasting) cancels it.
//
//   .\tests\regress\tap-passive\tap-passive-dtest.ps1
#include "tap-passive.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 800.0f;
    o.scale  = 1.0f;
    return o;
}

} // namespace

// The calculator's Clear bug: a tap over a backdrop that takes the press.
// Both hear it.
DIL_TEST(TapPassive, default_tap_over_a_taker_still_taps)
{
    Screen<ui::TapPassive> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#tapA");
    EXPECT_COMPARE((int)s->a(), 1);
    EXPECT_COMPARE((int)s->back(), 1);
}

// An exclusive policy takes the press for itself: the backdrop hears nothing.
DIL_TEST(TapPassive, exclusive_policy_takes_the_press)
{
    Screen<ui::TapPassive> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#tapB");
    EXPECT_COMPARE((int)s->b(), 1);
    EXPECT_COMPARE((int)s->back(), 0);
}

// onClicked claims the press, so it is the top item's alone -- unchanged.
DIL_TEST(TapPassive, on_clicked_is_the_top_items_alone)
{
    Screen<ui::TapPassive> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#tapC");
    EXPECT_COMPARE((int)s->c(), 1);
    EXPECT_COMPARE((int)s->back(), 0);
}

// A press on a list still coasting stops it and taps nothing: the list, an
// ancestor of the rows, takes the press over, and that does cancel the tap.
DIL_TEST(TapPassive, a_press_on_a_coasting_list_taps_nothing)
{
    Screen<ui::TapPassive> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.tap(200.0f, 500.0f);                           // a row tapped at rest taps
    EXPECT_COMPARE((int)s->rows(), 1);

    s.swipe_at(200.0f, 680.0f, 0.0f, -300.0f, 80);   // a quick throw upwards
    s.frames(3);                                     // still coasting
    s.tap(200.0f, 500.0f);
    EXPECT_COMPARE((int)s->rows(), 1);
}
