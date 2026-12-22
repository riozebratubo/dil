// DIL's `date` value and its calendar: what `Date.*`, `Calendar.*`, `Dil.formatDate`
// and a date's own functions compile to.
//
// A date is a moment on a WALL CLOCK, held as a day and a time in that day, both
// plain ints -- DIL's Int is 32 bits, so a millisecond count since the epoch would
// not fit one -- and the time zone whose clock it is. The zone is the machine's
// own (0, what every date is unless something says otherwise), UTC, a fixed
// offset ("+05:30") or a named IANA zone ("America/Sao_Paulo"). One type serves
// for a calendar day and for an instant; which one it is is decided by what
// reads it (`startOfDay()`, the format it is written with). It is what a .dil's
// `date` is, with a date value's time zones.
//
// Calendar arithmetic (addDays, addMonths, startOfWeek...) moves the wall clock
// and keeps the zone; elapsed time (addSecs, msecsTo...) goes through the instant,
// so "two hours from now" is two hours whatever a DST change does in between. A
// wall-clock time a DST change skips or repeats is resolved when the date is
// turned into an instant: a skipped one is read with the offset before the
// change (02:30 on a spring-forward night is 03:30), a repeated one is the first.
//
// The struct and its comparisons are here so a generated header can hold one and
// compare two for nothing when they are in the same zone. Everything else is in
// dil_date.cpp -- its own translation unit, so an app that never says `date`
// links none of it -- and, for what only some apps use, in dil_date_zone.cpp
// (named zones), dil_date_parse.cpp (Date.fromString) and dil_date_relative.cpp
// ("3 days ago", durations).
//
// Names, formats and the first day of the week come from the active language
// (dil::i18n::current_language(), the first two letters): English, Portuguese,
// Spanish, French, German and Italian, checked against the CLDR locale data (see
// an app's suite), or a CLDR locale the app links (dil_locale.h).
// Any other language reads as English.
#pragma once

#include <limits.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace dil {

struct Date;

// By instant, for two dates in different zones: -1, 0 or 1. What the operators
// below call when the zones differ; an invalid date sorts before every real one.
int date_compare(const Date& a, const Date& b);

struct Date
{
    static constexpr int kInvalid = INT_MIN;

    int days = kInvalid;   // days since 1970-01-01 on the zone's calendar; kInvalid: no date
    int ms   = 0;          // milliseconds since midnight there, 0 .. 86399999
    int zone = 0;          // 0: the machine's zone; else a handle date_zone() gave

    bool valid() const { return days != kInvalid; }

    // Ordered by moment. An invalid date sorts before every real one, so a sort
    // by date puts "never" first and nothing compares as unordered. Two dates in
    // one zone compare their wall clocks; in two, their instants (a date value's
    // rule: 12:00 UTC == 09:00 in Sao Paulo).
    bool operator==(const Date& o) const
    {
        return same_clock(o) ? days == o.days && ms == o.ms : date_compare(*this, o) == 0;
    }
    bool operator!=(const Date& o) const { return !(*this == o); }
    bool operator<(const Date& o) const
    {
        return same_clock(o) ? days < o.days || (days == o.days && ms < o.ms) : date_compare(*this, o) < 0;
    }
    bool operator>(const Date& o) const { return o < *this; }
    bool operator<=(const Date& o) const { return !(o < *this); }
    bool operator>=(const Date& o) const { return !(*this < o); }

private:
    bool same_clock(const Date& o) const { return zone == o.zone || days == kInvalid || o.days == kInvalid; }
};

// One cell of Calendar.days(): what a MonthGrid delegate reads as `model`.
struct CalendarDay
{
    int  day         = 0;       // 1..31
    int  month       = 0;       // 0..11, of the cell's own date -- not of the month shown
    int  year        = 0;
    Date date;                  // midnight of that day
    bool today       = false;
    int  week_number = 0;       // ISO 8601 week of that day

    // Fields, as a repeated block's diff names them: what dilc writes for a struct
    // of a .dil, one bit each in the order dilc declares them.
    static constexpr uint64_t F_day = 1ull << 0, F_month = 1ull << 1, F_year = 1ull << 2,
                              F_date = 1ull << 3, F_today = 1ull << 4, F_week_number = 1ull << 5;

    bool operator==(const CalendarDay& o) const
    {
        return day == o.day && month == o.month && year == o.year && date == o.date &&
               today == o.today && week_number == o.week_number;
    }
    bool operator!=(const CalendarDay& o) const { return !(*this == o); }
};

// One entry of Calendar.weekdays(): what a DayOfWeekRow delegate reads as `model`.
struct WeekdayName
{
    int         day = 0;        // 0 Sunday .. 6 Saturday, whatever the first day of the week is
    std::string short_name;
    std::string narrow_name;
    std::string long_name;

