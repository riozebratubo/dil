// The controls-review pass-2 fixes of 2026-10-02, each held in place by a
// check that failed before its fix: the Drawer's panel solid to a tap and its
// release sliding rather than snapping, opened()/closed() at the ends only,
// the vertical SplitView handle following the finger, a TabBar spreading tabs
// added at run time, the Menu's keyboard, a ComboBox opened with nothing
// current, the Dial's gap guard, and a Slider settling a cancelled grab.
//
//   .\tests\regress\controls-1002\controls-fixes2-dtest.ps1
#include "controls-fixes2-test.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>
#include <vector>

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

// A tap on the open drawer's panel does nothing; one on the dimmed part
// closes it. Before the fix the panel was clear to a press, so a tap on its
// padding fell through to the scrim's whole-screen MouseArea and shut it.
DIL_TEST(ControlsFixes2, drawer_panel_is_solid_to_a_tap)
{
    Screen<ui::ControlsFixes2Test> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::ControlsFixes2Test::fn_drOpen);
    EXPECT2(s.settle(), "the open settles");
    near((float)s->drPos(), 1.0f, "the drawer is in", 0.01f);
    EXPECT_COMPARE((int)s->drOpened(), 1);

    s.tap(140.0f, 450.0f);   // the middle of the 280 dp panel
    EXPECT2(s.settle(), "the tap settles");
    near((float)s->drPos(), 1.0f, "a tap on the panel leaves it open", 0.01f);
    EXPECT_COMPARE((int)s->drClosed(), 0);

    s.tap(360.0f, 450.0f);   // the dimmed part beside it
    EXPECT2(s.settle(), "the close settles");
    near((float)s->drPos(), 0.0f, "a tap on the scrim closes it", 0.01f);
    EXPECT_COMPARE((int)s->drClosed(), 1);
}

// Letting a drag go slides the panel the rest of the way; it does not snap.
// Before the fix the settle's Behavior read its `enabled` gate a recompute
// late -- still off from the drag -- and the release jumped.
DIL_TEST(ControlsFixes2, drawer_release_slides)
{
    Screen<ui::ControlsFixes2Test> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::ControlsFixes2Test::fn_drOpen);
    EXPECT2(s.settle(), "the open settles");

    // Drag the open panel's inner strip part-way out, slowly -- each move a
    // frame, so the lift's velocity is under the 300 dp/s flick threshold --
    // and let go past halfway: it belongs open, and slides back.
    s.press(1, 270.0f, 450.0f);
    for (int i = 1; i <= 5; ++i)
        s.move(1, 270.0f - 11.0f * (float)i, 450.0f);
    const float mid_way = (float)s->drPos();
    EXPECT2(mid_way < 0.999f,
            "the drag moves the panel as it goes (got " + std::to_string(mid_way) + ")");
    for (int i = 6; i <= 10; ++i)
        s.move(1, 270.0f - 11.0f * (float)i, 450.0f);
    s.release(1, 160.0f, 450.0f);
    const float let_go = (float)s->drPos();
    EXPECT2(let_go > 0.4f && let_go < 0.95f,
            "the drag moved the panel (got " + std::to_string(let_go) + ")");
    s.frames(2);
    const float on_the_way = (float)s->drPos();
    EXPECT2(on_the_way < 0.99f,
            "the release slides rather than snaps (got " + std::to_string(on_the_way) + ")");
    EXPECT2(s.settle(), "the slide settles");
    near((float)s->drPos(), 1.0f, "it settled open", 0.01f);

    // The wiggle said nothing: it was open before and open after.
    EXPECT_COMPARE((int)s->drOpened(), 1);
    EXPECT_COMPARE((int)s->drClosed(), 0);

    s.call(&ui::ControlsFixes2Test::fn_drClose);
    EXPECT2(s.settle(), "the close settles");
    EXPECT_COMPARE((int)s->drClosed(), 1);
}

// A tap on the shut drawer's edge strip still lands on what is under it: the
// strip only watches for a drag.
DIL_TEST(ControlsFixes2, drawer_shut_edge_tap_lands_under)
{
    Screen<ui::ControlsFixes2Test> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#edgeBtn").rect();
    s.tap(8.0f, cy(r));   // inside the 20 dp strip, on the button
    EXPECT2(s.settle(), "the tap settles");
    EXPECT_COMPARE((int)s->edgeClicks(), 1);
}

// A vertical SplitView's handle follows the finger the whole way, however
// many moves the drag arrives in. Before the fix the drag measured `mouseY`
// against the handle it was itself moving, and the boundary came away at
// about half the finger's speed.
DIL_TEST(ControlsFixes2, split_view_vertical_follows_the_finger)
{
    Screen<ui::ControlsFixes2Test> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect a = s.find("#paneA").rect();
    near(a.h, 100.0f, "the first pane starts where it asked", 2.0f);

    const float hx = cx(a);
    const float hy = a.y + a.h + 2.0f;   // on the handle under the pane
    s.press(1, hx, hy);
    s.move(1, hx, hy + 20.0f);
    s.move(1, hx, hy + 40.0f);
    s.move(1, hx, hy + 60.0f);
    s.release(1, hx, hy + 60.0f);
    EXPECT2(s.settle(), "the drag settles");

    near(s.find("#paneA").rect().h, 160.0f, "the boundary came the whole 60", 2.0f);
}

