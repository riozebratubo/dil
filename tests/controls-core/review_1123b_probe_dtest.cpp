// Controls review 2026-11-23b: one
// check per finding, all fixed.
//
//   .\tests\controls-core\review-1123b-dtest.ps1
#include "review-1123b-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/render/dil_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::Review1123bProbe;
using S = Screen<P>;
namespace K = dil::keys;

namespace {
dil::test::ScreenOptions opts()
{
    static bool font_done = false;
    static dil::font::Face* regular = nullptr;
    if (!font_done)
    {
        font_done = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 3; ++up)   // tests/controls-core/x.cpp -> the root
            dir = dir.substr(0, dir.find_last_of("/\\"));
        dir += "/dil/fonts/roboto-flex/";
        regular = dil::font::load_file((dir + "RobotoFlex-Regular.ttf").c_str());
    }
    // The regular face alone, as the default (which the suite's hooks put
    // back for the probes after it in the bundle; a family registered would
    // stay): a 600 weight is that face thickened, which is where a box as
    // wide as its text elided on a tie.
    if (regular)
        dil::font::set_default(regular, 16.0f);
    dil::test::ScreenOptions o;
    o.width  = 1000.0f;
    o.height = 760.0f;
    o.scale  = 1.0f;
    return o;
}
void tap_a_day(S& s)
{
    const dil::Rect g = s.find("#single/pages").rect();
    s.tap(g.x + g.w * (3.5f / 7.0f), g.y + g.h * 0.55f);
    s.frames(2);
}
} // namespace

DIL_TEST_SUITE_HOOKS(Ctl1123b, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

// The years' arrows turn the page; the keys' year should go along.
DIL_TEST(Ctl1123b, year_page_buttons_take_the_ring)
{
    S s(opts());
    s.frames(2);
    tap_a_day(s);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openYears(c); });
    s.frames(2);
    VERIFY(s->years());
    const int base = s->yearBase();
    s.tap("#single/prevButton");
    s.frames(2);
    printf("base %d -> %d, cursor %d\n", base, s->yearBase(), s->yearCursor());
    COMPARE(s->yearBase(), base - 16);
    s.key(K::Key_Right);
    s.frames(2);
    printf("after Right: base %d cursor %d\n", s->yearBase(), s->yearCursor());
    // The page the person turned to stays.
    COMPARE(s->yearBase(), base - 16);
}

// Page Down past the last year allowed goes to that year.
DIL_TEST(Ctl1123b, year_keys_stop_at_the_limit)
{
    S s(opts());
    s.frames(2);
    tap_a_day(s);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openYears(c); });
    s.frames(2);
    s.key(K::Key_PageDown);   // 2026 + 16 = 2042, past 2040
    s.frames(2);
    printf("after PageDown: cursor %d\n", s->yearCursor());
    COMPARE(s->yearCursor(), 2040);
}

// Today pressed while a typed date waits in its field: OK gives today.
DIL_TEST(Ctl1123b, today_beats_untaken_text)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    s.frames(20);
    s.tap("#dlg/picker/modeButton");
    s.frames(3);
    s.tap("#dlg/picker/field1");
    s.frames(2);
    s.key(K::Key_A, K::ControlModifier);
    s.type("2026-12-25");
    s.frames(2);
    // Today is the dialog's own button, right under the picker.
    const dil::Rect pk = s.find("#dlg/picker").rect();
    s.tap(pk.x + 30.0f, pk.y + pk.h + 4.0f + 20.0f);
    s.frames(3);
    VERIFY(s->dlgText() == s->today());   // the button was hit
    printf("after Today: %s (today %s)\n", s->dlgText().c_str(), s->today().c_str());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_acceptDialog(c); });
    s.frames(20);
    printf("accepted: %s\n", s->dlgText().c_str());
    COMPARE(s->dlgText(), s->today());
}

// Now with showSeconds off: whole minutes.
DIL_TEST(Ctl1123b, now_without_seconds)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_nowDialogT(c); });
    s.frames(2);
    printf("seconds %d ms %d\n", s->dlgTSeconds(), s->dlgTMillis());
    COMPARE(s->dlgTSeconds(), 0);
    COMPARE(s->dlgTMillis(), 0);
}

