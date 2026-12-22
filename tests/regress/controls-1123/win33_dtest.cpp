// Controls review 33 (2026-11-23), finding 8: the mobile controls keep clear
// of the system's bars in an edge-to-edge window.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1123 -Dil win33-probe.dil -Cpp win33_dtest.cpp [-Style x]
#include "win33-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_screen.h"
#include "../mobile-1123/mobile_font.h"

#include <math.h>
#include <stdio.h>
#include <string>

using dil::test::Screen;
using P = ui::Win33Probe;
using S = Screen<P>;

namespace {
dil::test::ScreenOptions opts()
{
    mob::load_font();
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 800.0f;
    o.scale  = 1.0f;
    return o;
}
std::string rs(const dil::Rect& r)
{
    char b[96];
    snprintf(b, sizeof b, "(%.1f, %.1f, %.1f x %.1f)", r.x, r.y, r.w, r.h);
    return b;
}
} // namespace

DIL_TEST(Review33Win, bars_and_sheet_keep_clear)
{
    S s(opts());
    dil::platform::set_edge_to_edge(true);
    dil::screen::set_insets(0.0f, 24.0f, 0.0f, 48.0f);
    s.settle();
    COMPARE((float)s->navSafe(), 48.0f);
    COMPARE((float)s->barSafe(), 24.0f);

    // The navigation bar's items stand above the 48 dp navigation bar.
    const dil::Rect item = s.find("#navA").rect();
    printf("nav item %s\n", rs(item).c_str());
    VERIFY(item.y + item.h <= 800.0f - 48.0f + 0.5f);
    // The bar reaches the screen's foot (its colour under the system's bar).
    const dil::Rect navR = s.find("#nav").rect();
    VERIFY(navR.y + navR.h >= 800.0f - 0.5f);

    // The top bar's own content starts under the 24 dp status bar.
    const dil::Rect bar = s.find("#topBar").rect();
    printf("top bar %s\n", rs(bar).c_str());
    VERIFY(bar.y <= 0.5f);
    VERIFY(fabsf(bar.h - (float)s->barH()) < 0.5f);
    const dil::Rect row = s.find("#topBar/topRow").rect();
    printf("top row %s\n", rs(row).c_str());
    VERIFY(row.y >= 24.0f - 0.5f);

    // The sheet's peek stands 96 dp over the navigation bar; its room starts
    // under the status bar.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openSheet(c); });
    s.advance(500);
    printf("sheet peek %.1f max %.1f\n", s->sheetH(), s->sheetMax());
    COMPARE((float)s->sheetH(), 96.0f + 48.0f);
    VERIFY(s->sheetMax() <= 800.0 - 24.0 + 0.5);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_sheetFull(c); });
    s.advance(500);
    // Its content's foot is above the navigation bar.
    const dil::Rect fill = s.find("#sheet/contentHolder").rect();
    printf("sheet content %s\n", rs(fill).c_str());
    VERIFY(fill.y + fill.h <= 800.0f - 48.0f + 0.5f);
    VERIFY(fill.y >= 24.0f);
    dil::screen::set_insets(0.0f, 0.0f, 0.0f, 0.0f);
    dil::platform::set_edge_to_edge(false);
}
