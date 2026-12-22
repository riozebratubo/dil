// DatePicker / DateRangePicker / DatePickerDialog (2026-11-23).
//
//   .\tests\regress\dtest-run.ps1 -Dir datepicker-1123 -Dil datepicker-probe.dil -Cpp datepicker_dtest.cpp [-Style x]
//   .\tools\date-picker\run-all.ps1      (every style, pictures in shots\)
#include "datepicker-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "../mobile-1123/mobile_font.h"

#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::DatePickerProbe;
using S = Screen<P>;
namespace K = dil::keys;

namespace {
dil::test::ScreenOptions opts()
{
    mob::load_font();
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 640.0f;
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
// The centre of a day cell of the picker `id` (calendar mode, no time row
// under it): row 0..5, column 0..6 of its six-week grid, which ends at the
// picker's foot.
void cell_at(S& s, const char* id, int row, int col, float& x, float& y)
{
    const dil::Rect r = s.find(id).rect();
    const float cw = r.w / 7.0f;
    const float ch = (float)s->cell();
    x = r.x + cw * (col + 0.5f);
    y = r.y + r.h - ch * (6 - row) + ch * 0.5f;
}
} // namespace

DIL_TEST(DatePicker, opens_on_the_picked_month)
{
    S s(opts());
    s.frames(2);
    COMPARE(s->singleText(), std::string("2026-11-23"));
    COMPARE(s->singleMonth(), 10);
    COMPARE(s->singleYear(), 2026);
    VERIFY(s->singleValid());
}

DIL_TEST(DatePicker, pick_inside_and_outside_the_limits)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickSingle(c, 2026, 11, 3); });
    COMPARE(s->singleText(), std::string("2026-12-03"));
    COMPARE(s->singleMonth(), 11);
    COMPARE(s->edits(), 1);
    // After maximumDate (2027-02-10): left alone, no edit.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickSingle(c, 2027, 2, 1); });
    COMPARE(s->singleText(), std::string("2026-12-03"));
    COMPARE(s->edits(), 1);
    // Before minimumDate (2026-10-05).
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickSingle(c, 2026, 9, 1); });
    COMPARE(s->singleText(), std::string("2026-12-03"));
}

DIL_TEST(DatePicker, arrows_stop_at_the_limits_months)
{
    S s(opts());
    s.frames(2);
    VERIFY(s->singleBack());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_stepSingle(c, -1); });
    COMPARE(s->singleMonth(), 9);   // October holds minimumDate
    VERIFY(!s->singleBack());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_stepSingle(c, 4); });
    COMPARE(s->singleMonth(), 1);   // February 2027 holds maximumDate
    COMPARE(s->singleYear(), 2027);
    VERIFY(!s->singleOn());
    VERIFY(s->singleBack());
}

DIL_TEST(DatePicker, click_a_day_then_keys)
{
    S s(opts());
    s.frames(2);
    // November 2026 starts on a Sunday; with Sunday first the grid's first
    // row is October 25..31, so the 24th is row 4, column 2.
    float x, y;
    cell_at(s, "#single", 4, 2, x, y);
    s.tap(x, y);
    COMPARE(s->singleText(), std::string("2026-11-24"));
    s.key(K::Key_Right);
    COMPARE(s->singleText(), std::string("2026-11-25"));
    s.key(K::Key_Down);
    COMPARE(s->singleText(), std::string("2026-12-02"));
    s.key(K::Key_PageUp);
    COMPARE(s->singleText(), std::string("2026-11-02"));
    s.key(K::Key_End);
    COMPARE(s->singleText(), std::string("2026-11-30"));
    s.key(K::Key_Home);
    COMPARE(s->singleText(), std::string("2026-11-01"));
    // Past minimumDate the keys stop at it.
    s.key(K::Key_PageUp, K::ShiftModifier);
    COMPARE(s->singleText(), std::string("2026-10-05"));
}

DIL_TEST(DatePicker, adjacent_day_turns_the_month)
{
    S s(opts());
    s.frames(2);
    // Row 0, column 6: October 31st, of the month before.
    float x, y;
    cell_at(s, "#single", 0, 6, x, y);
    s.tap(x, y);
    COMPARE(s->singleText(), std::string("2026-10-31"));
    COMPARE(s->singleMonth(), 9);
}

