// Two fingers on the controls, Space and the pointer on one button, and a
// SwipeDelegate and a SpinBox given room (touch-1115-probe.dil): the second controls
// review of 2026-11-15. What the controls do was read off the reference itself
// (the recorded run, touchEvent() with two points).
//
//   .\tests\controls-core\touch-1115-dtest.ps1
#include "touch-1115-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using C = ui::Ctl1115Touch;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 800.0f;
    o.height = 860.0f;
    o.scale  = 1.0f;
    return o;
}

struct Pt
{
    float x, y;
};

struct Run
{
    Screen<C> s{ opts() };

    Run() { s.frames(3); }

    Pt at(const char* sel, float fx = 0.5f, float fy = 0.5f)
    {
        const dil::Rect r = s.find(sel).rect();
        return Pt{ r.x + r.w * fx, r.y + r.h * fy };
    }
    // What the page says, and its log emptied for the next step.
    std::string take()
    {
        const std::string st = s->fn_state();
        s.call_with([](C& c, const dil::Ctx& x) { c.fn_clear(x); });
        return st;
    }
};

const dil::PointerDevice kMouse = dil::PointerDevice::Mouse;

}   // namespace

// A button held by one finger is still what lies there for the next: the
// second finger pressed -- and, lifting, clicked -- whatever lay behind the
// button (the row behind a row's button). the controls take the point and
// ignore it.
DIL_TEST(Ctl1115Touch, a_second_finger_on_a_held_button_goes_nowhere)
{
    Run r;
    const Pt a = r.at("#b1"), a2 = r.at("#b1", 0.2f);

    // The second finger comes and goes while the first holds.
    r.s.press(1, a.x, a.y);
    r.s.press(2, a2.x, a2.y);
    r.s.release(2, a2.x, a2.y);
    DIL_EXPECT_COMPARE(r.take(), std::string("P0- sl:0- "));
    r.s.release(1, a.x, a.y);
    DIL_EXPECT_COMPARE(r.take(), std::string("-1- sl:0- 1r1t1c"));
    r.s.advance(700);

    // The first lifts first: its click, and the second's lift says nothing.
    r.s.press(1, a.x, a.y);
    r.s.press(2, a2.x, a2.y);
    r.s.release(1, a.x, a.y);
    DIL_EXPECT_COMPARE(r.take(), std::string("-0- sl:0- 1r1t1c"));
    r.s.release(2, a2.x, a2.y);
    DIL_EXPECT_COMPARE(r.take(), std::string("-0- sl:0- "));
}

// ...and so is a slider being dragged, and a dial: the second finger moves
// nothing and reaches nothing, and the first goes on dragging.
DIL_TEST(Ctl1115Touch, a_second_finger_on_a_dragged_slider_goes_nowhere)
{
    Run r;
    const Pt l1 = r.at("#sl", 0.25f), l2 = r.at("#sl", 0.75f), l3 = r.at("#sl", 0.5f);
    r.s.press(1, l1.x, l1.y);
    r.s.move(1, l3.x, l3.y);
    DIL_EXPECT_COMPARE(r.take(), std::string("-0- sl:50P m"));
    r.s.press(2, l2.x, l2.y);
    r.s.move(2, l1.x, l1.y);
    r.s.release(2, l1.x, l1.y);
    DIL_EXPECT_COMPARE(r.take(), std::string("-0- sl:50P "));
    r.s.move(1, l2.x, l2.y);
    r.s.release(1, l2.x, l2.y);
    const std::string end = r.take();
    DIL_EXPECT(end.find("[") == std::string::npos);
    DIL_EXPECT(end.find("P") == std::string::npos);
    DIL_EXPECT(end.find("m") != std::string::npos);

    const Pt d1 = r.at("#dl", 0.2f), d2 = r.at("#dl", 0.8f);
    r.s.press(1, d1.x, d1.y);
    r.s.press(2, d2.x, d2.y);
    r.s.release(2, d2.x, d2.y);
    r.s.release(1, d1.x, d1.y);
    DIL_EXPECT(r.take().find("[") == std::string::npos);
}

