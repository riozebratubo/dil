// Dragging inside something scaled or turned (xform-drag-1111-probe.dil): a
// DragHandler's and a MouseArea's target, a PinchHandler's, and a Flickable,
// each moved by what the finger went in the coordinates of what holds it.
//
//   .\tests\runtime-input\xform-drag-1111-dtest.ps1
#include "xform-drag-1111-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdlib.h>

#include <string>

using dil::test::Screen;
using P = ui::XformDrag1111;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

bool about(double got, double want, double within = 0.6) { return fabs(got - want) <= within; }

std::string two(double x, double y) { return std::to_string(x) + ", " + std::to_string(y); }

} // namespace

DIL_TEST(XformDrag1111, a_drag_handler_in_a_scaled_parent_keeps_to_the_finger)
{
    Screen<P> s(opts());
    s.frames(4);
    const dil::PointerDevice m = dil::PointerDevice::Mouse;
    // Past the threshold first: the target follows from there.
    s.press(0, 80, 80, m);
    s.move(0, 90, 80, m);
    s.frames(2);
    s.move(0, 150, 100, m);   // 60 right and 20 down on screen
    s.frames(2);
    DIL_EXPECT2(about(s->ax(), 50.0) && about(s->ay(), 30.0),
                "a is at " + two(s->ax(), s->ay()) + "; want 50, 30 -- half the screen's 60, 20 (it was 80, 40)");
    s.release(0, 150, 100, m);
    s.frames(2);
}

DIL_TEST(XformDrag1111, a_mouse_areas_target_in_a_turned_parent_goes_with_the_finger)
{
    Screen<P> s(opts());
    s.frames(4);
    const dil::PointerDevice m = dil::PointerDevice::Mouse;
    s.press(0, 120, 470, m);
    s.move(0, 120, 480, m);
    s.frames(2);
    s.move(0, 120, 520, m);   // 40 down the screen: along the parent's x
    s.frames(2);
    DIL_EXPECT2(about(s->bx(), 120.0) && about(s->by(), 30.0),
                "b is at " + two(s->bx(), s->by()) + "; want 120, 30 (it was 80, 70: off sideways)");
    s.release(0, 120, 520, m);
    s.frames(2);
}

DIL_TEST(XformDrag1111, a_pinch_in_a_scaled_parent_moves_its_target_with_the_fingers)
{
    Screen<P> s(opts());
    s.frames(4);
    // p is at (240, 40)..(360, 160) on screen. Two fingers, both going 40
    // right and 20 down: no scale, no turn, the target carried along.
    const double x0 = s->px(), y0 = s->py();
    s.press(0, 270, 80);
    s.press(1, 330, 120);
    s.frames(2);
    for (int i = 1; i <= 8; ++i)
    {
        s.move(0, 270.0f + 5.0f * (float)i, 80.0f + 2.5f * (float)i);
        s.move(1, 330.0f + 5.0f * (float)i, 120.0f + 2.5f * (float)i);
    }
    s.frames(2);
    DIL_EXPECT2(about(s->px() - x0, 20.0, 1.5) && about(s->py() - y0, 10.0, 1.5),
                "p went " + two(s->px() - x0, s->py() - y0) + "; want 20, 10 -- half the screen's 40, 20");
    s.release(0, 310, 100);
    s.release(1, 370, 140);
    s.frames(2);
}

DIL_TEST(XformDrag1111, a_flickable_scrolls_along_its_own_axis)
{
    Screen<P> s(opts());
    s.frames(4);
    // The turned list: a finger going right goes up its content.
    s.press(0, 280, 470);
    for (int i = 1; i <= 10; ++i)
        s.move(0, 280.0f + 6.0f * (float)i, 470);
    DIL_EXPECT2(s->sideY() > 40.0 && s->sideY() <= 60.0,
                "the turned list is at " + std::to_string(s->sideY()) +
                    " after a finger went 60 along it; want 60 less the threshold (it was 0)");
    // Held still before letting go, so it is not thrown.
    s.frames(20);
    s.release(0, 340, 470);
    s.frames(4);

    // The list at half size: 40 up the screen is 80 of its own.
    s.press(1, 25, 390);
    for (int i = 1; i <= 10; ++i)
        s.move(1, 25, 390.0f - 4.0f * (float)i);
    DIL_EXPECT2(s->halfY() > 55.0 && s->halfY() <= 80.0,
                "the half-size list is at " + std::to_string(s->halfY()) +
                    " after a finger went 40 on screen; want about 64 to 80 (it was 28)");
    s.frames(20);
    s.release(1, 25, 350);
    s.frames(4);
}

