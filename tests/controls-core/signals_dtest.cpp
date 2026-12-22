// signals-test.dil driven through dil::test::Screen<T>
// instead of signals-test.cpp's hand-rolled frame(). Same screen, same
// checks, at the same scale (1.0, so a dp is a px) and frame step (16 ms).
//
//   .\tests\controls-core\signals-dtest.ps1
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

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    return o;
}

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

void num(double got, double want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

} // namespace

DIL_TEST(Signals, all)
{
    Screen<ui::SignalsTest> s(opts());
    s.frames(6);

    // The margin before the first row and the one after the last.
    dil::ListView& list = s->n_list_;
    const dil::Item* first = list.item_at_index(0);
    check(first != nullptr, "the first row exists");
    if (first)
        num(first->frame.y, 10.0, "the first row starts below the top margin");
    num(s->contentMoves(), 0, "nothing has moved yet");

    // A drag up that lets go at speed: the content moves, is dragged, then
    // flicked, and comes to rest.
    s.press(1, 100.0f, 150.0f);
    for (int i = 1; i <= 6; ++i)
        s.move(1, 100.0f, 150.0f - 20.0f * (float)i);
    num(s->dragStarts(), 1, "a drag started");
    num(s->moveStarts(), 1, "a movement started");
    check(s->contentMoves() > 0, "the content moved");
    num(s->dragEnds(), 0, "the finger is still down");
    s.release(1, 100.0f, 30.0f);
    num(s->dragEnds(), 1, "the drag ended");
    num(s->flickStarts(), 1, "the throw started a flick");
    for (int i = 0; i < 400 && s->moveEnds() == 0; ++i)
        s.frame();
    num(s->flickEnds(), 1, "the flick ended");
    num(s->moveEnds(), 1, "the movement ended");
    num(s->moveStarts(), 1, "still the one movement");
    num(s->dragStarts(), 1, "still the one drag");

    // Two fingers on the pad: active, then a scale that is not one.
    num(s->pinchStates(), 0, "the pinch has not begun");
    s.press(2, 260.0f, 100.0f);
    s.press(3, 340.0f, 100.0f);
    for (int i = 1; i <= 6; ++i)
    {
        s.move(2, 260.0f - 5.0f * (float)i, 100.0f);
        s.move(3, 340.0f + 5.0f * (float)i, 100.0f);
    }
    check(s->pinchStates() >= 1, "the pinch became active");
    check(s->pinched() > 1.2, "the pinch reports a scale above one (" + std::to_string(s->pinched()) + ")");
    s.release(2, 230.0f, 100.0f);
    s.release(3, 370.0f, 100.0f);
    check(s->pinchStates() >= 2, "the pinch let go");

    // A dialog asked to show, and one sent away, and one that a press outside
    // takes down.
    num(s->shows(), 0, "no dialog yet");
    s->set_want(true);
    s.frames(3);
    num(s->shows(), 1, "about to show");
    num(s->hides(), 0, "not about to hide");
    s->set_want(false);
    s.frames(3);
    num(s->hides(), 1, "about to hide");
    s->set_want(true);
    s.frames(3);
    num(s->shows(), 2, "shown again");
    s.press(4, 4.0f, 290.0f);
    s.release(4, 4.0f, 290.0f);
    num(s->hides(), 2, "a press outside says it is about to hide");
}
