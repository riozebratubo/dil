// Date.fromString: ISO 8601 / RFC 3339 / RFC 9557 text, and text a date pattern
// writes. See dil_date.h ("Reading text").
//
// Its own translation unit, so only an app that reads dates out of text links it.
#include "dil/runtime/dil_date.h"
#include "dil/runtime/dil_date_internal.h"
#include "dil/runtime/dil_unicode.h"

#include <ctype.h>
#include <string.h>

namespace dil {

using namespace date_detail;

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }

// Exactly `n` digits at `i`.
bool fixed_digits(const std::string& s, size_t& i, int n, int& out)
{
    if (i + (size_t)n > s.size())
        return false;
    int v = 0;
    for (int k = 0; k < n; ++k)
    {
        if (!digit(s[i + (size_t)k]))
            return false;
        v = v * 10 + (s[i + (size_t)k] - '0');
    }
    out = v;
    i += (size_t)n;
    return true;
}

// `least` to `most` digits at `i`.
bool some_digits(const std::string& s, size_t& i, int least, int most, int& out)
{
    int    v = 0;
    size_t k = 0;
    while (i + k < s.size() && (int)k < most && digit(s[i + k]))
        v = v * 10 + (s[i + k++] - '0');
    if ((int)k < least)
        return false;
    out = v;
    i += k;
    return true;
}

// A fraction of a second after '.' or ',', as milliseconds (truncated).
void fraction(const std::string& s, size_t& i, int& ms)
{
    if (i >= s.size() || (s[i] != '.' && s[i] != ','))
        return;
    size_t k = i + 1;
    int    v = 0, n = 0;
    while (k < s.size() && digit(s[k]))
    {
        if (n < 3)
            v = v * 10 + (s[k] - '0'), ++n;
        ++k;
    }
    if (k == i + 1)
        return;
    while (n < 3)
        v *= 10, ++n;
    ms = v;
    i  = k;
}

// "Z", "+02:00", "+0200", "+02", "-03"; in ms east of UTC.
bool iso_offset(const std::string& s, size_t& i, int64_t& off, bool& utc)
{
    if (i < s.size() && (s[i] == 'Z' || s[i] == 'z'))
    {
        ++i;
        off = 0;
        utc = true;
        return true;
    }
    if (i >= s.size() || (s[i] != '+' && s[i] != '-' && strncmp(s.c_str() + i, "\xE2\x88\x92", 3) != 0))
        return false;
    int sign = s[i] == '-' || s[i] == '\xE2' ? -1 : 1;
    i += s[i] == '\xE2' ? 3 : 1;   // U+2212 MINUS SIGN, which ISO 8601 allows
    int h = 0, m = 0;
    if (!fixed_digits(s, i, 2, h))
        return false;
    if (i < s.size() && s[i] == ':')
    {
        ++i;
        if (!fixed_digits(s, i, 2, m))
            return false;
    }
    else
        fixed_digits(s, i, 2, m);
    // Seconds in an offset (RFC 9557 allows them): read and dropped.
    if (i < s.size() && s[i] == ':' && i + 2 < s.size() && digit(s[i + 1]))
    {
        int sec = 0;
        ++i;
        fixed_digits(s, i, 2, sec);
    }
    if (h > 23 || m > 59)
        return false;
    off = sign * ((int64_t)h * 3600000 + (int64_t)m * 60000);
    utc = false;
    return true;
}

// The day a year, month (1..12) and day name, when it exists.
bool day_of(int64_t y, int m, int d, int64_t& days)
{
    if (m < 1 || m > 12 || d < 1 || y > 5000000 || y < -5000000 || d > date_days_in_month((int)y, m - 1))
        return false;
    days = days_from_civil(y, m, d);
    return true;
}

