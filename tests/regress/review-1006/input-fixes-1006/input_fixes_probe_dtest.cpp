// The 2026-10-06 full-review input findings F1 and F2, each held by a check
// that states the CORRECT behaviour; with the fixes in, this is their
// regression suite.
//
//   .\tests\regress\review-1006\input-fixes-1006\input-fixes-probe-dtest.ps1
#include "input-fixes-probe.dil.h"

#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp: the drives below speak frame coordinates
    return o;
}

void near(float got, float want, const std::string& what, float tol = 0.5f)
{
    EXPECT2(fabsf(got - want) <= tol,
            what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

// F1's handlers: five that decline, then the one that takes -- landing in
// slot 5, past the four the old loop stopped at.
int  g_taken    = 0;
int  g_declined = 0;
bool back_decline(void*)
{
    ++g_declined;
    return false;
}
bool back_take(void*)
{
    ++g_taken;
    return true;
}

} // namespace

// F1 -- Back reaches a handler past slot four. take_screen_back() kept a
// `bool asked[4]` and a `for (i < 4)` from when g_screen_back had 4 entries;
// with 32 slots, anything registered in slot >= 4 was never asked and Back
// fell through to the system (Android: the app exited).
DIL_TEST(InputFixes, back_reaches_slots_past_four)
{
    Screen<ui::InputFixesProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    dil::Item* const root = &s->dil_item_();
    static char selves[6];
    for (int i = 0; i < 5; ++i)
        dil::overlay::set_screen_back(&back_decline, &selves[i], root);
    dil::overlay::set_screen_back(&back_take, &selves[5], root);
    g_taken = g_declined = 0;

    s.key(dil::keys::Key_Escape);
    EXPECT2(s.settle(), "the key settles");

    for (int i = 0; i < 6; ++i)
        dil::overlay::forget_screen_back(&selves[i]);

    EXPECT_COMPARE(g_declined, 5);
    EXPECT_COMPARE(g_taken, 1);
}

// F2 -- a wheel over an open popup scrolls the popup's own list, never the
// tree beneath it. wheel() used to go straight to root.hit_at(), so the
// Flickable UNDER the popup scrolled while the popup sat still.
DIL_TEST(InputFixes, wheel_over_popup_scrolls_the_popup)
{
    Screen<ui::InputFixesProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    // Both lists parked mid-content, so either wheel direction shows.
    s.call(&ui::InputFixesProbe::fn_bgMid);
    s.call(&ui::InputFixesProbe::fn_popOpen);
    EXPECT2(s.settle(), "the open settles");
    EXPECT2(s->popUp(), "the popup is up");
    s.call(&ui::InputFixesProbe::fn_popMid);
    s.frames(2);
    near((float)s->bgY(), 500.0f, "the back list is parked");
    near((float)s->popY(), 500.0f, "the popup's list is parked");

    // Over the popup's panel (60..360 x 200..500): its list moves, the one
    // beneath does not.
    s.wheel(210.0f, 350.0f, 0.0f, 3.0f);
    EXPECT2(s.settle(), "the wheel settles");
    EXPECT2(fabsf((float)s->popY() - 500.0f) > 1.0f,
            "the popup's list scrolled (contentY " + std::to_string((float)s->popY()) + ")");
    near((float)s->bgY(), 500.0f, "the list under the popup did not move");
}

// F2 -- a MODAL popup keeps the wheel from what it covers: turned outside
// the panel, nothing scrolls. It used to scroll the screen behind the scrim.
DIL_TEST(InputFixes, modal_popup_blocks_the_wheel_outside)
{
    Screen<ui::InputFixesProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::InputFixesProbe::fn_bgMid);
    s.call(&ui::InputFixesProbe::fn_popOpen);
    EXPECT2(s.settle(), "the open settles");
    EXPECT2(s->popUp(), "the popup is up");

    // Below the panel, over the background list.
    s.wheel(210.0f, 700.0f, 0.0f, 3.0f);
    EXPECT2(s.settle(), "the wheel settles");
    near((float)s->bgY(), 500.0f, "the modal popup blocked the wheel");
}

// F2 -- a NON-modal popup does not block input: the wheel outside its panel
// reaches the list beneath, as the non-modal popups let events through.
DIL_TEST(InputFixes, non_modal_popup_lets_the_wheel_through)
{
    Screen<ui::InputFixesProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::InputFixesProbe::fn_bgMid);
    s.call(&ui::InputFixesProbe::fn_setNonModal);
    s.call(&ui::InputFixesProbe::fn_popOpen);
    EXPECT2(s.settle(), "the open settles");
    EXPECT2(s->popUp(), "the popup is up");

    s.wheel(210.0f, 700.0f, 0.0f, 3.0f);
    EXPECT2(s.settle(), "the wheel settles");
    EXPECT2(fabsf((float)s->bgY() - 500.0f) > 1.0f,
            "the wheel reached the list beneath (contentY " + std::to_string((float)s->bgY()) + ")");
}

// The baseline that held all along: with nothing open, the wheel scrolls the
// screen's own list.
DIL_TEST(InputFixes, wheel_with_nothing_open_scrolls_the_screen)
{
    Screen<ui::InputFixesProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::InputFixesProbe::fn_bgMid);
    s.frames(2);
    s.wheel(210.0f, 450.0f, 0.0f, 3.0f);
    EXPECT2(s.settle(), "the wheel settles");
    EXPECT2(fabsf((float)s->bgY() - 500.0f) > 1.0f,
            "the list scrolled (contentY " + std::to_string((float)s->bgY()) + ")");
}