    static constexpr uint64_t F_day = 1ull << 0, F_short_name = 1ull << 1, F_narrow_name = 1ull << 2,
                              F_long_name = 1ull << 3;

    bool operator==(const WeekdayName& o) const
    {
        return day == o.day && short_name == o.short_name && narrow_name == o.narrow_name &&
               long_name == o.long_name;
    }
    bool operator!=(const WeekdayName& o) const { return !(*this == o); }
};

// Locale.LongFormat, ShortFormat and NarrowFormat: what a name or a
// format is asked for as. And Dil.TextDate, Dil.ISODate, Dil.RFC2822Date and
// Dil.ISODateWithMs, which Dil.formatDate and its kin also take -- numbered apart
// from the first three here, since DIL passes both as an int (the usual numbers are 0, 1,
// 8 and 9, which would read as Locale formats).
enum DateFormat
{
    kLongFormat = 0, kShortFormat = 1, kNarrowFormat = 2,
    kTextDate = 256, kISODate = 257, kRFC2822Date = 264, kISODateWithMs = 265,
};

//-----------------------------------------------------------------------------
// Making a date
//-----------------------------------------------------------------------------

// `new Date(year, month, day, hour, minute, second, ms)` as JavaScript reads it:
// `month` is 0-based, and every field may run over or under its range, so
// (2026, 12, 1) is January 2027 and (2026, 8, 0) is the last day of August. On
// the machine's clock; `.withZone()` puts the same wall clock in another zone.
Date date_from_ymd(int year, int month, int day, int hour = 0, int minute = 0, int second = 0,
                   int ms = 0);

// The wall clock now, and midnight today.
Date date_now();
Date date_today();

// The local day as a counter, which moves when the day changes: at midnight, or
// when the clock or the time zone is changed. What dilc makes a binding that
// reads Calendar.days() depend on, so a calendar's "today" follows the date
// rather than staying on the day it was first worked out (an app's calendar,
// 2026-12-10). Date.today() is not tied to it, so a property defaulting to it
// stays assignable. `wake` is
// generated code's dil::want_frame_in: asked for a frame when the day is next
// looked at -- the next local midnight, and never more than an hour away, so a
// daylight-saving change in between costs one more look, not an hour late. The
// first call also adds the counter to dil::globals_epoch()
// (platform::set_day_hooks), which an app that never reads the day never links.
uint32_t date_day_version(void (*wake)(double seconds));

// Whole milliseconds since 1970-01-01T00:00:00Z, the way C++ holds an
// instant, converted through the machine's time zone -- or through `zone`, a
// handle date_zone() gave. The two ends of interop with native code; an invalid
// date is 0 going out.
Date    date_from_epoch_ms(int64_t utc_ms);
Date    date_from_epoch_ms(int64_t utc_ms, int zone);
int64_t date_to_epoch_ms(const Date& d);

//-----------------------------------------------------------------------------
// Reading one. All of these answer 0 for an invalid date.
//-----------------------------------------------------------------------------

int date_year(const Date& d);
int date_month(const Date& d);       // 0..11
int date_day(const Date& d);         // 1..31
int date_weekday(const Date& d);     // 0 Sunday .. 6 Saturday
int date_hours(const Date& d);
int date_minutes(const Date& d);
int date_seconds(const Date& d);
int date_millis(const Date& d);
int date_day_of_year(const Date& d); // 1..366
int date_iso_week(const Date& d);    // ISO 8601, 1..53
int date_iso_week_year(const Date& d);   // the year that week belongs to: 2027-01-01 is in 2026's week 53

// The calendar, for a year (and a month, 0-based, free to run over as in date_from_ymd).
bool date_is_leap_year(int year);
int  date_days_in_month(int year, int month);
int  date_days_in_year(int year);
int  date_weeks_in_year(int year);   // ISO 8601: 52 or 53

//-----------------------------------------------------------------------------
// Arithmetic. An invalid date stays invalid.
//-----------------------------------------------------------------------------

