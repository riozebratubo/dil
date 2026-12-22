#include "habit_store.h"

#include "habits.qry.h"

#include "dil/runtime/dil_date.h"
#include "dil/runtime/dil_log.h"

#include <algorithm>

namespace habits {

namespace {

// Days since 1970-01-01 of a civil date (Howard Hinnant's days_from_civil).
Day days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n'))
        ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n'))
        --b;
    return s.substr(a, b - a);
}

// A write that failed is logged and otherwise ignored: the copy in memory is
// only changed after the database took the change, so the two never disagree.
bool ok(const dil::sql::qry::Outcome& o, const char* what)
{
    if (!o.success)
        dil::log_warning("habits", "%s failed: %s", what, o.summary().c_str());
    return o.success;
}

} // namespace

Day today()
{
    const dil::Date now = dil::date_now();
    return days_from_civil(dil::date_year(now), dil::date_month(now) + 1, dil::date_day(now));
}

int streak(const std::vector<Day>& done, Day today)
{
    if (done.empty())
        return 0;
    Day expect = done.back() == today ? today : today - 1;
    int n      = 0;
    for (auto it = done.rbegin(); it != done.rend() && *it == expect; ++it, --expect)
        ++n;
    return n;
}

int best_streak(const std::vector<Day>& done)
{
    int best = 0, run = 0;
    for (size_t i = 0; i < done.size(); ++i)
    {
        run  = (i > 0 && done[i] == done[i - 1] + 1) ? run + 1 : 1;
        best = std::max(best, run);
    }
    return best;
}

bool done_on(const Habit& h, Day day)
{
    return std::binary_search(h.done.begin(), h.done.end(), day);
}

Store& Store::get()
{
    static Store s;
    return s;
}

std::string Store::open(const std::string& path)
{
    const auto opened = qry::habitsdb::open(path.c_str());
    if (!opened.success)
        return opened.summary();
    const auto migrated = qry::habitsdb::migrate();
    if (!migrated.success)
        return migrated.summary();

    habits_.clear();
    const auto all = qry::Habits::AllHabits().run();
    if (!all.success)
        return all.summary();
    for (const auto& r : all.rows)
    {
        Habit h;
        h.id   = r.id;
        h.name = r.name;
        habits_.push_back(h);
    }

    const auto days = qry::Checkins::AllCheckins().run();
    if (!days.success)
        return days.summary();
    for (const auto& r : days.rows)
        for (Habit& h : habits_)
            if (h.id == r.habit_id)
                h.done.push_back((Day)r.day);     // ordered by day already
    notify();
    return std::string();
}

const Habit* Store::find(int64_t id) const
{
    for (const Habit& h : habits_)
        if (h.id == id)
            return &h;
    return nullptr;
}

int64_t Store::add(const std::string& name)
{
    const std::string n = trimmed(name);
    if (n.empty())
        return 0;
    const auto r = qry::Habits::AddHabit().set_name(n).run();
    if (!ok(r, "add"))
        return 0;
    Habit h;
    h.id   = r.last_rowid;
    h.name = n;
    habits_.push_back(h);
    notify();
    return h.id;
}

void Store::rename(int64_t id, const std::string& name)
{
    const std::string n = trimmed(name);
    for (Habit& h : habits_)
        if (h.id == id && !n.empty() && h.name != n)
        {
            if (!ok(qry::Habits::RenameHabit().set_id(id).set_name(n).run(), "rename"))
                return;
            h.name = n;
            notify();
        }
}

void Store::remove(int64_t id)
{
    const auto it = std::find_if(habits_.begin(), habits_.end(), [&](const Habit& h) { return h.id == id; });
    if (it == habits_.end())
        return;
    // Both, or neither: a habit gone with its check-ins left behind would be
    // rows nothing reads.
    dil::sql::Database* db = qry::habitsdb::connection();
    if (!db)
        return;
    dil::sql::Transaction tx(*db);
    if (!tx.ok() || !ok(qry::Checkins::ForgetHabit().set_habitId(id).run(), "forget")
        || !ok(qry::Habits::DeleteHabit().set_id(id).run(), "delete"))
        return;
    tx.commit();
    habits_.erase(it);
    notify();
}

void Store::set_done(int64_t id, Day day, bool done)
{
    for (Habit& h : habits_)
    {
        if (h.id != id)
            continue;
        const auto at = std::lower_bound(h.done.begin(), h.done.end(), day);
        const bool is = at != h.done.end() && *at == day;
        if (done == is)
            return;
        const auto r = done ? qry::Checkins::MarkDone().set_habitId(id).set_day(day).run()
                            : qry::Checkins::Unmark().set_habitId(id).set_day(day).run();
        if (!ok(r, "check-in"))
            return;
        if (done)
            h.done.insert(at, day);
        else
            h.done.erase(at);
        notify();
        return;
    }
}

void Store::toggle_today(int64_t id)
{
    if (const Habit* h = find(id))
        set_done(id, today(), !done_on(*h, today()));
}

void Store::notify()
{
    if (changed_)
        changed_();
}

} // namespace habits
