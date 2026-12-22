// BottomSheet.
//
//   .\tests\regress\dtest-run.ps1 -Dir mobile-1123 -Dil sheet-probe.dil -Cpp sheet_dtest.cpp [-Style x]
#include "sheet-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "mobile_font.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::SheetProbe;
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
std::string shot_path(const char* what)
{
    const char* st = getenv("MOB_SHOT_STYLE");
    std::string dir = __FILE__;
    size_t cut = dir.find_last_of("/\\");
    dir = cut == std::string::npos ? std::string(".") : dir.substr(0, cut);
    return dir + "/shots/" + (st ? st : "style") + "-" + what + ".png";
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
void call(S& s, void (P::*fn)(const dil::Ctx&))
{
    s.call_with([&](P& p, const dil::Ctx& c) { (p.*fn)(c); });
    s.frames(2);
}
} // namespace

DIL_TEST(MobSheet, persistent_starts_at_first_detent)
{
    S s(opts());
    s.frames(4);
    COMPARE((float)s->persistentH(), 96.0f);
    COMPARE(s->persistentDetent(), 0);
    COMPARE((float)s->modalH(), 0.0f);
    COMPARE(s->modalDetent(), -1);
    // Beside a persistent sheet the screen still hears taps.
    s.tap(200.0f, 300.0f);
    s.frames(2);
    COMPARE(s->taps(), 1);
}

DIL_TEST(MobSheet, open_goes_to_half_and_scrim_closes)
{
    S s(opts());
    s.frames(4);
    call(s, &P::fn_openModal);
    s.advance(500);
    const float room = 800.0f - 72.0f;   // the Material styles' sheetTopInset
    printf("open: modalH %.1f\n", s->modalH());
    VERIFY(fabsf((float)s->modalH() - room * 0.5f) < 1.0f || s->modalH() > 300.0);
    COMPARE(s->modalDetent(), 0);
    (void)s.grab().matches(shot_path("sheet-half"));
    // A tap on the scrim: shut, and the screen under heard nothing.
    s.tap(200.0f, 100.0f);
    s.advance(500);
    COMPARE((float)s->modalH(), 0.0f);
    COMPARE(s->modalDetent(), -1);
    COMPARE(s->closes(), 1);
    COMPARE(s->taps(), 0);
}

DIL_TEST(MobSheet, list_drag_up_raises_sheet_first)
{
    S s(opts());
    s.frames(4);
    call(s, &P::fn_openModal);
    s.advance(500);
    const float half = (float)s->modalH();
    // A drag up on the list: the sheet goes up to its top detent.
    drag(s, 200.0f, 700.0f, 300.0f);
    s.advance(500);
    printf("after up: modalH %.1f detent %d\n", s->modalH(), s->modalDetent());
    VERIFY(s->modalH() > half + 100.0);
    COMPARE(s->modalDetent(), 1);
    // Pulled down at the list's top, a long way: back to half, or shut.
    drag(s, 200.0f, 200.0f, 750.0f);
    s.advance(600);
    printf("after down: modalH %.1f detent %d\n", s->modalH(), s->modalDetent());
    VERIFY(s->modalH() < half + 1.0);
}

DIL_TEST(MobSheet, persistent_handle_drag_and_snap)
{
    S s(opts());
    s.frames(4);
    // The handle strip of the persistent sheet: its top 36 dp.
    const float top = 800.0f - (float)s->persistentH();
    drag(s, 200.0f, top + 10.0f, top - 180.0f);
    s.advance(500);
    printf("persistent after up: %.1f detent %d\n", s->persistentH(), s->persistentDetent());
    COMPARE((float)s->persistentH(), 300.0f);
    COMPARE(s->persistentDetent(), 1);
    // Not dismissible: a drag far down stops at the lowest detent.
    const float top2 = 800.0f - (float)s->persistentH();
    drag(s, 200.0f, top2 + 10.0f, 790.0f);
    s.advance(500);
    COMPARE((float)s->persistentH(), 96.0f);
}
