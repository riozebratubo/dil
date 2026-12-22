// NavigationBar, NavigationRail, NavigationSuite.
//
//   .\tests\regress\dtest-run.ps1 -Dir mobile-1123 -Dil nav-probe.dil -Cpp nav_dtest.cpp [-Style x]
#include "nav-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "mobile_font.h"

#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::NavProbe;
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
} // namespace

DIL_TEST(MobNav, bar_counts_and_shares_width)
{
    S s(opts());
    s.frames(3);
    COMPARE(s->barCount(), 4);
    COMPARE(s->barIndex(), 0);
    VERIFY(s->b0On());
    VERIFY(!s->b0Rail());
    COMPARE((float)s->b1Width(), 100.0f);
    VERIFY(s->barHeight() > 40.0);
}

DIL_TEST(MobNav, tap_moves_current)
{
    S s(opts());
    s.frames(3);
    // The third item: 200..300 across, the bar's bottom 200.
    s.tap(250.0f, 200.0f - (float)s->barHeight() * 0.5f);
    s.frames(3);
    COMPARE(s->barIndex(), 2);
    VERIFY(s->b2On());
    VERIFY(!s->b0On());
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_setBarIndex(c, 1); });
    s.frames(3);
    VERIFY(!s->b2On());
}

DIL_TEST(MobNav, rail_and_suite_switch)
{
    S s(opts());
    s.frames(3);
    COMPARE(s->railCount(), 3);
    VERIFY(s->railWidth() > 40.0);
    VERIFY(!s->suiteRail());
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_setSuiteWidth(c, 700.0); });
    s.frames(3);
    VERIFY(s->suiteRail());
}

DIL_TEST(MobNav, picture)
{
    S s(opts());
    s.frames(3);
    s.advance(400);
    (void)s.grab().matches(shot_path("nav"));
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_setSuiteWidth(c, 700.0); });
    s.frames(3);
    s.advance(400);
    (void)s.grab().matches(shot_path("nav-suite-rail"));
}
