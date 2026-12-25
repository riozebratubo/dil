// Controls review 33 (2026-11-23): the DatePicker fixes.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1123 -Dil dp33-probe.dil -Cpp dp33_dtest.cpp [-Style x]
#include "dp33-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "../mobile-1123/mobile_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::Dp33Probe;
using S = Screen<P>;
namespace K = dil::keys;

namespace {
dil::test::ScreenOptions opts()
{
    mob::load_font();
    dil::test::ScreenOptions o;
    o.width  = 1000.0f;
    o.height = 760.0f;
    o.scale  = 1.0f;
    return o;
}
std::string shot_path(const char* what)
{
    const char* st = getenv("DP_SHOT_STYLE");
    std::string dir = __FILE__;
    size_t cut = dir.find_last_of("/\\");
    dir = cut == std::string::npos ? std::string(".") : dir.substr(0, cut);
    return dir + "/shots/" + (st ? st : "style") + "-" + what + ".png";
}
// A day of `single`'s third week (always this month's), tapped.
void tap_third_week(S& s)
{
    // The grid is the foot of `pages`: six rows of datePickerCellSize under the weekdays.
    const dil::Rect g = s.find("#single/pages").rect();
    const float cell = (float)s->cell();
    s.tap(g.x + g.w * (3.5f / 7.0f), g.y + g.h - 6.0f * cell + 2.5f * cell);
    s.frames(2);
}
int day_of(const std::string& ymd) { return atoi(ymd.c_str() + 8); }
} // namespace

// Finding 7: a key is no pick, and shows no error; leaving the field takes it.
DIL_TEST(Review33Dp, typing_takes_on_leave_only)
{
    S s(opts());
    s.frames(2);
    // A valid prefix of what is being typed: not taken, no edit.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_singleTyping(c, "2026-12-2"); });
    s.frames(1);
    COMPARE(s->singleText(), std::string("2026-11-23"));
    COMPARE(s->edits(), 0);
    COMPARE(s->singleError(), std::string(""));
    // Not a date yet: no error shown, but no whole answer either.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_singleTyping(c, "2026-1"); });
    s.frames(1);
    COMPARE(s->singleError(), std::string(""));
    VERIFY(!s->singleValid());
    // Taken: now the date and one edit.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_singleCommit(c, "2026-12-25"); });
    s.frames(1);
    COMPARE(s->singleText(), std::string("2026-12-25"));
    COMPARE(s->edits(), 1);
    VERIFY(s->singleValid());
}

// Finding 2: a typed start after the end is refused, and a mode switch does
// not make the crossed range whole.
DIL_TEST(Review33Dp, range_ends_never_cross)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_spanType(c, 1, "2026-11-20"); });
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_spanType(c, 2, "2026-11-25"); });
    s.frames(1);
    VERIFY(s->spanValid());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_spanType(c, 1, "2026-11-30"); });
    s.frames(1);
    COMPARE(s->startText(), std::string("2026-11-20"));   // left as it was
    COMPARE(s->spanError(), std::string("After the end"));   // said for what it is (it said "Out of range")
    VERIFY(!s->spanValid());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_spanMode(c, "calendar"); });
    s.frames(1);
    VERIFY(s->spanValid());
    COMPARE(s->startText(), std::string("2026-11-20"));
    COMPARE(s->endText(), std::string("2026-11-25"));
    // The end before the start: refused too.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_spanMode(c, "keyboard"); });
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_spanType(c, 2, "2026-11-10"); });
    s.frames(1);
    COMPARE(s->endText(), std::string("2026-11-25"));
    COMPARE(s->spanError(), std::string("Before the start"));
}

// Finding 12: the month arrows take the keys' ring along.
DIL_TEST(Review33Dp, arrows_move_the_ring_too)
{
    S s(opts());
    s.frames(2);
    tap_third_week(s);
    const std::string picked = s->singleText();
    printf("tapped %s\n", picked.c_str());
    VERIFY(picked.compare(0, 8, "2026-11-") == 0);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_singleStep(c, 1); });
    s.frames(1);
    COMPARE(s->singleMonth(), 11);
    s.key(K::Key_Right);
    s.frames(1);
    char want[16];
    snprintf(want, sizeof want, "2026-12-%02d", day_of(picked) + 1);
    COMPARE(s->singleText(), std::string(want));
    COMPARE(s->singleMonth(), 11);
}