// Puts a parsed wall clock in its zone: an IANA one in brackets (the instant the
// offset fixes, when there is one too), else the offset's, else the machine's.
Date place(int64_t days, int64_t ms, bool has_offset, int64_t off, bool utc, const std::string& bracket)
{
    if (!bracket.empty())
    {
        const int z = date_zone(bracket);
        if (z < 0)
            return Date{};
        if (has_offset)
            return date_from_epoch_ms(days * kDay + ms - off, z);
        return make(days, ms, z);
    }
    if (has_offset)
    {
        const int z = utc || off == 0 ? date_utc_zone() : fixed_zone(offset_text(off, true));
        return make(days, ms, z);
    }
    return make(days, ms, 0);
}

//-----------------------------------------------------------------------------
// Names, for a pattern
//-----------------------------------------------------------------------------

// The longest of `names` (lower-cased) that `s` starts with at `i`, folding case.
int match_name(const std::string& lower, size_t& i, const char* const* names, int count)
{
    int    best = -1;
    size_t len  = 0;
    for (int k = 0; k < count; ++k)
    {
        if (!names[k] || !*names[k])
            continue;
        const std::string n = uni::lower(names[k]);
        if (n.size() > len && lower.compare(i, n.size(), n) == 0)
            best = k, len = n.size();
    }
    if (best >= 0)
        i += len;
    return best;
}

int match_names(const std::string& lower, size_t& i, std::initializer_list<const char* const*> lists, int count)
{
    int    best = -1;
    size_t end  = i;
    for (const char* const* l : lists)
    {
        size_t k = i;
        const int r = match_name(lower, k, l, count);
        if (r >= 0 && k > end)
            best = r, end = k;
    }
    i = end;
    return best;
}

} // namespace

//-----------------------------------------------------------------------------
// ISO 8601
//-----------------------------------------------------------------------------

Date date_from_string(const std::string& text)
{
    // Leading and trailing blanks are not the date's.
    size_t a = 0, b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t' || text[a] == '\n' || text[a] == '\r'))
        ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\n' || text[b - 1] == '\r'))
        --b;
    const std::string s = text.substr(a, b - a);
    size_t            i = 0;

    // The date: YYYY-MM-DD, YYYYMMDD, +YYYYYY-MM-DD, YYYY-MM, YYYY-Www-D, YYYY-DDD.
    int64_t y = 0;
    int     yy = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-'))
    {
        const int sign = s[i++] == '-' ? -1 : 1;
        if (!fixed_digits(s, i, 6, yy) || (sign < 0 && yy == 0))
            return Date{};
        y = (int64_t)sign * yy;
    }
    else
    {
        if (!fixed_digits(s, i, 4, yy))
            return Date{};
        y = yy;
    }
    int64_t days = 0;
    if (i < s.size() && s[i] == '-')
    {
        ++i;
        int m = 0, d = 1;
        if (i < s.size() && s[i] == 'W')
        {
            // A week date: the Monday of ISO week `w`, then the weekday 1..7.
            ++i;
            int w = 0, wd = 1;
            if (!fixed_digits(s, i, 2, w))
                return Date{};
            if (i < s.size() && s[i] == '-')
            {
                ++i;
                if (!fixed_digits(s, i, 1, wd))
                    return Date{};
            }
            if (w < 1 || w > date_weeks_in_year((int)y) || wd < 1 || wd > 7)
                return Date{};
            const int jan4 = days_from_civil(y, 1, 4);
            days           = (int64_t)jan4 - (weekday_of(jan4) + 6) % 7 + (w - 1) * 7 + (wd - 1);
        }
        else
        {
            size_t k = i;
            int    n = 0;
            if (fixed_digits(s, k, 3, n) && (k == s.size() || !digit(s[k])))
            {
                // An ordinal date: the day of the year.
                i = k;
                if (n < 1 || n > date_days_in_year((int)y))
                    return Date{};
                days = (int64_t)days_from_civil(y, 1, 1) + n - 1;
            }
            else
            {
                if (!fixed_digits(s, i, 2, m))
                    return Date{};
                if (i < s.size() && s[i] == '-')
                {
                    ++i;
                    if (!fixed_digits(s, i, 2, d))
                        return Date{};
                }
                if (!day_of(y, m, d, days))
                    return Date{};
            }
        }
    }
    else
    {
        int m = 0, d = 0;
        if (!fixed_digits(s, i, 2, m) || !fixed_digits(s, i, 2, d) || !day_of(y, m, d, days))
            return Date{};
    }

    // The time: THH:MM:SS.sss, or THHMMSS; a blank instead of the T, as RFC 3339 allows.
    int64_t ms = 0;
    if (i < s.size() && (s[i] == 'T' || s[i] == 't' || s[i] == ' '))
    {
        ++i;
        int h = 0, mi = 0, sec = 0, frac = 0;
        if (!fixed_digits(s, i, 2, h))
            return Date{};
        const bool colon = i < s.size() && s[i] == ':';
        if (colon)
        {
            ++i;
            if (!fixed_digits(s, i, 2, mi))
                return Date{};
            if (i < s.size() && s[i] == ':')
            {
                ++i;
                if (!fixed_digits(s, i, 2, sec))
                    return Date{};
                fraction(s, i, frac);
            }
        }
        else if (fixed_digits(s, i, 2, mi) && fixed_digits(s, i, 2, sec))
            fraction(s, i, frac);
        // 24:00 is the end of the day: the next one's midnight.
        if (h == 24 && mi == 0 && sec == 0 && frac == 0)
            h = 24;
        else if (h > 23 || mi > 59 || sec > 60)
            return Date{};
        if (sec == 60)   // a leap second, which DIL's clock does not have: the second before it
            sec = 59;
        ms = (int64_t)h * 3600000 + mi * 60000 + sec * 1000 + frac;
    }

    int64_t off = 0;
    bool    utc = false, has_offset = false;
    if (i < s.size() && s[i] != '[')
    {
        if (!iso_offset(s, i, off, utc))
            return Date{};
        has_offset = true;
    }

    // RFC 9557: "[Europe/Paris]" (or "[!Europe/Paris]"), and annotations such
    // as "[u-ca=gregory]", which are not a zone and are let be.
    std::string bracket;
    while (i < s.size() && s[i] == '[')
    {
        const size_t e = s.find(']', i);
        if (e == std::string::npos)
            return Date{};
        std::string inner = s.substr(i + 1, e - i - 1);
        if (!inner.empty() && inner[0] == '!')
            inner = inner.substr(1);
        if (inner.find('=') == std::string::npos)
        {
            if (!bracket.empty() || inner.empty())
                return Date{};
            bracket = inner;
        }
        i = e + 1;
    }
    if (i != s.size())
        return Date{};
    return place(days, ms, has_offset, off, utc, bracket);
}

