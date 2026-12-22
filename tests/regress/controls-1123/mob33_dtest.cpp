// Controls review 33 (2026-11-23): BottomSheet, LargeTopAppBar,
// AutocompleteField and PullToRefresh fixes.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1123 -Dil mob33-probe.dil -Cpp mob33_dtest.cpp [-Style x]
#include "mob33-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "../mobile-1123/mobile_font.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::Mob33Probe;
using S = Screen<P>;
namespace K = dil::keys;

namespace {
dil::test::ScreenOptions opts()
{
    mob::load_font();
    dil::test::ScreenOptions o;
    o.width  = 1200.0f;
    o.height = 800.0f;
    o.scale  = 1.0f;
    return o;
}
void drag(S& s, float x, float y0, float y1, bool slow = true)
{
    s.press(0, x, y0);
    const int steps = 20;
    for (int i = 1; i <= steps; ++i)
    {
        s.advance(16);
        s.move(0, x, y0 + (y1 - y0) * (float)i / (float)steps);
    }
    if (slow)
        s.advance(300);
    s.release(0, x, y1);
    s.frames(3);
}
template <class F>
void call(S& s, F fn)
{
    s.call_with(fn);
    s.frames(2);
}
} // namespace

// Finding 3: the app scrolling the list moves neither the bar nor the list's
// landing place.
DIL_TEST(Review33Mob, bar_leaves_app_scrolls_alone)
{
    S s(opts());
    s.frames(3);
    call(s, [](P& p, const dil::Ctx& c) { p.fn_list1To(c, 20); });
    s.frames(3);
    printf("bar1 offset %.1f list1 %.1f\n", s->bar1Off(), s->list1Y());
    COMPARE((float)s->bar1Off(), 0.0f);
    COMPARE((float)s->list1Y(), 960.0f);
}

// Finding 9: a list that stops at its bounds still grows the bar back.
DIL_TEST(Review33Mob, stop_at_bounds_list_grows_bar_back)
{
    S s(opts());
    s.frames(3);
    drag(s, 450.0f, 700.0f, 300.0f);
    s.advance(600);
    printf("after up: bar2 %.1f / %.1f list2 %.1f\n", s->bar2Off(), s->bar2Range(), s->list2Y());
    VERIFY(fabsf((float)(s->bar2Off() - s->bar2Range())) < 1.0f);
    drag(s, 450.0f, 300.0f, 750.0f);
    s.advance(600);
    printf("after down: bar2 %.1f list2 %.1f\n", s->bar2Off(), s->list2Y());
    VERIFY(s->bar2Off() < 1.0);
    COMPARE((float)s->list2Y(), 0.0f);
}

// Finding 11: an enterAlways bar stays away while its list springs back from
// past its end.
DIL_TEST(Review33Mob, enter_always_stays_away_at_the_end)
{
    S s(opts());
    s.frames(3);
    for (int i = 0; i < 4; ++i)
    {
        drag(s, 750.0f, 700.0f, 150.0f);
        s.advance(800);
    }
    printf("at the end: bar3 %.1f / %.1f list3 %.1f\n", s->bar3Off(), s->bar3Range(), s->list3Y());
    VERIFY(fabsf((float)(s->bar3Off() - s->bar3Range())) < 1.0f);
    // Pulled past the end and let go: it springs back; the bar stays away.
    drag(s, 750.0f, 600.0f, 300.0f);
    s.advance(1500);
    printf("after the spring: bar3 %.1f list3 %.1f\n", s->bar3Off(), s->list3Y());
    VERIFY(fabsf((float)(s->bar3Off() - s->bar3Range())) < 1.0f);
}

// Finding 1: close() from code shuts a sheet that is not dismissible.
DIL_TEST(Review33Mob, close_shuts_a_non_dismissible_sheet)
{
    S s(opts());
    s.frames(3);
    call(s, [](P& p, const dil::Ctx& c) { p.fn_openA(c); });
    s.advance(500);
    VERIFY(s->aH() > 100.0);
    call(s, [](P& p, const dil::Ctx& c) { p.fn_closeA(c); });
    s.advance(500);
    COMPARE((float)s->aH(), 0.0f);
    COMPARE(s->aDetent(), -1);
}

// Finding 3: the app scrolling a sheet's list leaves the sheet where it is.
DIL_TEST(Review33Mob, sheet_leaves_app_scrolls_alone)
{
    S s(opts());
    s.frames(3);
    call(s, [](P& p, const dil::Ctx& c) { p.fn_openA(c); });
    s.advance(500);
    const float half = (float)s->aH();
    call(s, [](P& p, const dil::Ctx& c) { p.fn_listATo(c, 30); });
    s.advance(300);
    printf("sheet %.1f (half %.1f) list %.1f\n", s->aH(), half, s->aListY());
    COMPARE((float)s->aH(), half);
    COMPARE((float)s->aListY(), 1440.0f);
}