// Finding 6: the years take the keys.
DIL_TEST(Review33Dp, years_by_keys)
{
    S s(opts());
    s.frames(2);
    tap_third_week(s);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_singleOpenYears(c); });
    s.frames(2);
    VERIFY(s->singleYears());
    s.key(K::Key_Right);    // 2027
    s.key(K::Key_Down);     // 2031
    s.frames(1);
    s.key(K::Key_Return);
    s.frames(2);
    VERIFY(!s->singleYears());
    COMPARE(s->singleYear(), 2031);
    // Escape from the years: back to the days, the year kept.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_singleOpenYears(c); });
    s.frames(2);
    s.key(K::Key_PageDown); // 2047
    s.key(K::Key_Escape);
    s.frames(2);
    VERIFY(!s->singleYears());
    COMPARE(s->singleYear(), 2031);
}

// Finding 5: in less than 7 * cellSize the days shrink and the time's boxes
// go compact; the time's row fits the picker.
DIL_TEST(Review33Dp, narrow_picker_fits)
{
    S s(opts());
    s.frames(3);
    printf("narrow: cellW %.1f boxW %.1f stacked %d\n", s->narrowCellW(), s->narrowBoxW(), (int)s->narrowStacked());
    VERIFY(s->narrowStacked());
    VERIFY(s->narrowCellW() < 40.0);
    const dil::Rect pk = s.find("#narrow").rect();
    COMPARE((int)pk.w, 260);
    const dil::Rect sp = s.find("#narrow/spin").rect();
    printf("narrow at %.1f..%.1f, spin %.1f..%.1f\n", pk.x, pk.x + pk.w, sp.x, sp.x + sp.w);
    VERIFY(sp.x + sp.w <= pk.x + pk.w + 0.5f);
    (void)s.grab().matches(shot_path("narrow"));
}

// Finding 13: a 12-hour picker types and reads AM/PM.
DIL_TEST(Review33Dp, twelve_hour_typing)
{
    S s(opts());
    s.frames(2);
    COMPARE(s->narrowFormat(), std::string("yyyy-MM-dd h:mm:ss AP"));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_narrowType(c, "2026-11-24 1:05:09 pm"); });
    s.frames(1);
    COMPARE(s->narrowText(), std::string("2026-11-24 13:05:09"));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_narrowType(c, "2026-11-24 12:00:00 AM"); });
    s.frames(1);
    COMPARE(s->narrowText(), std::string("2026-11-24 00:00:00"));
}

// Finding 4: cancelled with bad text, the dialog reopens whole; text typed and
// not yet taken is taken by OK.
DIL_TEST(Review33Dp, dialog_reopens_clean)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    s.frames(20);
    VERIFY(s->dlgOpen());
    s.tap("#dlg/picker/modeButton");
    s.frames(3);
    s.tap("#dlg/picker/field1");
    s.frames(2);
    s.key(K::Key_A, K::ControlModifier);
    s.type("2026-13-01");
    s.frames(2);
    VERIFY(!s->dlgValid());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_rejectDialog(c); });
    s.frames(20);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    s.frames(20);
    VERIFY(s->dlgValid());
    // In the app's mode again (calendar): the grid is there.
    VERIFY(s.find("#dlg/picker/pages").rect().w > 0.0f);
    // Typed and still in its field, OK takes it.
    s.tap("#dlg/picker/modeButton");
    s.frames(3);
    s.tap("#dlg/picker/field1");
    s.frames(2);
    s.key(K::Key_A, K::ControlModifier);
    s.type("2026-12-05");
    s.frames(2);
    VERIFY(s->dlgValid());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_acceptDialog(c); });
    s.frames(20);
    COMPARE(s->dlgText(), std::string("2026-12-05"));
}

// The stacked SpinBox: narrow, + across its top, - across its foot.
DIL_TEST(Review33Dp, stacked_spin_box)
{
    S s(opts());
    s.frames(2);
    printf("stack %.1f x %.1f\n", s->stackW(), s->stackH());
    VERIFY(s->stackW() < 90.0);
    const dil::Rect r = s.find("#stack").rect();
    s.tap(r.x + r.w * 0.5f, r.y + 6.0f);
    s.frames(2);
    COMPARE(s->stackValue(), 6);
    s.tap(r.x + r.w * 0.5f, r.y + r.h - 6.0f);
    s.tap(r.x + r.w * 0.5f, r.y + r.h - 6.0f);
    s.frames(2);
    COMPARE(s->stackValue(), 4);
}