//-----------------------------------------------------------------------------
// A pattern
//-----------------------------------------------------------------------------

Date date_from_string(const std::string& text, const std::string& p)
{
    LangNames here, en;
    lang_names(here);
    english_names(en);
    // Names are matched without regard to case, on a lower-cased copy that the
    // text's offsets still index -- so case is folded only when that keeps every
    // character's length, as it does for all but a few letters ("İ").
    std::string lower = uni::lower(text);
    if (lower.size() != text.size())
        lower = text;

    // "h" is a 12-hour clock when the pattern has an AM/PM marker, as in formatting.
    bool meridiem = false;
    {
        bool quoted = false;
        for (char c : p)
            if (c == '\'')
                quoted = !quoted;
            else if (!quoted && (c == 'A' || c == 'a'))
                meridiem = true;
    }

    int64_t     year = 0;
    int         month = 1, day = 1, hour = 0, minute = 0, second = 0, ms = 0, weekday = -1, pm = -1;
    bool        has_year = false, has_month = false, has_day = false, yy = false;
    // Which clock the hour was read on: 'h' with a marker is 12-hour, 'H' is
    // always 24-hour (review 2026-11-21c: "HH:mm AP" refused "14:30 PM").
    bool        hour12 = false, hour24 = false;
    bool        has_offset = false, utc = false;
    int64_t     off = 0;
    std::string zone_name;

    size_t i = 0;
    // The pattern's literal text, and a run of blanks in the text for one in the pattern.
    auto literal = [&](char c) {
        if (c == ' ')
        {
            if (i >= text.size() || text[i] != ' ')
                return false;
            while (i < text.size() && text[i] == ' ')
                ++i;
            return true;
        }
        if (i >= text.size() || text[i] != c)
            return false;
        ++i;
        return true;
    };

    for (size_t k = 0; k < p.size();)
    {
        const char c = p[k];
        if (c == '\'')
        {
            if (k + 1 < p.size() && p[k + 1] == '\'')
            {
                if (!literal('\''))
                    return Date{};
                k += 2;
                continue;
            }
            for (++k; k < p.size(); ++k)
            {
                if (p[k] == '\'' && k + 1 < p.size() && p[k + 1] == '\'')
                {
                    if (!literal('\''))
                        return Date{};
                    ++k;
                }
                else if (p[k] == '\'')
                    break;
                else if (!literal(p[k]))
                    return Date{};
            }
            if (k < p.size())
                ++k;
            continue;
        }

        size_t run = 1;
        while (k + run < p.size() && p[k + run] == c)
            ++run;

        int v = 0;
        switch (c)
        {
        case 'd':
            if (run >= 3)
            {
                const bool  lng = run >= 4;
                weekday         = lng ? match_names(lower, i, { here.days, en.days }, 7)
                                      : match_names(lower, i, { here.days_short_fmt, here.days_short, en.days_short }, 7);
                if (weekday < 0)
                    return Date{};
                k += lng ? 4 : 3;
                continue;
            }
            if (!(run == 1 ? some_digits(text, i, 1, 2, v) : fixed_digits(text, i, 2, v)))
                return Date{};
            day = v, has_day = true;
            k += run;
            continue;
        case 'M':
            if (run >= 3)
            {
                // A long name where a short one is asked, and the other way round,
                // is still the month.
                const int m = match_names(lower, i,
                                          { here.months, here.months_alone, here.months_short,
                                            here.months_short_alone, en.months, en.months_short },
                                          12);
                if (m < 0)
                    return Date{};
                month = m + 1, has_month = true;
                k += run >= 4 ? 4 : 3;
                continue;
            }
            if (!(run == 1 ? some_digits(text, i, 1, 2, v) : fixed_digits(text, i, 2, v)))
                return Date{};
            month = v, has_month = true;
            k += run;
            continue;
        case 'y':
            if (run >= 4)
            {
                int sign = 1;
                if (i < text.size() && (text[i] == '-' || text[i] == '+'))
                    sign = text[i++] == '-' ? -1 : 1;
                // Up to six digits, for years past 9999 -- but four
                // reads it, when the field after it is digits too with nothing
                // between: "yyyyMMdd" read "202611" of "20261105" as the year
                // and failed (review 2026-11-05d).
                const size_t after = k + 4;
                const char   next  = after < p.size() ? p[after] : '\0';
                size_t       mrun  = 0;
                while (next == 'M' && after + mrun < p.size() && p[after + mrun] == 'M')
                    ++mrun;
                const bool packed = (next != '\0' && strchr("dyhHmsz", next) != nullptr) ||
                                    (next == 'M' && mrun < 3);
                if (!some_digits(text, i, 4, packed ? 4 : 6, v))
                    return Date{};
                year = (int64_t)sign * v, has_year = true;
                k += 4;
                continue;
            }
            if (run >= 2)
            {
                if (!fixed_digits(text, i, 2, v))
                    return Date{};
                year = v, has_year = true, yy = true;
                k += 2;
                continue;
            }
            if (!literal(c))
                return Date{};
            ++k;
            continue;
        case 'h':
        case 'H':
        case 'm':
        case 's':
        {
            if (!(run == 1 ? some_digits(text, i, 1, 2, v) : fixed_digits(text, i, 2, v)))
                return Date{};
            if (c == 'm')
                minute = v;
            else if (c == 's')
                second = v;
            else
            {
                hour = v;
                hour12 = c == 'h' && meridiem;
                hour24 = !hour12;
            }
            k += run > 2 ? 2 : run;
            if (c == 'h' && meridiem && (v < 1 || v > 12))
                return Date{};
            continue;
        }
        case 'z':
        {
            const int want = run >= 3 ? 3 : 1;
            const size_t from = i;
            if (!some_digits(text, i, want, 3, v))
                return Date{};
            for (size_t n = i - from; n < 3; ++n)
                v *= 10;   // "5" is half a second
            ms = v;
            k += run > 3 ? 3 : run;
            continue;
        }
        case 'A':
        case 'a':
        {
            const char* const marks_here[2] = { here.am, here.pm };
            const char* const marks_en[2]   = { en.am, en.pm };
            pm = match_names(lower, i, { marks_here, marks_en }, 2);
            if (pm < 0)
                return Date{};
            k += k + 1 < p.size() && (p[k + 1] == 'P' || p[k + 1] == 'p') ? 2 : 1;
            continue;
        }
        case 't':
        {
            const size_t n = run > 4 ? 4 : run;
            if (n == 4)
            {
                // A zone's name; or an offset, as tttt writes a zone with none.
                size_t e = i;
                while (e < text.size() && (isalnum((unsigned char)text[e]) || text[e] == '/' || text[e] == '_' ||
                                           text[e] == '+' || text[e] == '-' || text[e] == ':'))
                    ++e;
                zone_name = text.substr(i, e - i);
                if (zone_name.empty() || date_zone(zone_name) < 0)
                    return Date{};
                i = e;
            }
            else
            {
                // "Z", "UTC", "GMT", "GMT-3", "-0300", "-03:00", and an abbreviation
                // only as far as UTC and GMT go.
                bool gmt = false;
                if (lower.compare(i, 3, "utc") == 0 || lower.compare(i, 3, "gmt") == 0)
                    i += 3, gmt = true;
                if (gmt && (i >= text.size() || (text[i] != '+' && text[i] != '-')))
                    off = 0, utc = true;
                else if (gmt)
                {
                    // GMT-3, GMT+5:30
                    const int sign = text[i++] == '-' ? -1 : 1;
                    int       h = 0, m = 0;
                    if (!some_digits(text, i, 1, 2, h))
                        return Date{};
                    if (i < text.size() && text[i] == ':' && (++i, !fixed_digits(text, i, 2, m)))
                        return Date{};
                    off = sign * ((int64_t)h * 3600000 + (int64_t)m * 60000);
                }
                else if (!iso_offset(text, i, off, utc))
                    return Date{};
                has_offset = true;
            }
            k += n;
            continue;
        }
        default:
            break;
        }
        for (size_t r = 0; r < run; ++r)
            if (!literal(c))
                return Date{};
        k += run;
    }
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n'))
        ++i;
    if (i != text.size())
        return Date{};

    // The fields the pattern does not have: today's date for a pattern with no
    // date at all, else January, the 1st, this year.
    const Date today = date_today();
    if (!has_year && !has_month && !has_day && weekday < 0)
    {
        year  = date_year(today);
        month = date_month(today) + 1;
        day   = date_day(today);
    }
    else if (!has_year)
        year = date_year(today);
    if (yy)
    {
        // The year ending in those two digits that is within 50 years of now.
        const int now = date_year(today);
        int64_t   y   = now - ((now % 100) + 100) % 100 + year;
        if (y > now + 50)
            y -= 100;
        else if (y <= now - 50)
            y += 100;
        year = y;
    }
    if (pm >= 0 && hour12)
    {
        if (hour < 1 || hour > 12)
            return Date{};
        hour = hour % 12 + (pm ? 12 : 0);
    }
    // On a 24-hour clock the marker only has to agree with the hour:
    // "14:30 AM" contradicts itself, as a weekday that is not the date's does.
    else if (pm >= 0 && hour24 && (hour < 12) != (pm == 0))
        return Date{};
    if (hour > 23 || minute > 59 || second > 59)
        return Date{};
    int64_t days = 0;
    if (!day_of(year, month, day, days))
        return Date{};
    // A weekday that is not that day's is text that contradicts itself.
    if (weekday >= 0 && weekday_of((int)days) != weekday)
        return Date{};
    const int64_t t = (int64_t)hour * 3600000 + minute * 60000 + second * 1000 + ms;
    return place(days, t, has_offset, off, utc, zone_name);
}

} // namespace dil