// Tabs added or taken away at run time are spread again, and an index past
// the end is clamped. Before the fix the bar kept the old count and widths
// until something resized it.
DIL_TEST(ControlsFixes2, tab_bar_respreads_dynamic_tabs)
{
    Screen<ui::ControlsFixes2Test> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->tabCount(), 2);

    s.call(&ui::ControlsFixes2Test::fn_moreTabs);
    EXPECT2(s.settle(), "the new tabs settle");
    EXPECT_COMPARE((int)s->tabCount(), 4);

    // The new tabs share the row: the fourth one's label is centred in the
    // fourth quarter. (The label itself is found, so its width says nothing.)
    const dil::Rect bar = s.find("#bar").rect();
    const dil::Rect t3  = s.find("text:'t3'").rect();
    near(cx(t3), bar.x + bar.w * 7.0f / 8.0f, "the fourth tab takes its quarter", 3.0f);

    s.call(&ui::ControlsFixes2Test::fn_pickLast);
    EXPECT2(s.settle(), "the pick settles");
    EXPECT_COMPARE((int)s->tabIndex(), 3);

    s.call(&ui::ControlsFixes2Test::fn_fewerTabs);
    EXPECT2(s.settle(), "the fewer tabs settle");
    EXPECT_COMPARE((int)s->tabCount(), 2);
    EXPECT_COMPARE((int)s->tabIndex(), 1);   // clamped onto what is left
}

// The menu's keyboard: Down from nothing lands on the first row, walks on
// skipping the separator and the disabled row, wraps round the end, and
// Return picks the one it is on and closes the menu. Before the fix
// `currentIndex` was declared and nothing read or wrote it.
DIL_TEST(ControlsFixes2, menu_arrows_walk_and_return_picks)
{
    Screen<ui::ControlsFixes2Test> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::ControlsFixes2Test::fn_menuOpenNow);
    EXPECT2(s.settle(), "the menu settles");
    EXPECT2(s->menuOpen(), "the menu is open");
    EXPECT_COMPARE((int)s->menuIndex(), -1);

    s.key(dil::keys::Key_Down);
    EXPECT_COMPARE((int)s->menuIndex(), 0);
    s.key(dil::keys::Key_Down);
    EXPECT_COMPARE((int)s->menuIndex(), 3);   // past the separator and the disabled row
    s.key(dil::keys::Key_Down);
    EXPECT_COMPARE((int)s->menuIndex(), 0);   // round the end
    s.key(dil::keys::Key_Up);
    EXPECT_COMPARE((int)s->menuIndex(), 3);

    s.key(dil::keys::Key_Return);
    EXPECT2(s.settle(), "the pick settles");
    EXPECT_COMPARE((int)s->menuPicked(), 3);
    EXPECT2(!s->menuOpen(), "picking closed the menu");
    EXPECT_COMPARE((int)s->menuIndex(), -1);

    // Back closes it too, with nothing picked.
    s.call(&ui::ControlsFixes2Test::fn_menuOpenNow);
    EXPECT2(s.settle(), "the menu settles again");
    EXPECT2(s.back(), "Back lands on the open menu");
    EXPECT2(s.settle(), "the dismissal settles");
    EXPECT2(!s->menuOpen(), "Back closed the menu");
}

// A combo box opened with currentIndex -1 highlights nothing; the arrows
// start at the first row; and a second tap on the box closes the list rather
// than opening it afresh. Before the fix the open clamped -1 to 0 and lit
// the first row.
DIL_TEST(ControlsFixes2, combo_box_nothing_current_and_second_tap)
{
    Screen<ui::ControlsFixes2Test> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#cb").rect();
    s.tap(cx(r), cy(r));
    EXPECT2(s.settle(), "the open settles");
    EXPECT2(s->comboOpen(), "the list is open");
    EXPECT_COMPARE((int)s->comboHi(), -1);

    s.key(dil::keys::Key_Down);
    EXPECT_COMPARE((int)s->comboHi(), 0);
    s.key(dil::keys::Key_Return);
    EXPECT2(s.settle(), "the pick settles");
    EXPECT_COMPARE((int)s->comboIndex(), 0);
    EXPECT_COMPARE((int)s->comboPicks(), 1);
    EXPECT2(!s->comboOpen(), "picking closed the list");

    s.tap(cx(r), cy(r));
    EXPECT2(s.settle(), "the reopen settles");
    EXPECT2(s->comboOpen(), "the list is open again");
    EXPECT_COMPARE((int)s->comboHi(), 0);   // the current row, now there is one

    s.tap(cx(r), cy(r));
    EXPECT2(s.settle(), "the second tap settles");
    EXPECT2(!s->comboOpen(), "a second tap on the box closes the list");
    EXPECT_COMPARE((int)s->comboPicks(), 1);   // and picks nothing
}

