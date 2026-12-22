// "3 days ago", "tomorrow", "1:02:03": relative time and durations in the active
// language. See dil_date.h ("Relative time and durations").
//
// The phrases are CLDR's (what Intl.RelativeTimeFormat says with numeric
// "auto"): a generated locale's when the app links one for the language
// (dil_locale.h), else those of dil_date.cpp's six built-in languages, generated
// into locale/dil_date_relative_builtin.inc by tests/text-layout/gen_locale.py;
// English for any other.
//
// Its own translation unit, so only an app that says one of these links it.
#include "dil/runtime/dil_date.h"
#include "dil/runtime/dil_date_internal.h"
#include "dil/runtime/dil_locale.h"

#include <stdio.h>
#include <string.h>

#include <vector>

namespace dil {

using namespace date_detail;

namespace {

struct BuiltinRelative
{
    const char*        code;
    const char* const* relative;
    const char* const* words;
    int (*plural)(int);
    const char*        group;          // the thousands separator
    int                min_grouping;   // digits the leading group needs: 2 writes 1000 but 10.000
};

#include "dil/runtime/locale/dil_date_relative_builtin.inc"

enum Unit { kSecond, kMinute, kHour, kDayU, kWeek, kMonth, kYear, kUnits };

struct Table
{
    const char* const* relative;
    const char* const* words;
    int (*plural)(int);
    const char*        group;
    int                primary, secondary, min_grouping;
};

Table table()
{
    if (const locale::Data* d = lang_locale())
        if (d->relative && d->relative_words)
            return { d->relative, d->relative_words, d->plural, d->group, d->group_primary, d->group_secondary,
                     d->min_grouping };
    const char* code = lang_code();
    const BuiltinRelative* b = &kBuiltinRelative[0];
    for (const BuiltinRelative& r : kBuiltinRelative)
        if (code && strncmp(code, r.code, 2) == 0)
            b = &r;
    return { b->relative, b->words, b->plural, b->group, 3, 3, b->min_grouping };
}

int unit_of(const std::string& u)
{
    static const char* const kNames[kUnits] = { "second", "minute", "hour", "day", "week", "month", "year" };
    for (int i = 0; i < kUnits; ++i)
    {
        const size_t n = strlen(kNames[i]);
        if (u == kNames[i] || (u.size() == n + 1 && u.compare(0, n, kNames[i]) == 0 && u[n] == 's'))
            return i;
    }
    return -1;
}

// A count as the language writes it in a sentence: CLDR's grouping (Spanish
// and Italian group only from five digits, French with a narrow no-break
// space, Hindi in twos after the first three) and its digits.
std::string count_text(const Table& t, int64_t count)
{
    const std::string ascii = std::to_string(count);
    std::string       out;
    const int         len = (int)ascii.size();
    if (t.primary <= 0 || !t.group || len < t.primary + (t.min_grouping > 0 ? t.min_grouping : 1))
        out = ascii;
    else
    {
        // Where each group starts, from the right: `primary` digits, then `secondary`.
        std::vector<int> cuts;
        for (int at = len - t.primary; at > 0; at -= (t.secondary > 0 ? t.secondary : t.primary))
            cuts.push_back(at);
        size_t next = cuts.size();
        for (int i = 0; i < len; ++i)
        {
            if (next > 0 && i == cuts[next - 1])
            {
                out += t.group;
                --next;
            }
            out += ascii[(size_t)i];
        }
    }
    return native_digits(out);
}

// "in {0} days" with the count written in.
std::string with_count(const Table& t, const char* pattern, int64_t count)
{
    const std::string n = count_text(t, count);
    std::string s = pattern;
    const size_t at = s.find("{0}");
    if (at != std::string::npos)
        s.replace(at, 3, n);
    return s;
}

std::string phrase(int unit, int64_t value)
{
    const Table t = table();
    // -2..2 where the language has a word for it: "yesterday", "next week".
    if (value >= -2 && value <= 2 && t.words)
        if (const char* w = t.words[unit * 5 + 2 + (int)value])
            return w;
    const int64_t count = value < 0 ? -value : value;
    const int     cat   = t.plural ? t.plural((int)(count > 2000000000 ? 2000000000 : count)) : 5;
    const char* const* row = t.relative + unit * 12 + (value < 0 ? 6 : 0);
    const char*        p   = row[cat] ? row[cat] : row[5];
    if (!p)
        return std::string();
    return with_count(t, p, count);
}

} // namespace

std::string date_format_relative(int value, const std::string& unit)
{
    const int u = unit_of(unit);
    return u < 0 ? std::string() : phrase(u, value);
}

std::string date_relative(const Date& d) { return date_relative(d, date_now()); }

std::string date_relative(const Date& d, const Date& base)
{
    if (!d.valid() || !base.valid())
        return std::string();
    const int64_t ms  = date_ms_to(base, d);   // positive: d is later
    const int64_t abs = ms < 0 ? -ms : ms;
    const int     days = date_days_to(date_to_zone(base, d.zone), d);
    const int     sign = ms < 0 ? -1 : 1;

    if (abs < 60000)
        return phrase(kSecond, 0);   // "now"
    if (abs < 45 * 60000)
        return phrase(kMinute, sign * (abs / 60000));
    if (days == 0 || abs < 6 * 3600000LL)
        return phrase(kHour, sign * (abs / 3600000 > 0 ? abs / 3600000 : 1));
    const int ad = days < 0 ? -days : days;
    if (ad < 7)
        return phrase(kDayU, days);
    const int months = date_months_to(date_to_zone(base, d.zone), d);
    if (months == 0)
        return phrase(kWeek, days / 7);
    if (months > -12 && months < 12)
        return phrase(kMonth, months);
    return phrase(kYear, months / 12);
}

std::string date_format_duration(int64_t ms)
{
    const bool    neg = ms < 0;
    const int64_t a   = neg ? -(ms / 1000) : ms / 1000;   // whole seconds
    const int64_t h = a / 3600, m = a / 60 % 60, s = a % 60;
    char          buf[48];
    if (h > 0)
        snprintf(buf, sizeof(buf), "%s%lld:%02d:%02d", neg ? "-" : "", (long long)h, (int)m, (int)s);
    else
        snprintf(buf, sizeof(buf), "%s%d:%02d", neg && a > 0 ? "-" : "", (int)m, (int)s);
    return native_digits(buf);
}

} // namespace dil
