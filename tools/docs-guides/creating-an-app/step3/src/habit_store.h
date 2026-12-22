#pragma once

// The habits themselves: what the app knows, and the only code that changes
// it. Plain C++ -- no DIL header, no UI type -- so a test can drive it without
// a screen, and the screens can change without touching it.
//
// Step 3 keeps the habits in memory; step 4 keeps them in SQLite behind the
// same functions, and nothing above this file notices.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace habits {

// A calendar day in the phone's own time zone, as a count of days. Only
// differences and order matter: today() - 1 is yesterday.
using Day = int;

Day today();

struct Habit
{
    int64_t          id = 0;
    std::string      name;
    std::vector<Day> done;     // the days it was done, ascending, no repeats
};

// How many days in a row it has been done, up to today. A streak that reached
// yesterday is still alive until today is over.
int streak(const std::vector<Day>& done, Day today);

// The longest run there has ever been.
int best_streak(const std::vector<Day>& done);

bool done_on(const Habit& h, Day day);

class Store
{
public:
    static Store& get();

    const std::vector<Habit>& all() const { return habits_; }
    const Habit*              find(int64_t id) const;

    int64_t add(const std::string& name);       // 0 for an empty name
    void    rename(int64_t id, const std::string& name);
    void    remove(int64_t id);
    void    set_done(int64_t id, Day day, bool done);
    void    toggle_today(int64_t id);

    // Called after every change, on the thread that made it.
    void on_changed(std::function<void()> fn) { changed_ = std::move(fn); }

private:
    void notify();

    std::vector<Habit>    habits_;
    int64_t               next_id_ = 1;
    std::function<void()> changed_;
};

} // namespace habits