// The arrows walk the list while the mouse rests on it.
DIL_TEST(Ctl1123b, arrows_under_a_resting_mouse)
{
    S s(opts());
    s.frames(2);
    s.tap("#ac");
    s.frames(2);
    s.type("r");
    s.frames(5);
    VERIFY(s->autoOpen());
    printf("count %d\n", s->autoCount());
    const dil::Rect f = s.find("#ac").rect();
    // The mouse comes to rest on the second row or so.
    s.hover(f.x + 60.0f, f.y + f.h + 70.0f);
    s.frames(3);
    const int rest = s->autoHi();
    printf("mouse rests on row %d\n", rest);
    int last = rest;
    bool walked = true;
    for (int i = 0; i < 14; ++i)
    {
        s.key(K::Key_Down);
        s.frames(3);
        printf("Down %d: row %d\n", i + 1, s->autoHi());
        if (s->autoHi() != last + 1)
            walked = false;
        last = s->autoHi();
    }
    VERIFY(walked);
    // The pointer moving still lights the row under it.
    const int before = s->autoHi();
    s.hover(f.x + 60.0f, f.y + f.h + 30.0f);
    s.frames(3);
    printf("pointer moved: row %d -> %d\n", before, s->autoHi());
    VERIFY(s->autoHi() != before);
}

// A drag stops at the highest detent, and a sheet at rest asks for nothing.
DIL_TEST(Ctl1123b, sheet_drag_and_rest)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openSheet(c); });
    s.frames(40);
    const double top = s->sheetTop();
    printf("sheet %.1f, highest %.1f\n", s->sheetH(), top);
    // At rest: how often would a sleeping host be woken in 5 s?
    VERIFY(s.settle());
    int wakes = 0;
    for (int i = 0; i < 400; ++i)
    {
        const dil::FrameWants w = dil::take_frame_wants();
        if (s.at_rest(w))   // not w.idle(): the screen's DatePicker asks for the next midnight
            break;
        ++wakes;
        if (!w.next)
            s.idle(250);
        s.frame();
        if (i * 0 + wakes >= 20)
            break;
    }
    printf("wake-ups at rest (cap 20): %d\n", wakes);
    // The handle dragged up 300 dp.
    const float x = 500.0f;
    const float y0 = 760.0f - (float)s->sheetH() + 8.0f;
    s.press(0, x, y0);
    for (int i = 1; i <= 15; ++i)
        s.move(0, x, y0 - 20.0f * (float)i);
    printf("dragged: sheet %.1f, highest %.1f\n", s->sheetH(), top);
    const double dragged = s->sheetH();
    s.release(0, x, y0 - 300.0f);
    s.frames(40);
    // The detents written while it is open.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_sheetDetents(c); });
    s.frames(40);
    printf("detents [0.2]: sheet %.1f, highest %.1f\n", s->sheetH(), s->sheetTop());
    VERIFY(dragged <= top + 0.5);
    COMPARE(wakes, 0);
    // The sheet follows its new detents.
    VERIFY(s->sheetH() < s->sheetTop() + 0.5 && s->sheetH() > s->sheetTop() - 0.5);
}

// A list that comes while the sheet is up takes part, with no polling.
DIL_TEST(Ctl1123b, sheet_finds_a_late_list)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openSheet2(c); });
    s.frames(40);
    VERIFY(!s->sheet2HasList());
    s->set_lateList(true);
    s.frames(3);
    VERIFY(s->sheet2HasList());
}

