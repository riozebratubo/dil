#include "bridge.h"

#include "habit_store.h"

#include "dil/platform/dil_platform.h"

#include <vector>

namespace habits::bridge {

namespace {

dil::VecModel<ui::HabitInfo> g_rows;
bool                        g_ensured = false;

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

// Brings the model in step with `next` row by row, matched by id, so a row
// that is still there keeps its delegate -- a half-open swipe, a check box's
// animation -- and only what changed is redrawn.
void sync_rows(const std::vector<ui::HabitInfo>& next)
{
    for (size_t i = 0; i < next.size(); ++i)
    {
        const std::vector<ui::HabitInfo>& cur = g_rows.rows();
        if (i < cur.size() && cur[i].id == next[i].id)
        {
            if (!(cur[i] == next[i]))
                g_rows.set((int)i, next[i]);
            continue;
        }
        int found = -1;
        for (size_t j = i + 1; j < cur.size(); ++j)
            if (cur[j].id == next[i].id)
            {
                found = (int)j;
                break;
            }
        if (found >= 0)
        {
            g_rows.remove((int)i, found - (int)i);
            if (!(g_rows.rows()[i] == next[i]))
                g_rows.set((int)i, next[i]);
        }
        else
            g_rows.insert((int)i, next[i]);
    }
    if (g_rows.rows().size() > next.size())
        g_rows.remove((int)next.size(), (int)(g_rows.rows().size() - next.size()));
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
    sync_rows(rows);

    ui::Tracker::set_total((int)rows.size());
    ui::Tracker::set_doneToday(done);
}

// Something to look at on the very first run, when the database is new.
void seed()
{
    Store&    s = Store::get();
    const Day d = today();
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
    Store& s = Store::get();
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

} // namespace habits::bridge