// On the wall clock, keeping the zone.
Date date_start_of_day(const Date& d);
Date date_end_of_day(const Date& d);       // 23:59:59.999
Date date_start_of_week(const Date& d);    // midnight of the active language's first day of the week
Date date_end_of_week(const Date& d);
Date date_start_of_month(const Date& d);
Date date_end_of_month(const Date& d);
Date date_start_of_year(const Date& d);
Date date_end_of_year(const Date& d);
Date date_add_days(const Date& d, int n);
// The same day of the month, clamped to the month's last day: January 31 plus a
// month is February 28 (or 29), not March 3. A year is twelve months, so
// February 29 plus a year is February 28.
Date date_add_months(const Date& d, int n);
Date date_add_years(const Date& d, int n);
// One field replaced, the others kept; a day past the new month's end is its last
// day (withMonth(1) on January 31 is February 28), as in date_add_months. The
// time's fields run over as in date_from_ymd.
Date date_with_year(const Date& d, int year);
Date date_with_month(const Date& d, int month);
Date date_with_day(const Date& d, int day);
Date date_with_time(const Date& d, int hour, int minute, int second = 0, int ms = 0);

// Elapsed time, through the instant: the result's wall clock is wherever that
// many milliseconds later falls in the date's zone.
Date date_add_ms(const Date& d, int64_t ms);

// Whole calendar days, months and years from `a` to `b`: positive when `b` is
// later; a month is whole once its day of the month and time of day are reached
// (January 31 to February 28 is 0 months). `b` is first put in `a`'s zone.
int  date_days_to(const Date& a, const Date& b);
int  date_months_to(const Date& a, const Date& b);
int  date_years_to(const Date& a, const Date& b);
// Elapsed milliseconds from `a` to `b`, through the instants.
int64_t date_ms_to(const Date& a, const Date& b);
bool date_same_day(const Date& a, const Date& b);

//-----------------------------------------------------------------------------
// Time zones
//-----------------------------------------------------------------------------

// A zone's handle for a Date's `zone`, or -1 when there is none of that name:
// "UTC" (also "Z", "GMT"), a fixed offset ("+05:30", "-0300", "UTC+2", "GMT-3")
// or an IANA name ("Europe/Paris"), read from the system's tz data -- the TZif
// files of Android, Linux and macOS, Windows' own ICU (icu.dll, Windows 10 1903
// and later). "" is the machine's zone, 0. dil_date_zone.cpp; the names are
// matched as the tz database spells them, case and all.
int date_zone(const std::string& name);
// The handle UTC always has.
int date_utc_zone();

// The same instant on another zone's clock (toTimeZone): an unknown
// zone gives an invalid date.
Date date_to_zone(const Date& d, const std::string& zone);
Date date_to_zone(const Date& d, int zone);
// The same wall clock, read as another zone's: Date.ymd(2026, 8, 21, 9).withZone("Asia/Tokyo")
// is 9:00 in Tokyo.
Date date_with_zone(const Date& d, const std::string& zone);
Date date_to_utc(const Date& d);
Date date_to_local(const Date& d);
// The wall clock now in a zone; invalid when there is none of that name.
Date date_now_in(const std::string& zone);

// The zone's name: an IANA name, "UTC", or an offset as "+05:30"; for the machine's
// zone, its IANA name (date_local_zone()).
std::string date_zone_id(const Date& d);
// Minutes east of UTC at that moment in the date's zone: -180 in Sao Paulo.
// JavaScript's getTimezoneOffset() is its negation. And whether the zone is on
// daylight-saving time then.
int  date_utc_offset(const Date& d);
bool date_is_dst(const Date& d);

// The machine's zone, by IANA name ("America/Sao_Paulo"); "" when the system does
// not say. Every zone date_zone() knows by name, sorted.
std::string              date_local_zone();
std::vector<std::string> date_zones();
// Reads named zones from `path` instead of the system's: an Android tzdata file
// (the one bionic reads), or a directory of TZif files laid out as
// /usr/share/zoneinfo. For an app that ships its own, and for the tests. Zones
// already looked up keep what they read. False when `path` holds neither.
bool date_use_tzdata(const std::string& path);

//-----------------------------------------------------------------------------
// The active language
//-----------------------------------------------------------------------------

// 0 Sunday or 1 Monday.
int date_first_day_of_week();

// A month (0..11) or a weekday (0 Sunday .. 6 Saturday) by name, as a stand-alone
// word -- what a heading says, not what sits inside a sentence -- in Locale.*Format.
std::string date_month_name(int month, int format);
std::string date_day_name(int day, int format);

// The same in the locale named `locale` (Dil.locale(name).monthName and the
// rest; "" is the active language's): `standalone` false is the word inside a
// date (Locale.monthName -- "января"), true the word alone
// (standaloneMonthName -- "январь"). A locale with no table linked has the
// built-in names of its language, or English's.
std::string date_month_name_in(const std::string& locale, int month, int format, bool standalone);
std::string date_day_name_in(const std::string& locale, int day, int format, bool standalone);

