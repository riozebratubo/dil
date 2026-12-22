#pragma once

// The habits themselves: what the app knows, and the only code that changes
// it. Plain C++ -- no DIL header, no UI type -- so a test can drive it without
// a screen, and the screens can change without touching it.
//
// The habits are kept in SQLite (src/habits.qry). The store reads them all
// once, when it is opened, and after that writes each change to the database
// and to its own copy, so reading never touches the disk.

#include "days.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace habits {

struct Habit
{
    int64_t          id = 0;
    std::string      name;
    std::vector<Day> done;     // the days it was done, ascending, no repeats
};

bool done_on(const Habit& h, Day day);

class Store
{
public:
    static Store& get();

    // Opens (or creates) the database file and reads it. "" when it went
    // well, else what went wrong, for the screen to say.
    std::string open(const std::string& path);
    bool        empty() const { return habits_.empty(); }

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
    std::function<void()> changed_;
};

} // namespace habits
