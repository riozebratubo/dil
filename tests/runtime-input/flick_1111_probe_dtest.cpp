// A Flickable and what is inside it
// (flick-1111-probe.dil): a MouseArea dragging its target keeps the gesture,
// and a plain wheel over a sideways row belongs to the page around it. Each
// expectation is what is expected in the comparison of 2026-11-11g; the
// comment beside a check is what DIL said before.
//
//   .\tests\runtime-input\flick-1111-dtest.ps1
#include "flick-1111-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;
    return o;
}

// A finger from (x, y) by (dx, dy) in `steps` moves, held still before it
// lifts so nothing is thrown.
template <class T>
void drag(Screen<T>& s, float x, float y, float dx, float dy, int steps, bool lift = true)
{
    s.press(0, x, y);
    for (int i = 1; i <= steps; ++i)
        s.move(0, x + dx * (float)i / (float)steps, y + dy * (float)i / (float)steps);
    if (!lift)
        return;
    s.idle(200);
    s.frame();
    s.release(0, x + dx, y + dy);
    s.frames(3);
}

} // namespace

DIL_TEST(Flick1111, an_area_dragging_its_target_keeps_the_gesture_from_the_list)
{
    using P = ui::Flick1111Drag;
    Screen<P> s(opts());
    s.frames(3);

    // Straight up, along the list's own axis: the target goes, the list stays.
    drag(s, 100.0f, 250.0f, 0.0f, -90.0f, 6, false);
    DIL_EXPECT(s->freeDrag());                         // false: the list took it
    DIL_EXPECT_COMPARE(s->cy(), 0.0);
    // From where the drag was recognised (drag.smoothed): the first 15 of the 90.
    DIL_EXPECT2(fabs(s->ty() + 75.0) < 0.5, "the target is at y " + std::to_string(s->ty()) + "; want -75 (it was 0)");
    s.release(0, 100.0f, 160.0f);
    s.frames(3);
    DIL_EXPECT_COMPARE(s->log(), std::string(""));     // "free-canceled "

    // Each move a few pixels, so the threshold is passed on a move of its own.
    drag(s, 100.0f, 250.0f, 30.0f, 60.0f, 15, false);
    DIL_EXPECT(s->freeDrag());
    DIL_EXPECT_COMPARE(s->cy(), 0.0);
    s.release(0, 130.0f, 310.0f);
    s.frames(3);
}

DIL_TEST(Flick1111, a_move_across_the_drags_axis_is_still_the_lists)
{
    using P = ui::Flick1111Drag;
    Screen<P> s(opts());
    s.frames(3);

    // The knob only goes sideways; a finger going down on it scrolls the list.
    drag(s, 100.0f, 400.0f, 0.0f, -90.0f, 6);
    DIL_EXPECT(s->cy() > 60.0);
    DIL_EXPECT_COMPARE(s->sx(), 0.0);
    DIL_EXPECT_COMPARE(s->log(), std::string("side-canceled "));

    // Sideways it is the knob's, and stays so when the finger then drifts
    // further down than it went across.
    const double at = s->cy();
    s.press(0, 100.0f, 400.0f - (float)at);
    for (int i = 1; i <= 4; ++i)
        s.move(0, 100.0f + 5.0f * (float)i, 400.0f - (float)at);
    DIL_EXPECT(s->sideDrag());
    for (int i = 1; i <= 8; ++i)
        s.move(0, 120.0f, 400.0f - (float)at + 5.0f * (float)i);
    DIL_EXPECT(s->sideDrag());                         // false: the list took it once it went down
    DIL_EXPECT_COMPARE(s->cy(), at);
    DIL_EXPECT2(fabs(s->sx() - 10.0) < 0.5, "the knob is at x " + std::to_string(s->sx()) + "; want 10");
    s.release(0, 120.0f, 440.0f - (float)at);
    s.frames(3);
}

DIL_TEST(Flick1111, a_plain_wheel_over_a_sideways_row_scrolls_the_page_around_it)
{
    using P = ui::Flick1111Wheel;
    Screen<P> s(opts());
    s.frames(3);

    // Over the row, a notch towards the user.
    s.wheel(200.0f, 150.0f, 0.0f, -1.0f);
    s.frames(3);
    DIL_EXPECT(s->pageY() > 1.0);                      // 0: the row went sideways instead
    DIL_EXPECT_COMPARE(s->rowX(), 0.0);

    // A wheel turned sideways is the row's.
    s.wheel(200.0f, 150.0f - (float)s->pageY(), 1.0f, 0.0f);
    s.frames(3);
    DIL_EXPECT(s->rowX() != 0.0);

    // With nothing vertical around it, a row still turns a plain wheel.
    s.wheel(200.0f, 480.0f, 0.0f, -1.0f);
    s.frames(3);
    DIL_EXPECT(s->aloneX() > 1.0);
}