// Finding 9: a sheet's list that stops at its bounds lowers the sheet.
DIL_TEST(Review33Mob, stop_at_bounds_list_lowers_sheet)
{
    S s(opts());
    s.frames(3);
    call(s, [](P& p, const dil::Ctx& c) { p.fn_openBFull(c); });
    s.advance(600);
    const float full = (float)s->bH();
    drag(s, 600.0f, 300.0f, 650.0f);
    s.advance(600);
    printf("sheet B %.1f -> %.1f, list %.1f\n", full, s->bH(), s->bListY());
    VERIFY(s->bH() < full - 50.0);
    COMPARE((float)s->bListY(), 0.0f);
}

// Finding 16: a list that comes while the sheet is up is found; one that
// goes is let go of (no read of freed memory).
DIL_TEST(Review33Mob, sheet_list_comes_and_goes)
{
    S s(opts());
    s.frames(3);
    call(s, [](P& p, const dil::Ctx& c) { p.fn_openC(c); });
    s.advance(500);
    VERIFY(!s->cHasList());
    call(s, [](P& p, const dil::Ctx& c) { p.fn_sheetList(c, true); });
    s.advance(600);
    VERIFY(s->cHasList());
    call(s, [](P& p, const dil::Ctx& c) { p.fn_sheetList(c, false); });
    s.advance(100);
    VERIFY(!s->cHasList());
    call(s, [](P& p, const dil::Ctx& c) { p.fn_sheetList(c, true); });
    s.advance(600);
    VERIFY(s->cHasList());
    // The new list hands its drag over: up raises the sheet.
    const float half = (float)s->cH();
    drag(s, 600.0f, 700.0f, 300.0f);
    s.advance(600);
    VERIFY(s->cH() > half + 100.0);
}

// Finding 14: thousands of matches, a handful of rows made; narrowing looks
// among the last matches and finds the same as a full pass.
DIL_TEST(Review33Mob, autocomplete_rows_virtual)
{
    S s(opts());
    s.frames(3);
    call(s, [](P& p, const dil::Ctx& c) { p.fn_focusAc(c); });
    s.type("1");
    // One letter: the list opens at once (it waited for a second one).
    s.frames(3);
    int want1 = 0, want12 = 0;
    for (int i = 0; i < 5000; ++i)
    {
        const std::string t = "city " + std::to_string(i);
        want1 += t.find("1") != std::string::npos;
        want12 += t.find("12") != std::string::npos;
    }
    COMPARE(s->acCount(), want1);
    VERIFY(s->acOpen());
    const size_t rows = s.find_all("ItemDelegate").size();
    printf("matches %d, delegates made %zu\n", s->acCount(), rows);
    VERIFY(rows < 40);
    {
        const char* st = getenv("MOB_SHOT_STYLE");
        std::string dir = __FILE__;
        dir = dir.substr(0, dir.find_last_of("/\\"));
        (void)s.grab().matches(dir + "/shots/" + (st ? st : "style") + "-autocomplete.png");
    }
    // Narrowed: looked for among the last matches, the same as a full pass.
    s.type("2");
    s.frames(3);
    COMPARE(s->acCount(), want12);
    // "City" lowered once: an upper-case search finds the same.
    s.key(K::Key_A, K::ControlModifier);
    s.type("CITY 49");
    s.frames(3);
    COMPARE(s->acCount(), 111);   // 49, 490..499, 4900..4999
    // The rows are live: Down lights the first, a tap on the second takes it.
    s.key(K::Key_Down);
    s.frames(2);
    COMPARE(s->acLit(), 0);
    const dil::Rect f = s.find("#ac").rect();
    // The popup: 4 dp under the field, its padding, then rows of rowHeight.
    s.tap(f.x + 60.0f, f.y + f.h + 4.0f + (float)s->acPad() + (float)s->acRowH() * 1.5f);
    s.frames(3);
    printf("tapped row: '%s'\n", s->acText().c_str());
    COMPARE(s->acText(), std::string("City 490"));
    VERIFY(!s->acOpen());
}

// Finding 13: Up with no list goes on to what is around.
DIL_TEST(Review33Mob, autocomplete_up_passes_on_when_shut)
{
    S s(opts());
    s.frames(3);
    call(s, [](P& p, const dil::Ctx& c) { p.fn_focusAc(c); });
    s.key(K::Key_Up);
    s.frames(2);
    COMPARE(s->ups(), 1);
}

// Finding 16: a PullToRefresh finds a list that comes later.
DIL_TEST(Review33Mob, pull_finds_a_later_list)
{
    S s(opts());
    s.frames(3);
    call(s, [](P& p, const dil::Ctx& c) { p.fn_pullList(c, true); });
    s.advance(600);
    drag(s, 1050.0f, 150.0f, 450.0f);
    s.advance(800);
    COMPARE(s->refreshes(), 1);
}
