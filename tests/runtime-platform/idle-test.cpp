// Drives DIL v11's idle screen, tests\runtime-platform\idle-test.dil: what a
// host that draws only when DIL asks would actually draw.
//
//   tests\runtime-platform\controls-test.ps1 -Name idle-test
//
// Each frame takes what the last one asked for (dil::take_frame_wants()) and
// counts the frames a listening host would have drawn: `next` is "as soon as
// you can", `at` is "by this time", and neither is "nothing until something
// happens".
#include "idle-test.dil.h"

#include <stdio.h>

#include <string>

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

double g_now = 0.0;

// One frame, and what it asked of the next.
dil::FrameWants frame(ui::IdleTest& s, double dt = 0.016)
{
    g_now += dt;
    dil::set_frame_time((float)dt, g_now);
    dil::set_display(dil::Rect{ 0.0f, 0.0f, 400.0f, 800.0f });
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 800.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
    return dil::take_frame_wants();
}

// Frames a host would draw over `seconds`, at 60 Hz at most: it draws when the
// last frame asked for the next one, or when the time it asked for has come.
int drawn_over(ui::IdleTest& s, double seconds)
{
    dil::FrameWants w = frame(s);
    int   drawn = 0;
    const double until = g_now + seconds;
    while (g_now < until)
    {
        const bool due = w.next || w.at <= g_now + 0.016;
        if (!due)
        {
            g_now += 0.016;   // the host is asleep; nothing runs
            continue;
        }
        w = frame(s);
        ++drawn;
    }
    return drawn;
}

} // namespace

int main()
{
    ui::IdleTest s;

    // Settling: the first frames build and lay out the screen.
    for (int i = 0; i < 10; ++i)
        frame(s);

    check(drawn_over(s, 2.0) == 0, "a settled screen draws nothing over two seconds");

    // A timer wants a frame per tick and nothing in between.
    s.set_page(0);
    frame(s);
    s.set_beating(true);
    // Two frames a tick: the one the timer asked for, and the one that shows
    // what its handler wrote. Ten ticks in two seconds, so about twenty.
    const int with_timer = drawn_over(s, 2.0);
    check(with_timer >= 8 && with_timer <= 24,
          "a 200 ms timer draws about twenty frames in two seconds, not 120 (drew " +
              std::to_string(with_timer) + ")");
    s.set_beating(false);
    frame(s);
    check(drawn_over(s, 1.0) == 0, "a stopped timer draws nothing again");

    // The page with the list and the animation, shown: it animates, so it
    // draws every frame it can.
    s.set_page(1);
    const int animating = drawn_over(s, 1.0);
    check(animating > 50, "an animating page draws every frame (drew " +
                              std::to_string(animating) + ")");

    // Hidden again: the animation stops with its `running` binding, the list
    // is still there, and nothing should ask for anything.
    s.set_page(0);
    for (int i = 0; i < 5; ++i)
        frame(s);
    const int hidden = drawn_over(s, 2.0);
    check(hidden == 0, "a page nobody sees draws nothing (drew " + std::to_string(hidden) + ")");

    printf("%d/%d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
