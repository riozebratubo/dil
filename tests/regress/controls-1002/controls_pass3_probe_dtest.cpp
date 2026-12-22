// The controls-review PASS-3 findings of 2026-10-02, each held by a check
// that states the CORRECT behaviour: the two bugs' checks FAILED on 8777780,
// which was the findings confirmed, and with the findings and the minors
// fixed this is their regression suite.
//
//   .\tests\regress\controls-1002\controls-pass3-probe-dtest.ps1
#include "controls-pass3-probe.dil.h"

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

float cx(const dil::Rect& r) { return r.x + r.w * 0.5f; }
float cy(const dil::Rect& r) { return r.y + r.h * 0.5f; }

} // namespace

// F1 -- a swipe row that closed ITSELF (here: the tap on an open row) leaves
// the back key alone. dil_swipe's registry used to be cleared only by another
// row opening or by the row's destruction, never by swipeClose(), so after a
// tap-close the next Escape/Back was consumed by swipe_close_open() shutting
// a row that was already shut -- and the StackView under it, one page pushed,
// never heard the key.
DIL_TEST(ControlsPass3, swipe_self_close_leaves_back_alone)
{
    Screen<ui::ControlsPass3Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->stackDepth(), 1);

    s.call(&ui::ControlsPass3Probe::fn_pushDetail);
    EXPECT2(s.settle(), "the push settles");
    EXPECT_COMPARE((int)s->stackDepth(), 2);

    const dil::Rect r = s.find("#sd").rect();
    s.swipe_at(cx(r), cy(r), -160.0f, 0.0f);
    EXPECT2(s.settle(), "the swipe settles");
    near((float)s->rowPos(), -1.0f, "the row opened", 0.01f);

    s.tap(cx(r), cy(r));   // a tap on an open row closes it
    EXPECT2(s.settle(), "the close settles");
    near((float)s->rowPos(), 0.0f, "the tap closed it", 0.01f);

    // The row is shut: Escape belongs to the page stack now.
    s.key(dil::keys::Key_Escape);
    EXPECT2(s.settle(), "the key settles");
    EXPECT_COMPARE((int)s->stackDepth(), 1);
}

// The minor beside F1 -- opened() and closed() say the ends only: nothing
// while the settle still runs, once when it lands, and nothing again for a
// wiggle of a row that was open and stays open. They used to be said the
// moment the settle set off, and again on every swipeOpen.
DIL_TEST(ControlsPass3, swipe_signals_say_the_ends_only)
{
    Screen<ui::ControlsPass3Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    // Open with a slow drag past the threshold: at the release the settle
    // has the rest of the way to go, so nothing may have been said yet.
    const dil::Rect r = s.find("#sd").rect();
    s.press(1, cx(r), cy(r));
    for (int i = 1; i <= 10; ++i)
        s.move(1, cx(r) - 17.0f * (float)i, cy(r));
    s.release(1, cx(r) - 170.0f, cy(r));
    s.frames(2);
    EXPECT_COMPARE((int)s->sdOpenedN(), 0);
    EXPECT2(s.settle(), "the open settles");
    near((float)s->rowPos(), -1.0f, "it opened", 0.01f);
    EXPECT_COMPARE((int)s->sdOpenedN(), 1);

    // A wiggle that ends where it began: open before, open after, nothing said.
    s.press(1, cx(r), cy(r));
    s.move(1, cx(r) + 20.0f, cy(r));
    s.move(1, cx(r) + 40.0f, cy(r));
    s.release(1, cx(r) + 40.0f, cy(r));
    EXPECT2(s.settle(), "the wiggle settles");
    near((float)s->rowPos(), -1.0f, "still open", 0.01f);
    EXPECT_COMPARE((int)s->sdOpenedN(), 1);
    EXPECT_COMPARE((int)s->sdClosedN(), 0);

    // The tap closes it: said once the slide has landed, not as it sets off.
    s.tap(cx(r), cy(r));
    s.frames(2);
    EXPECT_COMPARE((int)s->sdClosedN(), 0);
    EXPECT2(s.settle(), "the close settles");
    near((float)s->rowPos(), 0.0f, "it closed", 0.01f);
    EXPECT_COMPARE((int)s->sdClosedN(), 1);
}