// What is not held is not covered: a finger each presses two buttons, and a
// second finger beside a held button taps what is there.
DIL_TEST(Ctl1115Touch, a_finger_each_still_presses_two_things)
{
    Run r;
    const Pt a = r.at("#b1"), b = r.at("#b2");
    r.s.press(1, a.x, a.y);
    r.s.press(2, b.x, b.y);
    DIL_EXPECT_COMPARE(r.take(), std::string("P0P sl:0- "));
    r.s.release(1, a.x, a.y);
    r.s.release(2, b.x, b.y);
    DIL_EXPECT_COMPARE(r.take(), std::string("-1- sl:0- 1r1t1c2r2c"));
    r.s.advance(700);

    r.s.press(1, a.x, a.y);
    r.s.press(2, 700.0f, 400.0f);
    r.s.release(2, 700.0f, 400.0f);
    DIL_EXPECT_COMPARE(r.take(), std::string("P1- sl:0- [p][c]"));
    r.s.release(1, a.x, a.y);
    DIL_EXPECT_COMPARE(r.take(), std::string("-0- sl:0- 1r1t1c"));
}

// The one thing under a busy area that still hears the second finger: a
// pinch, which gathers the first finger with it (two fingers on a canvas a
// MouseArea covers).
DIL_TEST(Ctl1115Touch, a_pinch_under_a_held_area_still_gets_its_second_finger)
{
    Run r;
    const Pt p1 = r.at("#canvas", 0.3f), p2 = r.at("#canvas", 0.7f);
    r.s.press(1, p1.x, p1.y);
    r.s.press(2, p2.x, p2.y);
    for (int i = 1; i <= 8; ++i)
    {
        r.s.move(1, p1.x - 6.0f * (float)i, p1.y);
        r.s.move(2, p2.x + 6.0f * (float)i, p2.y);
    }
    DIL_EXPECT(r.s->fn_pinching());
    r.s.release(1, p1.x - 48.0f, p1.y);
    r.s.release(2, p2.x + 48.0f, p2.y);
    const std::string end = r.take();
    DIL_EXPECT(end.find("Z") != std::string::npos);
    DIL_EXPECT(end.find("[") == std::string::npos);   // and the page behind heard none of it
}

// A press made two ways at once is one press: the mouse held and Space
// tapped clicked on Space's release and again on the mouse's, so a checkable
// button turned over twice, back to where it was. expected: the first release is
// the click and the other says canceled, or nothing.
DIL_TEST(Ctl1115Touch, space_and_the_pointer_together_are_one_click)
{
    Run r;
    const Pt a = r.at("#b1");
    r.s.call_with([](C& c, const dil::Ctx& x) { c.fn_focusOne(x); });

    r.s.press(0, a.x, a.y, kMouse);
    r.s.key_down(dil::keys::Key_Space, 0, " ");
    r.s.key_up(dil::keys::Key_Space, 0, " ");
    r.s.frames(2);
    DIL_EXPECT_COMPARE(r.take(), std::string("-1- sl:0- 1r1t1c"));
    r.s.release(0, a.x, a.y, kMouse);
    r.s.frames(2);
    DIL_EXPECT_COMPARE(r.take(), std::string("-1- sl:0- 1x"));
    r.s.advance(700);

    // The other way round: Space held, the mouse clicks, Space let go.
    r.s.key_down(dil::keys::Key_Space, 0, " ");
    r.s.press(0, a.x, a.y, kMouse);
    r.s.release(0, a.x, a.y, kMouse);
    r.s.frames(2);
    DIL_EXPECT_COMPARE(r.take(), std::string("-0- sl:0- 1r1t1c"));
    r.s.key_up(dil::keys::Key_Space, 0, " ");
    r.s.frames(2);
    DIL_EXPECT_COMPARE(r.take(), std::string("-0- sl:0- "));
    r.s.advance(700);

    // And the press after it is an ordinary one again.
    r.s.press(0, a.x, a.y, kMouse);
    r.s.release(0, a.x, a.y, kMouse);
    r.s.frames(2);
    DIL_EXPECT_COMPARE(r.take(), std::string("-1- sl:0- 1r1t1c"));
}

// A SwipeDelegate's row is as tall as the control: given a height, the row
// (and its background) stayed its own 48 dp at the top, with the list
// showing through below. Left alone it is still what it holds.
DIL_TEST(Ctl1115Touch, a_swipe_delegate_given_a_height_fills_it)
{
    Run r;
    const dil::Rect natural = r.s.find("#natural").rect(), natural_row = r.s.find("#natural ItemDelegate").rect();
    const dil::Rect tall = r.s.find("#tall").rect(), tall_in = r.s.find("#tallIn").rect();
    const dil::Rect given = r.s.find("#given").rect(), given_row = r.s.find("#given ItemDelegate").rect();
    DIL_EXPECT_COMPARE(natural.h, (float)ui::Theme::touchTarget());
    DIL_EXPECT_COMPARE(natural_row.h, natural.h);
    DIL_EXPECT_COMPARE(tall.h, 70.0f);       // as tall as what it was given to hold
    DIL_EXPECT_COMPARE(tall_in.h, 70.0f);
    DIL_EXPECT_COMPARE(given.h, 80.0f);
    DIL_EXPECT_COMPARE(given_row.h, 80.0f);
    DIL_EXPECT_COMPARE(given_row.y, given.y);
}