// The title shows the whole "November 2026" at the default size.
DIL_TEST(Ctl1123b, month_title_whole)
{
    S s(opts());
    s.frames(3);
    const dil::Rect a = s.find("#single/monthLabel").rect();
    const dil::Rect b = s.find("#timed/monthLabel").rect();
    printf("title %.1f (wide picker %.1f)\n", a.w, b.w);
    VERIFY(a.w + 0.5f >= b.w);
    // Drawn whole: the last glyph is "6", with ink in the upper half of the
    // line, where an ellipsis has none. A box exactly as wide as its text
    // elided on a float tie with a thickened 600 weight.
    const dil::test::Bitmap bm = s.grab("#single/monthLabel");
    int top_ink = 0;
    for (int y = 0; y < bm.h / 2; ++y)
        for (int x = bm.w - 8; x < bm.w; ++x)
            if (x >= 0)
            {
                const uint8_t* px = &bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4];
                if (px[0] + px[1] + px[2] < 300)
                    ++top_ink;
            }
    printf("title %dx%d, ink in its top-right corner %d\n", bm.w, bm.h, top_ink);
    VERIFY(top_ink > 0);
}

// The wheel and a swipe turn the month; a tap still picks.
DIL_TEST(Ctl1123b, wheel_and_swipe_turn_the_month)
{
    S s(opts());
    s.frames(2);
    const dil::Rect g = s.find("#single/pages").rect();
    const int m0 = s->singleMonth();
    s.wheel(g.x + g.w * 0.5f, g.y + g.h * 0.5f, 0.0f, -1.0f);
    s.frames(2);
    printf("wheel down: month %d -> %d\n", m0, s->singleMonth());
    COMPARE(s->singleMonth(), (m0 + 1) % 12);
    s.wheel(g.x + g.w * 0.5f, g.y + g.h * 0.5f, 0.0f, 1.0f);
    s.frames(2);
    COMPARE(s->singleMonth(), m0);
    s.swipe_at(g.x + g.w * 0.7f, g.y + g.h * 0.6f, -150.0f, 0.0f);
    s.frames(20);
    printf("swipe left: month %d\n", s->singleMonth());
    COMPARE(s->singleMonth(), (m0 + 1) % 12);
    s.swipe_at(g.x + g.w * 0.3f, g.y + g.h * 0.6f, 150.0f, 0.0f);
    s.frames(20);
    COMPARE(s->singleMonth(), m0);
    const std::string before = s->singleText();
    tap_a_day(s);
    printf("tap: %s -> %s\n", before.c_str(), s->singleText().c_str());
    VERIFY(s->singleText() != before);
}

// A new scrollBehavior or size keeps the offset inside the new range.
DIL_TEST(Ctl1123b, bar_offset_follows_its_range)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_collapseBar(c); });
    s.frames(30);
    printf("collapsed: offset %.1f range %.1f\n", s->barOffset(), s->barRange());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_mediumBar(c); });
    s.frames(3);
    printf("medium: offset %.1f range %.1f\n", s->barOffset(), s->barRange());
    VERIFY(s->barOffset() <= s->barRange() + 0.01);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pinBar(c); });
    s.frames(3);
    COMPARE(s->barOffset(), 0.0);
}

// A picker with the time, given no width: the full spin boxes, not the
// phone's compact ones.
DIL_TEST(Ctl1123b, time_row_at_its_own_width)
{
    S s(opts());
    s.frames(3);
    printf("timed: width %.1f cellW %.1f stacked %d box %.1f, a SpinBox's own %.1f\n", s->timedWidth(), s->timedCellW(),
           (int)s->timedStacked(), s->timedBox(), s->spinNatural());
    printf("wide: stacked %d box %.1f\n", (int)s->wideStacked(), s->wideBox());
    // Its own width: compact boxes, the row inside the picker.
    VERIFY(s->timedStacked());
    const dil::Rect pk = s.find("#timed").rect();
    const dil::Rect sp = s.find("#timed/spin").rect();
    VERIFY(sp.x + sp.w <= pk.x + pk.w + 0.5f);
    // Room for full boxes: full ones, each as wide as a SpinBox wants.
    VERIFY(!s->wideStacked());
    VERIFY(s->wideBox() + 0.5 >= s->spinNatural());
    const dil::Rect wp = s.find("#wide").rect();
    const dil::Rect ws = s.find("#wide/spin").rect();
    VERIFY(ws.x + ws.w <= wp.x + wp.w + 0.5f);
}
