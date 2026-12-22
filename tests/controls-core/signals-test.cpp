// Drives tests\controls-core\signals-test.dil frame by frame: what a list says as its
// content moves, and a pinch and a dialog say through their signals.
//
//   tests\controls-core\screen-test.ps1 -Name signals-test
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 16 ms apart.
#include <stdio.h>

#include <memory>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <functional>

// The screen's elements are its own; this looks at one of them.
#define private public
#include "signals-test.dil.h"
#include "theme.dil.h"
#undef private
#include "dil/runtime/dil_view.h"

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

void num(double got, double want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::SignalsTest& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

void frames(ui::SignalsTest& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(s);
}

} // namespace

int main()
{
    ui::SignalsTest s;
    frames(s, 6);

    // The margin before the first row and the one after the last.
    dil::ListView& list = s.n_list_;
    const dil::Item* first = list.item_at_index(0);
    check(first != nullptr, "the first row exists");
    if (first)
        num(first->frame.y, 10.0, "the first row starts below the top margin");
    num(s.contentMoves(), 0, "nothing has moved yet");

    // A drag up that lets go at speed: the content moves, is dragged, then
    // flicked, and comes to rest.
    dil::input::press(1, 100.0f, 150.0f, g_now);
    frames(s, 2);
    for (int i = 1; i <= 6; ++i)
    {
        dil::input::move(1, 100.0f, 150.0f - 20.0f * (float)i, g_now);
        frames(s, 1);
    }
    num(s.dragStarts(), 1, "a drag started");
    num(s.moveStarts(), 1, "a movement started");
    check(s.contentMoves() > 0, "the content moved");
    num(s.dragEnds(), 0, "the finger is still down");
    dil::input::release(1, 100.0f, 30.0f, g_now);
    frames(s, 2);
    num(s.dragEnds(), 1, "the drag ended");
    num(s.flickStarts(), 1, "the throw started a flick");
    for (int i = 0; i < 400 && s.moveEnds() == 0; ++i)
        frame(s);
    num(s.flickEnds(), 1, "the flick ended");
    num(s.moveEnds(), 1, "the movement ended");
    num(s.moveStarts(), 1, "still the one movement");
    num(s.dragStarts(), 1, "still the one drag");

    // Two fingers on the pad: active, then a scale that is not one.
    num(s.pinchStates(), 0, "the pinch has not begun");
    dil::input::press(2, 260.0f, 100.0f, g_now);
    dil::input::press(3, 340.0f, 100.0f, g_now);
    frames(s, 2);
    for (int i = 1; i <= 6; ++i)
    {
        dil::input::move(2, 260.0f - 5.0f * (float)i, 100.0f, g_now);
        dil::input::move(3, 340.0f + 5.0f * (float)i, 100.0f, g_now);
        frames(s, 1);
    }
    check(s.pinchStates() >= 1, "the pinch became active");
    check(s.pinched() > 1.2, "the pinch reports a scale above one (" + std::to_string(s.pinched()) + ")");
    dil::input::release(2, 230.0f, 100.0f, g_now);
    dil::input::release(3, 370.0f, 100.0f, g_now);
    frames(s, 2);
    check(s.pinchStates() >= 2, "the pinch let go");

    // A dialog asked to show, and one sent away, and one that a press outside
    // takes down.
    num(s.shows(), 0, "no dialog yet");
    s.set_want(true);
    frames(s, 3);
    num(s.shows(), 1, "about to show");
    num(s.hides(), 0, "not about to hide");
    s.set_want(false);
    frames(s, 3);
    num(s.hides(), 1, "about to hide");
    s.set_want(true);
    frames(s, 3);
    num(s.shows(), 2, "shown again");
    dil::input::press(4, 4.0f, 290.0f, g_now);
    frames(s, 1);
    dil::input::release(4, 4.0f, 290.0f, g_now);
    frames(s, 3);
    num(s.hides(), 2, "a press outside says it is about to hide");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
