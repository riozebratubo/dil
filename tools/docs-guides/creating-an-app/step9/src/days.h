#pragma once

// Days and streaks: the arithmetic the app is about, with no database, no
// clock it cannot be handed and no UI. Everything here is a pure function, so
// tests/tst_days.cpp checks it without opening anything.

#include <string>
#include <vector>

namespace habits {

// A calendar day in the phone's own time zone, as a count of days since
// 1970-01-01. Only differences and order matter: today() - 1 is yesterday.
using Day = int;

struct Civil
{
    int y, m, d;      // m 1..12, d 1..31
};

Day         days_from_civil(int y, int m, int d);
Civil       civil(Day day);
std::string iso_date(Day day);         // "2026-10-19"
int         weekday(Day day);          // 0 Sunday .. 6 Saturday

// Today, by the phone's clock and time zone.
Day today();

// How many days in a row it has been done, up to `today`. A streak that
// reached yesterday is still alive until today is over. `done` is ascending,
// with no repeats.
int streak(const std::vector<Day>& done, Day today);

// The longest run there has ever been.
int best_streak(const std::vector<Day>& done);

} // namespace habits