// F2 -- a NON-modal drawer does not block input: a press outside its panel
// both closes it and reaches what it landed on, as the non-modal popups
// let events through. The scrim's whole-screen MouseArea used to take the
// press whatever `modal` said, so the button under it never heard the tap.
DIL_TEST(ControlsPass3, non_modal_drawer_lets_the_press_through)
{
    Screen<ui::ControlsPass3Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::ControlsPass3Probe::fn_drOpen);
    EXPECT2(s.settle(), "the open settles");
    near((float)s->drPos(), 1.0f, "the drawer is in", 0.01f);

    const dil::Rect b = s.find("#sideBtn").rect();
    s.tap(cx(b), cy(b));   // outside the 200 dp panel, on the button
    EXPECT2(s.settle(), "the tap settles");
    near((float)s->drPos(), 0.0f, "the press outside closed it", 0.01f);
    EXPECT_COMPARE((int)s->sideClicks(), 1);
}

// F3 -- CLEARED: a menu placed at a point sizes as an anchored one does.
// Popup::where() does spell different width rules per placement, but the
// Menu root is `width: fill`, so it measures to the max width it is given
// and every path agrees, short items and long. Kept as a regression.
DIL_TEST(ControlsPass3, menu_at_a_point_sizes_like_an_anchored_one)
{
    Screen<ui::ControlsPass3Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::ControlsPass3Probe::fn_menuOpen);
    EXPECT2(s.settle(), "the open settles");
    EXPECT2(s->menuUp(), "the menu is up");
    const float anchored = s.find("#m").rect().w;

    s.call(&ui::ControlsPass3Probe::fn_menuClose);
    EXPECT2(s.settle(), "the close settles");

    s.call(&ui::ControlsPass3Probe::fn_menuPoint);
    EXPECT2(s.settle(), "the point open settles");
    EXPECT2(s->menuUp(), "the menu is up again");
    const float at_point = s.find("#m").rect().w;

    near(at_point, anchored, "one menu, one width, however it was opened", 1.0f);
}

// The minor -- a menu of thirty rows is cut to the screen, and the arrows
// scroll the rows under the keyboard: Return picks the row walked to, and a
// tap near the card's top then lands on a row well past the first, since
// the first rows have scrolled away. They used to run off the card instead,
// the card never scrolled, and the top row under a finger was always row 0.
DIL_TEST(ControlsPass3, long_menu_scrolls_under_the_keys)
{
    Screen<ui::ControlsPass3Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::ControlsPass3Probe::fn_longOpen);
    EXPECT2(s.settle(), "the open settles");
    const dil::Rect menu = s.find("#mLong").rect();
    EXPECT2(menu.h <= 900.0f, "it is cut to the screen (got " + std::to_string(menu.h) + ")");

    // Walk to row 24 -- well past what the card can show -- and pick it.
    for (int i = 0; i < 25; ++i)
        s.key(dil::keys::Key_Down);
    EXPECT2(s.settle(), "the walk settles");
    s.key(dil::keys::Key_Return);
    EXPECT2(s.settle(), "the pick settles");
    EXPECT_COMPARE((int)s->longPicked(), 24);

    // Again -- and this time a tap near the card's top: the walk scrolled
    // the first rows away, so what is under the finger is a later one.
    s.call(&ui::ControlsPass3Probe::fn_longOpen);
    EXPECT2(s.settle(), "the second open settles");
    for (int i = 0; i < 25; ++i)
        s.key(dil::keys::Key_Down);
    EXPECT2(s.settle(), "the second walk settles");
    const dil::Rect again = s.find("#mLong").rect();
    s.tap(cx(again), again.y + 30.0f);
    EXPECT2(s.settle(), "the tap settles");
    EXPECT2((int)s->longPicked() >= 5, "the top of the card shows a later row (picked " +
                                           std::to_string((int)s->longPicked()) + ")");
}

