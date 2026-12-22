// LargeTopAppBar.
//
//   .\tests\regress\dtest-run.ps1 -Dir mobile-1123 -Dil appbar-probe.dil -Cpp appbar_dtest.cpp [-Style x]
#include "appbar-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "mobile_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::AppbarProbe;
using S = Screen<P>;

namespace {
dil::test::ScreenOptions opts()
{
    mob::load_font();
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;
    return o;
}
std::string shot_path(const char* what)
{
    const char* st = getenv("MOB_SHOT_STYLE");
    std::string dir = __FILE__;
    size_t cut = dir.find_last_of("/\\");
    dir = cut == std::string::npos ? std::string(".") : dir.substr(0, cut);
    return dir + "/shots/" + (st ? st : "style") + "-" + what + ".png";
}
// A slow drag, held: no fling after it.
void drag(S& s, float x, float y0, float y1, int steps = 20, bool let_go = true)
{
    s.press(0, x, y0);
    for (int i = 1; i <= steps; ++i)
    {
        s.advance(16);
        s.move(0, x, y0 + (y1 - y0) * (float)i / (float)steps);
    }
    s.advance(300);   // still before letting go: no throw
    if (!let_go)
        return;
    s.release(0, x, y1);
    s.frames(3);
}
} // namespace

DIL_TEST(MobAppBar, trace_steps)
{
    S s(opts());
    s.frames(3);
    s.press(0, 200.0f, 400.0f);
    for (int i = 1; i <= 20; ++i)
    {
        s.advance(16);
        s.move(0, 200.0f, 400.0f - 2.0f * (float)i);
        printf("step %d finger %.0f barH %.1f listY %.1f\n", i, 400.0f - 2.0f * i, s->barH(), s->listY());
    }
    s.release(0, 200.0f, 380.0f);
}

DIL_TEST(MobAppBar, starts_expanded)
{
    S s(opts());
    s.frames(3);
    const float e = (float)s->barH();
    VERIFY(e > 80.0f);
    COMPARE((float)s->frac(), 0.0f);
}

DIL_TEST(MobAppBar, collapses_before_the_list_scrolls)
{
    S s(opts());
    s.frames(3);
    const float e = (float)s->barH();
    // Up 20 (10 past the touch slop), held: all of it to the bar, the list
    // stays at its top.
    drag(s, 200.0f, 400.0f, 380.0f, 20, false);
    VERIFY(fabsf((float)s->barH() - (e - 10.0f)) < 3.0f);
    VERIFY(fabsf((float)s->listY()) < 1.0f);
    // Let go under halfway, at the list's top: it settles open again.
    s.release(0, 200.0f, 380.0f);
    s.advance(400);
    COMPARE((float)s->barH(), e);
    // A long way up: the bar collapsed, the rest scrolled the list.
    drag(s, 200.0f, 500.0f, 200.0f);
    printf("after 300: barH %.1f listY %.1f frac %.2f\n", s->barH(), s->listY(), s->frac());
    VERIFY(s->frac() > 0.99);
    VERIFY(s->listY() > 150.0);
    // Down while the list is away from its top: the bar stays collapsed.
    const float collapsed = (float)s->barH();
    drag(s, 200.0f, 200.0f, 300.0f);
    COMPARE((float)s->barH(), collapsed);
}

DIL_TEST(MobAppBar, enter_always_comes_back_on_any_scroll_down)
{
    S s(opts());
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_setBehavior(c, "enterAlways"); });
    s.frames(3);
    const float e = (float)s->barH();
    drag(s, 200.0f, 550.0f, 150.0f);
    printf("enterAlways up: barH %.1f listY %.1f\n", s->barH(), s->listY());
    VERIFY(s->barH() < 1.0);
    // Down 130 (120 past the slop): most of the way back, it settles shown.
    drag(s, 200.0f, 200.0f, 330.0f);
    s.advance(400);
    printf("enterAlways down: barH %.1f listY %.1f\n", s->barH(), s->listY());
    COMPARE((float)s->barH(), e);
    VERIFY(s->listY() > 100.0);   // the list did not go back to its top
    (void)e;
}

DIL_TEST(MobAppBar, pinned_never_moves)
{
    S s(opts());
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_setBehavior(c, "pinned"); });
    s.frames(3);
    const float e = (float)s->barH();
    drag(s, 200.0f, 500.0f, 200.0f);
    COMPARE((float)s->barH(), e);
    VERIFY(s->listY() > 250.0);
}

DIL_TEST(MobAppBar, picture)
{
    S s(opts());
    s.frames(3);
    (void)s.grab().matches(shot_path("appbar-expanded"));
    drag(s, 200.0f, 400.0f, 350.0f);
    s.advance(400);
    (void)s.grab().matches(shot_path("appbar-half"));
}
