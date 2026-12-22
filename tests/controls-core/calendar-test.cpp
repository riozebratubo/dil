// Drives tests\controls-core\calendar-test.dil: a MonthGrid and a DayOfWeekRow as
// it draws them -- 42 equal cells, the month's first day where it puts it, the
// names of the active language -- and what a tap on a cell does.
//
//   tests\controls-core\screen-test.ps1 -Name calendar-test
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 16 ms apart.
#include <stdio.h>
#include <math.h>

#include <string>
#include <vector>

// The screen's elements are its own; this looks at some of them.
#define private public
#include "calendar-test.dil.h"
#include "theme.dil.h"
#undef private
#include "dil/runtime/dil_i18n.h"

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

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

void frames(ui::CalendarTest& s, int n)
{
    for (int i = 0; i < n; ++i)
    {
        g_now += kDt;
        dil::set_frame_time(kDt, g_now);
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 420.0f, 400.0f }, 1.0f);
        s.build(f.ctx);
        dil::end(f);
    }
}

// The text a month cell shows: its Rectangle's first child.
std::string day_text(const dil::Item* cell)
{
    auto* r = static_cast<const dil::Rectangle*>(cell);
    return static_cast<const dil::Text*>(r->children[0])->text;
}

std::string name_text(const dil::Item* cell)
{
    return static_cast<const dil::Text*>(cell)->text;
}

// The days the grid shows, as "30 31 1 2 ..." -- the same six rows it gives.
std::string days(ui::CalendarTest& s)
{
    std::string out;
    for (const dil::Item* c : s.n_monthGrid_.children)
        out += (out.empty() ? "" : " ") + day_text(c);
    return out;
}

std::string names(ui::CalendarTest& s)
{
    std::string out;
    for (const dil::Item* c : s.n_weekdays_.children)
        out += (out.empty() ? "" : " ") + name_text(c);
    return out;
}

// Every cell as wide as the others and every row as tall, seven to a row,
// side by side and one row below the other.
void check_cells(ui::CalendarTest& s, const std::string& what)
{
    const auto& cells = s.n_monthGrid_.children;
    if (cells.size() != 42)
        return;
    const dil::Rect first = cells[0]->frame;
    bool equal = true, placed = true;
    for (size_t i = 0; i < cells.size(); ++i)
    {
        const dil::Rect r = cells[i]->frame;
        equal  = equal && fabsf(r.w - first.w) < 0.01f && fabsf(r.h - first.h) < 0.01f;
        placed = placed && fabsf(r.x - first.x - (float)(i % 7) * first.w) < 0.05f &&
                           fabsf(r.y - first.y - (float)(i / 7) * first.h) < 0.05f;
    }
    check(equal, what + ": every cell the same size");
    check(placed, what + ": seven to a row, six rows");
    check(fabsf(first.w * 7.0f - 420.0f) < 0.1f, what + ": the seven cells fill the width (" +
                                                 std::to_string(first.w) + ")");
    check(first.h >= 20.0f, what + ": a cell is as tall as the delegate wants");
}

} // namespace

int main()
{
    dil::i18n::set_language("en");
    ui::CalendarTest s;
    frames(s, 6);

    // September 2026 begins on a Tuesday; Sunday is the first day of the week
    // in English, so two days of August come first.
    check(s.n_monthGrid_.children.size() == 42, "six weeks of cells");
    same(days(s), "30 31 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 "
                  "1 2 3 4 5 6 7 8 9 10",
         "September 2026, Sunday first");
    same(names(s), "Sun Mon Tue Wed Thu Fri Sat", "the weekdays, Sunday first");
    same(s.n_heading_.text, "September 2026", "the month's name");
    check_cells(s, "September 2026");

    // The grid with no month of its own shows this one, whichever it is.
    check(s.n_thisMonth_.children.size() == 42, "the grid left to itself has its cells");

    // German starts on Monday: the 1st is the second cell.
    dil::i18n::set_language("de");
    frames(s, 4);
    same(names(s), "Mo Di Mi Do Fr Sa So", "the weekdays, Monday first");
    same(days(s).substr(0, 14), "31 1 2 3 4 5 6", "September 2026, Monday first");
    same(s.n_heading_.text, "September 2026", "the month's name in German");
    check_cells(s, "German");

    // Brazilian Portuguese starts on Sunday.
    dil::i18n::set_language("pt_BR");
    frames(s, 4);
    same(names(s), "dom. seg. ter. qua. qui. sex. s\xc3\xa1" "b.", "the weekdays in Portuguese");
    same(s.n_heading_.text, "setembro 2026", "the month's name in Portuguese");
    dil::i18n::set_language("en");
    frames(s, 4);

    // February 2026 begins on a Sunday: a whole week of January comes before
    // it, so that there is always a day of the month before.
    s.set_shownMonth(1);
    s.set_shownYear(2026);
    frames(s, 4);
    same(days(s).substr(0, 20), "25 26 27 28 29 30 31", "February 2026 has a week of January first");
    check(s.n_monthGrid_.children.size() == 42, "still six weeks");
    same(s.n_heading_.text, "February 2026", "the heading follows the month");
    check_cells(s, "February 2026");

    // December: month + 1 of the shown one is January of the next year, and
    // a grid that shows it ends in the next year's days.
    s.set_shownMonth(11);
    s.set_shownYear(2026);
    frames(s, 4);
    same(days(s).substr(days(s).size() - 26), "29 30 31 1 2 3 4 5 6 7 8 9", "December 2026 ends in January");

    // A tap on a cell selects its date.
    s.set_shownMonth(8);
    s.set_shownYear(2026);
    frames(s, 4);
    const dil::Item* cell = s.n_monthGrid_.children[2];   // the 1st
    same(day_text(cell), "1", "the cell tapped is the 1st");
    // A frame is where the item is on the screen.
    const float cx = cell->frame.x + cell->frame.w * 0.5f;
    const float cy = cell->frame.y + cell->frame.h * 0.5f;
    dil::input::press(1, cx, cy, g_now);
    frames(s, 2);
    dil::input::release(1, cx, cy, g_now);
    frames(s, 3);
    check(s.taps() == 1, "the tap arrived (" + std::to_string(s.taps()) + ")");
    check(s.selected().valid() && dil::date_day(s.selected()) == 1, "the 1st is what was chosen (" + std::to_string(dil::date_year(s.selected())) + "-" + std::to_string(dil::date_month(s.selected()) + 1) + "-" + std::to_string(dil::date_day(s.selected())) + ")");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