DIL_TEST(DatePicker, adjacent_days_can_be_kept_out)
{
    S s(opts());
    s.frames(2);
    float x, y;
    cell_at(s, "#noAdj", 0, 6, x, y);   // October 31st
    s.tap(x, y);
    COMPARE(s->noAdjText(), std::string("2026-11-23"));
    COMPARE(s->noAdjMonth(), 10);
    cell_at(s, "#noAdj", 4, 2, x, y);   // November 24th
    s.tap(x, y);
    COMPARE(s->noAdjText(), std::string("2026-11-24"));
}

DIL_TEST(DatePicker, typed_dates)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_typeSingle(c, "2026-12-01"); });
    COMPARE(s->singleText(), std::string("2026-12-01"));
    COMPARE(s->singleError(), std::string(""));
    VERIFY(s->singleValid());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_typeSingle(c, "tomorrow"); });
    COMPARE(s->singleError(), std::string("Not a date"));
    VERIFY(!s->singleValid());
    COMPARE(s->singleText(), std::string("2026-12-01"));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_typeSingle(c, "2030-01-01"); });
    COMPARE(s->singleError(), std::string("Out of range"));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_typeSingle(c, "2027-01-15"); });
    COMPARE(s->singleError(), std::string(""));
    COMPARE(s->singleText(), std::string("2027-01-15"));
}

DIL_TEST(DatePicker, years_page)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_singleYears(c); });
    // 2030 is past maximumDate's year: not taken.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_singlePickYear(c, 2030); });
    COMPARE(s->singleYear(), 2026);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_singlePickYear(c, 2027); });
    COMPARE(s->singleYear(), 2027);
    COMPARE(s->singleMonth(), 1);   // November 2027 is past the limit: its last month
}

DIL_TEST(DatePicker, range_clicks)
{
    S s(opts());
    s.frames(2);
    VERIFY(!s->spanValid());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickSpan(c, 2026, 10, 10); });
    COMPARE(s->startText(), std::string("2026-11-10"));
    COMPARE(s->endText(), std::string(""));
    VERIFY(!s->spanValid());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickSpan(c, 2026, 10, 20); });
    COMPARE(s->endText(), std::string("2026-11-20"));
    VERIFY(s->spanValid());
    COMPARE(s->rangeEdits(), 2);
    // A third click starts again.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickSpan(c, 2026, 10, 15); });
    COMPARE(s->startText(), std::string("2026-11-15"));
    COMPARE(s->endText(), std::string(""));
    // A day before the start starts from it.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickSpan(c, 2026, 10, 2); });
    COMPARE(s->startText(), std::string("2026-11-02"));
    COMPARE(s->endText(), std::string(""));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickSpan(c, 2026, 10, 2); });
    COMPARE(s->endText(), std::string("2026-11-02"));   // one day is a range
}

DIL_TEST(DatePicker, time_kept_across_days)
{
    S s(opts());
    s.frames(2);
    COMPARE(s->timedText(), std::string("2026-11-23 14:05:09"));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_timedPick(c, 2026, 10, 30); });
    COMPARE(s->timedText(), std::string("2026-11-30 14:05:09"));
}

DIL_TEST(DatePickerDialog, reject_puts_back_accept_keeps)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    s.frames(20);
    VERIFY(s->dlgOpen());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_dialogPick(c, 2026, 11, 24); });
    COMPARE(s->dlgText(), std::string("2026-12-24"));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_rejectDialog(c); });
    s.frames(20);
    COMPARE(s->dlgText(), std::string("2026-11-23"));
    COMPARE(s->rejects(), 1);

    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    s.frames(20);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_dialogPick(c, 2026, 11, 24); });
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_acceptDialog(c); });
    s.frames(20);
    COMPARE(s->dlgText(), std::string("2026-12-24"));
    COMPARE(s->accepts(), 1);
}

DIL_TEST(DatePickerDialog, enter_accepts)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    s.frames(20);
    s.key(K::Key_Return);
    s.frames(20);
    COMPARE(s->accepts(), 1);
    VERIFY(!s->dlgOpen());
}

DIL_TEST(DatePicker, picture)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickSpan(c, 2026, 10, 10); });
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickSpan(c, 2026, 10, 18); });
    s.frames(5);
    dil::test::Bitmap shot = s.grab();
    VERIFY(shot.ok());
    (void)shot.matches(shot_path("pickers"));
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    s.frames(30);
    dil::test::Bitmap shot2 = s.grab();
    VERIFY(shot2.ok());
    (void)shot2.matches(shot_path("dialog"));
}