// A SpinBox's - and + are at its two ends however wide it is. In the plain
// look (Material's, here) the three sat together in the middle of a box given
// a width, and a tap on the box beside them went through to the page. Left
// to hug its content the box is the three and nothing more, as it was.
DIL_TEST(Ctl1115Touch, a_wide_spin_box_keeps_its_buttons_at_its_ends)
{
    Run r;
    const dil::Rect nat = r.s.find("#spinNatural").rect();
    const dil::Rect nat_down = r.s.find("#spinNatural Button:nth(0)").rect(), nat_up = r.s.find("#spinNatural Button:nth(1)").rect();
    const dil::Rect nat_field = r.s.find("#spinNatural TextInput").rect();
    DIL_EXPECT_COMPARE(nat_down.x, nat.x);
    DIL_EXPECT_COMPARE(nat_up.x + nat_up.w, nat.x + nat.w);
    DIL_EXPECT_COMPARE(nat.w, nat_down.w + nat_field.w + nat_up.w);
    DIL_EXPECT_COMPARE(nat_field.w, (float)ui::Theme::touchTarget());   // one digit: the least a number's room is

    const dil::Rect wide = r.s.find("#spinWide").rect();
    const dil::Rect down = r.s.find("#spinWide Button:nth(0)").rect(), up = r.s.find("#spinWide Button:nth(1)").rect();
    const dil::Rect field = r.s.find("#spinWide TextInput").rect();
    DIL_EXPECT_COMPARE(wide.w, 320.0f);
    DIL_EXPECT_COMPARE(down.x, wide.x);
    DIL_EXPECT_COMPARE(up.x + up.w, wide.x + wide.w);
    DIL_EXPECT_COMPARE(down.w, nat_down.w);                // the buttons are what they were
    DIL_EXPECT_COMPARE(field.x, down.x + down.w);          // and the number has the rest
    DIL_EXPECT_COMPARE(field.w, wide.w - down.w - up.w);

    // A tap just inside either end steps it, and none reaches the page.
    r.take();
    r.s.tap(wide.x + 6.0f, wide.y + wide.h * 0.5f);
    r.s.advance(700);
    DIL_EXPECT_COMPARE(r.s->fn_spun(), 4);
    r.s.tap(wide.x + wide.w - 6.0f, wide.y + wide.h * 0.5f);
    r.s.advance(700);
    DIL_EXPECT_COMPARE(r.s->fn_spun(), 5);
    DIL_EXPECT(r.take().find("[") == std::string::npos);
}

// Two windows, each with its tree: the pointers held are one table for all of
// them, and a cancel in one window (it lost the focus while it held a button,
// its popup shut) let go of what a finger held in the other -- "canceled" there
// and no click (review 2026-11-16). What the cancelled window held itself is
// still let go.
DIL_TEST(Ctl1115Touch, a_cancel_in_one_window_leaves_what_another_holds)
{
    Run a, b;
    const Pt p = a.at("#b2"), q = b.at("#b2");

    a.s.press(1, p.x, p.y);
    b.s.cancel_input();                    // nothing of b's is held
    a.s.frames(2);
    a.s.release(1, p.x, p.y);
    const std::string held = a.take();
    DIL_EXPECT(held.find("2c") != std::string::npos);   // "2x", and no click
    DIL_EXPECT(held.find("2x") == std::string::npos);
    a.s.advance(700);

    a.s.press(1, p.x, p.y);
    b.s.press(2, q.x, q.y);
    b.s.cancel_input();                    // b's own goes
    a.s.frames(2);
    a.s.release(1, p.x, p.y);
    b.s.release(2, q.x, q.y);
    const std::string sa = a.take(), sb = b.take();
    DIL_EXPECT(sa.find("2c") != std::string::npos && sa.find("2x") == std::string::npos);
    DIL_EXPECT(sb.find("2x") != std::string::npos && sb.find("2c") == std::string::npos);
}