// A drag across the dial's bottom gap is ignored rather than slamming the
// value from one end to the other; an ordinary drag still moves it.
DIL_TEST(ControlsFixes2, dial_gap_does_not_jump)
{
    Screen<ui::ControlsFixes2Test> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#di").rect();
    near(r.w, 100.0f, "the dial is its size", 1.0f);
    const float ox = cx(r), oy = cy(r), rad = r.w * 0.4f;
    // A point at `ang` degrees from the top: x = sin, y up = cos.
    auto px = [&](float ang) { return ox + rad * sinf(ang * 3.14159265f / 180.0f); };
    auto py = [&](float ang) { return oy - rad * cosf(ang * 3.14159265f / 180.0f); };

    // the travel, -140..140 (the dial-angles change; this case was written
    // for the old -135..135 and failed since): a value is (angle + 140) / 280.
    auto at = [](float ang) { return 100.0f * (ang + 140.0f) / 280.0f; };

    // The arithmetic first, driven straight: (15, 70) in the dial's own dp is
    // -120 degrees.
    s.call(&ui::ControlsFixes2Test::fn_dialTurn);
    near((float)s->dialValue(), at(-120.0f), "turnTo lands where it points", 1.0f);

    s.press(1, px(-120.0f), py(-120.0f));
    near((float)s->dialValue(), at(-120.0f), "the press lands where it points", 1.0f);

    s.move(1, px(-60.0f), py(-60.0f));
    near((float)s->dialValue(), at(-60.0f), "an ordinary drag follows", 1.0f);

    // A jump of more than half the range is ignored rather than slamming the
    // value across (the rule for a travel of 180 degrees or more; where a
    // point in the gap itself goes is tests/controls-pick's DialAngles).
    s.move(1, px(100.0f), py(100.0f));
    near((float)s->dialValue(), at(-60.0f), "the jump is ignored", 1.0f);

    s.release(1, px(100.0f), py(100.0f));
    EXPECT2(s.settle(), "the release settles");
    near((float)s->dialValue(), at(-60.0f), "letting go leaves it be", 1.0f);
}

// A bare DragHandler under the test host: the press taken passively, the
// threshold crossed, activeChanged and translationChanged heard. A probe, so
// a drawer drag that fails fails for the drawer's own reasons.
DIL_TEST(ControlsFixes2, drag_handler_probe)
{
    Screen<ui::ControlsFixes2Test> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#dragProbe").rect();
    s.press(1, cx(r), cy(r));
    s.move(1, cx(r) + 12.0f, cy(r));
    s.move(1, cx(r) + 24.0f, cy(r));
    s.release(1, cx(r) + 24.0f, cy(r));
    EXPECT2(s.settle(), "the drag settles");
    EXPECT2((int)s->dhActive() >= 1, "the handler took the drag (got " +
                                     std::to_string((int)s->dhActive()) + ")");
    EXPECT2((int)s->dhMoved() >= 1, "it heard the translation (got " +
                                    std::to_string((int)s->dhMoved()) + ")");

    // ...and one over a MouseArea that accepted the press, as the drawer's
    // strip sits over the panel's blocker: the drag is stolen at the slop.
    const dil::Rect b = s.find("#stealProbe").rect();
    s.press(1, cx(b), cy(b));
    s.move(1, cx(b) + 12.0f, cy(b));
    s.move(1, cx(b) + 24.0f, cy(b));
    s.release(1, cx(b) + 24.0f, cy(b));
    EXPECT2(s.settle(), "the stolen drag settles");
    EXPECT2((int)s->blockPresses() >= 1, "the area under it heard the press (got " +
                                         std::to_string((int)s->blockPresses()) + ")");
    EXPECT2((int)s->stealActive() >= 1, "the handler stole the drag (got " +
                                        std::to_string((int)s->stealActive()) + ")");
}

// A grab taken away settles the slider as a release would: SnapOnRelease
// lands on a step. Before the fix a cancelled drag left the value wherever
// the finger last was.
DIL_TEST(ControlsFixes2, slider_cancelled_grab_snaps)
{
    Screen<ui::ControlsFixes2Test> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect r = s.find("#slCan").rect();
    // the touch slider (pass 15): the press moves nothing; the finger has
    // to go past the drag threshold (8 dp) along the slider first.
    const float at = r.x + r.w * 0.47f;
    s.press(1, at - 14.0f, cy(r));
    s.move(1, at - 7.0f, cy(r));
    s.move(1, at, cy(r));
    const double held = s->cnValue();
    EXPECT2(fabs(held - 10.0 * floor(held / 10.0 + 0.5)) > 0.5,
            "the drag is free of the steps (got " + std::to_string(held) + ")");

    // A press with the same id cancels the stale grab: what a popup opening,
    // or the app losing the screen, does to a drag.
    s.press(1, 380.0f, 700.0f);
    s.release(1, 380.0f, 700.0f);
    EXPECT2(s.settle(), "the cancel settles");
    near((float)s->cnValue(), (float)(10.0 * floor(held / 10.0 + 0.5)),
         "the cancelled grab settled on the nearest step", 0.01f);
}
