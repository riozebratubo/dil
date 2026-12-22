// src/days: the calendar arithmetic and the streaks, as plain functions.

#include "src/days.h"

#include "dil/test/dil_test.h"

#include <string>
#include <vector>

using namespace habits;

DIL_TEST(Days, civil_round_trip)
{
    COMPARE(days_from_civil(1970, 1, 1), 0);
    COMPARE(iso_date(days_from_civil(2026, 10, 19)), std::string("2026-10-19"));
    COMPARE(iso_date(days_from_civil(2024, 2, 29) + 1), std::string("2024-03-01"));   // a leap year
    COMPARE(iso_date(days_from_civil(2025, 12, 31) + 1), std::string("2026-01-01"));
}

DIL_TEST(Days, weekday)
{
    COMPARE(weekday(0), 4);                               // 1970-01-01, a Thursday
    COMPARE(weekday(days_from_civil(2026, 10, 19)), 1);   // a Monday
    COMPARE(weekday(-1), 3);                              // before 1970 too
}

DIL_TEST(Streaks, empty_is_zero)
{
    COMPARE(streak({}, 100), 0);
    COMPARE(best_streak({}), 0);
}

DIL_TEST(Streaks, counts_back_from_today)
{
    const std::vector<Day> done = { 95, 97, 98, 99, 100 };
    COMPARE(streak(done, 100), 4);
}

DIL_TEST(Streaks, yesterday_keeps_it_alive)
{
    // Not done yet today: the streak that reached yesterday still counts...
    const std::vector<Day> done = { 98, 99 };
    COMPARE(streak(done, 100), 2);
    // ...but one that stopped the day before is broken.
    COMPARE(streak(done, 101), 0);
}

DIL_TEST(Streaks, best_is_the_longest_run)
{
    COMPARE(best_streak({ 1, 2, 3, 10, 11, 20, 21, 22, 23 }), 4);
    COMPARE(best_streak({ 5 }), 1);
}
