#include "days.h"

#include "dil/runtime/dil_date.h"

#include <algorithm>
#include <cstdio>

namespace habits {

// Howard Hinnant's days_from_civil and civil_from_days.
Day days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

Civil civil(Day z)
{
    z += 719468;
    const int era = (z >= 0 ? z : z - 146096) / 146097;
    const int doe = z - era * 146097;
    const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int mp  = (5 * doy + 2) / 153;
    const int d   = doy - (153 * mp + 2) / 5 + 1;
    const int m   = mp < 10 ? mp + 3 : mp - 9;
    return { yoe + era * 400 + (m <= 2), m, d };
}

std::string iso_date(Day day)
{
    const Civil c = civil(day);
    char        buf[16];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", c.y, c.m, c.d);
    return buf;
}

int weekday(Day day)
{
    return ((day % 7) + 7 + 4) % 7;      // day 0, 1970-01-01, was a Thursday
}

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

} // namespace habits
