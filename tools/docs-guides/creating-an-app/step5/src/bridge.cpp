#include "bridge.h"

#include "habit_store.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_date.h"

#include <string>
#include <vector>

namespace habits::bridge {

namespace {

dil::VecModel<ui::HabitInfo> g_rows;
dil::VecModel<ui::DayCell>  g_days;
int64_t                     g_selected = 0;
bool                        g_ensured  = false;

constexpr int kWeeks = 5;

ui::HabitInfo row_of(const Habit& h, Day day)
{
    ui::HabitInfo r;
    r.id        = (int)h.id;
    r.name      = h.name;
    r.doneToday = done_on(h, day);
    r.streak    = streak(h.done, day);
    r.best      = best_streak(h.done);
    return r;
}

// Brings a model in step with `next` row by row, matched by a key, so a row
// that is still there keeps its delegate -- a half-open swipe, a check box's
// animation -- and only what changed is redrawn.
template <class Row, class Key>
void sync_rows(dil::VecModel<Row>& m, const std::vector<Row>& next, Key key)
{
    for (size_t i = 0; i < next.size(); ++i)
    {
        const std::vector<Row>& cur = m.rows();
        if (i < cur.size() && key(cur[i]) == key(next[i]))
        {
            if (!(cur[i] == next[i]))
                m.set((int)i, next[i]);
            continue;
        }
        int found = -1;
        for (size_t j = i + 1; j < cur.size(); ++j)
            if (key(cur[j]) == key(next[i]))
            {
                found = (int)j;
                break;
            }
        if (found >= 0)
        {
            m.remove((int)i, found - (int)i);
            if (!(m.rows()[i] == next[i]))
                m.set((int)i, next[i]);
        }
        else
            m.insert((int)i, next[i]);
    }
    if (m.rows().size() > next.size())
        m.remove((int)next.size(), (int)(m.rows().size() - next.size()));
}

// The day of the month of a day number (Howard Hinnant's civil_from_days).
int day_of_month(Day z)
{
    z += 719468;
    const int era = (z >= 0 ? z : z - 146096) / 146097;
    const int doe = z - era * 146097;
    const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int mp  = (5 * doy + 2) / 153;
    return doy - (153 * mp + 2) / 5 + 1;
}

// 0 Sunday .. 6 Saturday: 1970-01-01, day 0, was a Thursday.
int weekday(Day d)
{
    return ((d % 7) + 7 + 4) % 7;
}

void refresh_selected(Day day)
{
    const Habit* h = Store::get().find(g_selected);
    if (!h)
    {
        ui::Tracker::set_selId(0);
        g_days.clear();
        return;
    }
    ui::Tracker::set_selId((int)h->id);
    ui::Tracker::set_selName(h->name);
    ui::Tracker::set_selStreak(streak(h->done, day));
    ui::Tracker::set_selBest(best_streak(h->done));
    ui::Tracker::set_selTotal((int)h->done.size());

    // Five whole weeks, the last one this week, starting on the day the
    // language starts its weeks on.
    const int lead  = (weekday(day) - dil::date_first_day_of_week() + 7) % 7;
    const Day first = day - lead - 7 * (kWeeks - 1);
    std::vector<ui::DayCell> cells;
    for (Day d = first; d < first + 7 * kWeeks; ++d)
    {
        ui::DayCell c;
        c.day     = d;
        c.label   = std::to_string(day_of_month(d));
        c.done    = done_on(*h, d);
        c.isToday = d == day;
        c.future  = d > day;
        cells.push_back(c);
    }
    sync_rows(g_days, cells, [](const ui::DayCell& c) { return c.day; });
}

void refresh()
{
    const Day                 day = today();
    std::vector<ui::HabitInfo> rows;
    int                       done = 0;
    for (const Habit& h : Store::get().all())
    {
        rows.push_back(row_of(h, day));
        done += rows.back().doneToday ? 1 : 0;
    }
    sync_rows(g_rows, rows, [](const ui::HabitInfo& r) { return r.id; });

    ui::Tracker::set_total((int)rows.size());
    ui::Tracker::set_doneToday(done);
    refresh_selected(day);
}

// Something to look at on the very first run, when the database is new.
void seed()
{
    Store&        s     = Store::get();
    const Day     d     = today();
    const int64_t water = s.add("Drink water");
    for (int i = 1; i <= 4; ++i)
        s.set_done(water, d - i, true);
    s.add("Read 20 pages");
    const int64_t walk = s.add("Walk");
    for (int i = 0; i < 12; ++i)
        s.set_done(walk, d - i, true);
}

} // namespace

void ensure()
{
    if (g_ensured)
        return;
    g_ensured = true;
    Store& s  = Store::get();
    s.on_changed(&refresh);
    const std::string problem = s.open(dil::platform::files_dir() + "/habits.db");
    ui::Tracker::set_problem(problem);
    if (problem.empty() && s.empty())
        seed();
    refresh();
}

dil::Model<ui::HabitInfo>* rows()
{
    ensure();
    return &g_rows;
}

dil::Model<ui::DayCell>* days()
{
    ensure();
    return &g_days;
}

void select(int64_t id)
{
    g_selected = id;
    refresh_selected(today());
}

} // namespace habits::bridge