// Dil.formatDate(d, Locale.LongFormat) and Dil.formatDate(d, "dddd d MMMM yyyy").
// Tokens: d dd ddd dddd, M MM MMM MMMM, yy yyyy, h hh H HH m mm s ss z zzz, AP ap
// A a, t (the zone's abbreviation, or "GMT-3"), tt ("-0300"), ttt ("-03:00"),
// tttt (the zone's name), and 'quoted text'. An invalid date is "".
//
// With a format, date_format() writes the date (Dil.formatDate),
// date_time_format() the time of day (Dil.formatTime) and date_format_date_time()
// both (Dil.formatDateTime). `format` may also be kTextDate ("Mon Sep 21 14:05:09
// 2026", English), kISODate ("2026-09-21T14:05:09", with "Z" or "+09:00"
// for any zone but the machine's, as a date writes them), kISODateWithMs
// (".045" after the seconds) or kRFC2822Date ("21 Sep 2026 14:05:09 -0300").
std::string date_format(const Date& d, int format);
std::string date_format(const Date& d, const std::string& pattern);
std::string date_format_date_time(const Date& d, int format);

// JavaScript's toISOString(): the instant in UTC, "2026-09-21T17:05:09.045Z".
std::string date_to_iso_string(const Date& d);

// Dil.locale().timeFormat(Locale.ShortFormat) and Dil.formatTime(d, ...): the
// time of day as the phone writes it. The pattern follows the system's
// 12/24-hour setting when the host has said what it is -- "HH:mm" or
// "h:mm AP", with ":ss" in Locale.LongFormat -- and the language's own habit
// when it has not (English 12-hour, the others 24-hour). Dil.formatTime(d,
// pattern) is date_format() with a pattern. The setting is
// dil::platform::system_24_hour() (dil_screen.h), which the host pushes:
// Android's DateFormat.is24HourFormat(), Windows' short time format.
std::string date_time_pattern(int format);
std::string date_time_format(const Date& d, int format);

// Calendar.days(year, month): the 42 cells (six weeks) a month is drawn in, from
// the first day of the week on or before the 1st -- always with at least one day
// of the month before, as MonthGrid draws it. Calendar.weekdays(): the seven
// weekdays in the order a week is drawn.
std::vector<CalendarDay> date_calendar_days(int year, int month);
std::vector<WeekdayName> date_calendar_weekdays();

//-----------------------------------------------------------------------------
// Reading text (dil_date_parse.cpp)
//-----------------------------------------------------------------------------

// Date.fromString(text): ISO 8601 / RFC 3339 -- "2026-09-21", "2026-09-21T14:05",
// "2026-09-21 14:05:09.045", "20260921T140509", an offset ("Z", "+02:00", "-0300")
// and an IANA zone in brackets ("2026-09-21T14:05+02:00[Europe/Paris]", RFC 9557).
// A date with no offset is on the machine's clock; one with an offset or a zone
// is on that zone's clock (as fromString gives a UTC or offset date),
// `.toLocalTime()` puts it on the machine's. Invalid when the text is not one, or
// names a day that does not exist (February 30).
Date date_from_string(const std::string& text);
// Date.fromString(text, pattern): the text as `pattern` writes it, in the tokens of
// date_format(): numbers, the active language's month and weekday names (and
// English's), AM/PM, and the offset tokens. A field the pattern does not have is
// January, the 1st, midnight; a two-digit year is the one within 50 years of now.
Date date_from_string(const std::string& text, const std::string& pattern);

//-----------------------------------------------------------------------------
// Relative time and durations (dil_date_relative.cpp), in the active language
//-----------------------------------------------------------------------------

// d.toRelative(): how far `d` is from now -- or from `base` -- as a person says it:
// "now", "in 5 minutes", "3 hours ago", "yesterday", "in 2 days", "last week",
// "in 3 months", "2 years ago". Under a minute is "now"; under 45 minutes,
// minutes; on the same calendar day or under 6 hours, hours; then calendar days,
// weeks (from 7 days), months (from a whole calendar month, as monthsTo counts)
// and years -- the unit always the largest whole one, the number rounded down.
std::string date_relative(const Date& d);
std::string date_relative(const Date& d, const Date& base);
// Date.formatRelative(-3, "day"): Intl.RelativeTimeFormat's format() with
// numeric "auto" ("3 days ago"; -1 and 1 are "yesterday" and "tomorrow" where the
// language has words for them). Units: "second", "minute", "hour", "day", "week",
// "month", "year" (and their plurals); "" for any other.
std::string date_format_relative(int value, const std::string& unit);
// Date.formatDuration(ms): a length of time as a clock writes it -- "4:05" (m:ss)
// under an hour, "1:02:03" (h:mm:ss) from one, a "-" before a negative one --
// in the language's digits.
std::string date_format_duration(int64_t ms);

} // namespace dil