// The minor -- Up and Down turn the Dial, as the takes all four arrows.
DIL_TEST(ControlsPass3, dial_takes_up_and_down)
{
    Screen<ui::ControlsPass3Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::ControlsPass3Probe::fn_dialFocus);
    EXPECT2(s.settle(), "the focus settles");

    s.key(dil::keys::Key_Up);
    EXPECT2(s.settle(), "the key settles");
    near((float)s->dialVal(), 60.0f, "Up turned it up", 0.01f);

    s.key(dil::keys::Key_Down);
    EXPECT2(s.settle(), "the key settles");
    near((float)s->dialVal(), 50.0f, "Down turned it down", 0.01f);
}

// The minor -- autoRepeat says released() for every repeat, as the buttons
// do; it used to say clicked() alone.
DIL_TEST(ControlsPass3, auto_repeat_says_released)
{
    Screen<ui::ControlsPass3Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#rbtn").rect();
    s.press(1, cx(r), cy(r));
    s.frames(40);   // well past the 50 ms delay and a few 50 ms repeats
    const int rel = (int)s->repReleased();
    const int clk = (int)s->repClicked();
    EXPECT2(clk >= 1, "it repeated at all (clicked " + std::to_string(clk) + ")");
    EXPECT2(rel >= 1, "each repeat said released() (got " + std::to_string(rel) + ")");
    s.release(1, cx(r), cy(r));
    EXPECT2(s.settle(), "the release settles");
}

// The minor -- hiding the middle pane leaves a handle between its visible
// neighbours (it keeps one between each pair of visible items); there used
// to be none, and the boundary could not be dragged at all.
DIL_TEST(ControlsPass3, split_handle_spans_hidden_pane)
{
    Screen<ui::ControlsPass3Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    near((float)s->aW(), 100.0f, "the first pane starts where it asked", 2.0f);

    s.call(&ui::ControlsPass3Probe::fn_hideMid);
    EXPECT2(s.settle(), "the hide settles");
    near((float)s->aW(), 100.0f, "the first pane keeps its room", 2.0f);

    // On the handle between A and C: just past A's right edge (the grab
    // margin reaches 8 dp either side of the drawn line).
    const dil::Rect sp = s.find("#hsplit").rect();
    const float hx = sp.x + (float)s->aW() + 1.0f;
    const float hy = cy(sp);
    s.press(1, hx, hy);
    s.move(1, hx + 20.0f, hy);
    s.move(1, hx + 40.0f, hy);
    s.release(1, hx + 40.0f, hy);
    EXPECT2(s.settle(), "the drag settles");
    near((float)s->aW(), 140.0f, "the boundary followed the finger", 2.0f);
}

// The minor -- an interactive PageIndicator under a sliding finger. Since
// pass 12 it answers: the press and the slide only light the
// dot under the finger, and the RELEASE is what commits currentIndex and
// says `tapped` -- once, with the dot the finger was over as it lifted
// (qquickpageindicator.cpp:100; an ungrab commits nothing).
DIL_TEST(ControlsPass3, page_indicator_slides_across_dots)
{
    Screen<ui::ControlsPass3Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#pi").rect();
    const float cell = r.w / 5.0f;
    s.press(1, r.x + cell * 0.5f, cy(r));
    s.frames(1);
    EXPECT_COMPARE((int)s->piLast(), -1);   // nothing committed by the press
    EXPECT_COMPARE((int)s->piTaps(), 0);

    s.move(1, r.x + cell * 1.5f, cy(r));
    s.move(1, r.x + cell * 2.5f, cy(r));
    s.move(1, r.x + cell * 3.5f, cy(r));
    s.release(1, r.x + cell * 3.5f, cy(r));
    EXPECT2(s.settle(), "the slide settles");
    EXPECT_COMPARE((int)s->piLast(), 3);    // the release took the dot under it
    EXPECT_COMPARE((int)s->piTaps(), 1);    // once, not one per dot crossed
}