DIL_TEST(XformDrag1111, a_pointer_is_told_in_the_items_own_coordinates)
{
    using Q = ui::XformPos1111;
    Screen<Q> s(opts());
    s.frames(4);
    const dil::PointerDevice m = dil::PointerDevice::Mouse;

    // The slider's middle on screen.
    s.press(0, 200, 80, m);
    s.frames(2);
    s.release(0, 200, 80, m);
    s.frames(3);
    DIL_EXPECT2(about(s->value(), 50.0, 3.0),
                "the slider pressed at its middle is at " + std::to_string(s->value()) + "; want 50 (it was 100)");

    // The area's middle on screen, then 20 right and 20 down.
    s.press(0, 140, 220, m);
    s.frames(2);
    DIL_EXPECT2(about(s->pressX(), 50.0) && about(s->pressY(), 30.0),
                "onPressed said " + two(s->pressX(), s->pressY()) + "; want 50, 30 (it was 120, 140)");
    s.move(0, 160, 240, m);
    s.frames(2);
    DIL_EXPECT2(about(s->mouseX(), 60.0) && about(s->mouseY(), 40.0),
                "mouseX, mouseY are " + two(s->mouseX(), s->mouseY()) + "; want 60, 40");
    s.release(0, 160, 240, m);
    s.frames(2);

    // The text: a click half as far along the line puts the cursor half as far.
    s.press(0, 300, 380, m);
    s.frames(2);
    s.release(0, 300, 380, m);
    s.frames(2);
    const int far = s->caret();
    s.press(0, 150, 380, m);
    s.frames(2);
    s.release(0, 150, 380, m);
    s.frames(2);
    const int near = s->caret();
    DIL_EXPECT2(far >= 4 && far < 26 && abs(near * 2 - far) <= 2,
                "the cursor after a click at 300 and at 150 on screen: " + std::to_string(far) + " and " +
                    std::to_string(near) + "; want the second half the first (they were 26 and 20)");
}

namespace {

// A point of the turned holder (200 x 200, turned about its top-left corner
// and put back on the screen), on the screen.
void on_screen(int turn, float x, float y, float& sx, float& sy)
{
    if (turn == 90)       { sx = 300.0f - y; sy = x; }
    else if (turn == 180) { sx = 200.0f - x; sy = 200.0f - y; }
    else                  { sx = x; sy = y; }
}

// A throw along the holder's own (dx, dy): let go while still moving.
template <class T>
void throw_in(Screen<T>& s, int turn, float x, float y, float dx, float dy)
{
    float sx = 0.0f, sy = 0.0f;
    on_screen(turn, x, y, sx, sy);
    s.press(0, sx, sy);
    for (int i = 1; i <= 6; ++i)
    {
        on_screen(turn, x + dx * (float)i / 6.0f, y + dy * (float)i / 6.0f, sx, sy);
        s.move(0, sx, sy);
    }
    s.release(0, sx, sy);
}

} // namespace

DIL_TEST(XformDrag1111, a_tumbler_thrown_in_a_turned_holder_turns)
{
    using T = ui::XformThrow1113;
    int rows[3] = { -1, -1, -1 };
    const int turns[3] = { 0, 90, 180 };
    for (int k = 0; k < 3; ++k)
    {
        dil::test::ScreenOptions o = opts();
        o.dt = 0.004f;
        Screen<T> s(o);
        s.frames(4);
        s.call_with([&](T& p, const dil::Ctx& c) { p.fn_set(c, turns[k]); });
        s.frames(6);
        // Down its own height by a row: the wheel goes back one, to the last row.
        throw_in(s, turns[k], 40.0f, 30.0f, 0.0f, 14.0f);
        s.idle(3000);
        s.frames(6);
        rows[k] = s->row();
    }
    DIL_EXPECT2(rows[0] != 0, "thrown as written it turns: row " + std::to_string(rows[0]));
    DIL_EXPECT_COMPARE(rows[1], rows[0]);   // 0: nothing of the screen's speed lay along the path
    DIL_EXPECT_COMPARE(rows[2], rows[0]);   // 0: thrown backwards, and snapped home
}

DIL_TEST(XformDrag1111, a_mouse_areas_velocity_is_in_its_own_axes)
{
    using T = ui::XformThrow1113;
    const int turns[3] = { 0, 90, 180 };
    for (int k = 0; k < 3; ++k)
    {
        dil::test::ScreenOptions o = opts();
        o.dt = 0.004f;
        Screen<T> s(o);
        s.frames(4);
        s.call_with([&](T& p, const dil::Ctx& c) { p.fn_set(c, turns[k]); });
        s.frames(6);
        // To the area's right, along its own x.
        throw_in(s, turns[k], 40.0f, 140.0f, 90.0f, 0.0f);
        s.frames(3);
        DIL_EXPECT2(s->vx() > 100.0 && fabs(s->vy()) < s->vx() * 0.2,
                    "turned " + std::to_string(turns[k]) + ": velocity " + two(s->vx(), s->vy()) +
                        "; want it along the area's own x");
    }
}
