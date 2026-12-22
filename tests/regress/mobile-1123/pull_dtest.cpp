// Pull to refresh.
//
//   .\tests\regress\dtest-run.ps1 -Dir mobile-1123 -Dil pull-probe.dil -Cpp pull_dtest.cpp [-Style x]
#include "pull-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "mobile_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::PullProbe;
using S = Screen<P>;

namespace {
dil::test::ScreenOptions opts()
{
    mob::load_font();
    dil::test::ScreenOptions o;
    o.width  = 800.0f;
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
void pull(S& s, float x, float dy, bool let_go = true)
{
    s.press(0, x, 100.0f);
    const int steps = 25;
    for (int i = 1; i <= steps; ++i)
    {
        s.advance(16);
        s.move(0, x, 100.0f + dy * (float)i / (float)steps);
    }
    s.advance(200);
    if (!let_go)
        return;
    s.release(0, x, 100.0f + dy);
    s.frames(3);
}
} // namespace

DIL_TEST(MobPull, short_pull_does_not_refresh)
{
    S s(opts());
    s.frames(3);
    pull(s, 200.0f, 60.0f);
    COMPARE(s->refreshesA(), 0);
    s.advance(600);
    COMPARE((float)s->pullA(), 0.0f);
}

DIL_TEST(MobPull, long_pull_refreshes_and_holds)
{
    S s(opts());
    s.frames(3);
    pull(s, 200.0f, 300.0f, false);
    printf("held: pullA %.1f listY %.1f\n", s->pullA(), s->listAY());
    VERIFY(s->pullA() > 60.0);
    s.release(0, 200.0f, 400.0f);
    s.frames(3);
    COMPARE(s->refreshesA(), 1);
    s.advance(600);
    printf("refreshing: pullA %.1f listY %.1f\n", s->pullA(), s->listAY());
    VERIFY(s->pullA() > 30.0);   // held out while refreshing
    (void)s.grab().matches(shot_path("pull-refreshing"));
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_doneA(c); });
    s.advance(800);
    COMPARE((float)s->pullA(), 0.0f);
    COMPARE((float)s->listAY(), 0.0f);
}

DIL_TEST(MobPull, wrapper_refreshes)
{
    S s(opts());
    s.frames(3);
    pull(s, 600.0f, 300.0f);
    COMPARE(s->refreshesB(), 1);
    s.advance(600);
    VERIFY(s->pullB() > 30.0);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_doneB(c); });
    s.advance(800);
    COMPARE((float)s->pullB(), 0.0f);
}

DIL_TEST(MobPull, pull_mid_list_scrolls)
{
    S s(opts());
    s.frames(3);
    // Up first, then down: a list away from its top scrolls, no pull.
    s.press(0, 200.0f, 500.0f);
    for (int i = 1; i <= 20; ++i)
    {
        s.advance(16);
        s.move(0, 200.0f, 500.0f - 15.0f * (float)i);
    }
    s.advance(200);
    s.release(0, 200.0f, 200.0f);
    s.frames(3);
    const float y = (float)s->listAY();
    VERIFY(y > 200.0f);
    pull(s, 200.0f, 100.0f);
    COMPARE((float)s->pullA(), 0.0f);
    COMPARE(s->refreshesA(), 0);
}
