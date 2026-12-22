// dil_date's time zones, text reading, relative time and the arithmetic beyond
// dil_date.cpp's first set (an app's suite has that one):
//
//   - every offset change of 16 zones from 1900 to 2060 against node's ICU
//     (oracle.txt, oracle.js), read from tzdata-mini (Android's tzdata format,
//     TZif inside) or from the system's own zones -- Windows' icu.dll;
//   - Intl.RelativeTimeFormat's phrases in ten languages, the six built in and
//     four CLDR locales linked as an app's LOCALES would;
//   - ISO/RFC/Text formats and zone tokens as recorded;
//   - ISO 8601 and pattern parsing, wall-clock vs elapsed arithmetic across DST.
//
//   tests\runtime-date\date-modern-test.ps1
//   date-modern-test.exe <oracle.txt> <tzdata-mini | system>

#include "dil/runtime/dil_date.h"
#include "dil/runtime/dil_date_internal.h"
#include "dil/runtime/dil_i18n.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

static int failures = 0;
static int checks   = 0;

static void expect(const std::string& what, const std::string& got, const std::string& want)
{
    ++checks;
    if (got == want)
        return;
    ++failures;
    std::printf("FAIL %s: got \"%s\", wanted \"%s\"\n", what.c_str(), got.c_str(), want.c_str());
}

static void expect_int(const std::string& what, long long got, long long want)
{
    expect(what, std::to_string(got), std::to_string(want));
}

static const char* kIso = "yyyy-MM-dd HH:mm:ss.zzz";

static std::string iso(const dil::Date& d) { return d.valid() ? dil::date_format(d, kIso) : "invalid"; }

// What a date reads as, its zone included: "2026-09-21 14:05:09.000 -03:00".
static std::string full(const dil::Date& d) { return d.valid() ? dil::date_format(d, "yyyy-MM-dd HH:mm:ss.zzz ttt") : "invalid"; }

static dil::Date in(const char* zone, int y, int m, int d, int h = 0, int mi = 0, int s = 0, int ms = 0)
{
    return dil::date_with_zone(dil::date_from_ymd(y, m, d, h, mi, s, ms), zone);
}

//-----------------------------------------------------------------------------
// The oracle
//-----------------------------------------------------------------------------

static void check_oracle(const char* path, bool system)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        std::printf("FAIL cannot read %s\n", path);
        ++failures;
        return;
    }
    std::string line, zone;
    int64_t     prev = 0;
    int         handle = -1, zone_fail = 0, rel_fail = 0, transitions = 0, phrases = 0;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;
        if (line[0] == '#')
        {
            std::printf("oracle: %s\n", line.c_str() + 2);
            continue;
        }
        std::istringstream ss(line);
        std::string        kind;
        ss >> kind;
        if (kind == "Z")
        {
            std::string name;
            long long   t = 0, off = 0;
            ss >> name >> t >> off;
            const bool first = name != zone;
            if (first)
            {
                zone   = name;
                handle = dil::date_zone(name);
                if (handle <= 0)
                {
                    ++failures;
                    std::printf("FAIL zone %s is not known\n", name.c_str());
                }
            }
            if (handle <= 0)
                continue;
            ++transitions;
            const int64_t at  = dil::date_detail::zone_offset(handle, t * 1000);
            const int64_t bef = dil::date_detail::zone_offset(handle, (t - 1) * 1000);
            // The system's zones may be of another tz release than node's: a
            // difference there is reported, and only counted against the bundle.
            bool bad = at != off * 1000 || (!first && bef != prev * 1000);
            if (bad)
            {
                if (!system)
                    ++failures;
                if (++zone_fail <= 20)
                    std::printf("%s %s at %lld: offset %lld s (before %lld s), node says %lld s (before %lld s)\n",
                                system ? "DIFF" : "FAIL", name.c_str(), t, (long long)(at / 1000),
                                (long long)(bef / 1000), off, first ? off : prev);
            }
            ++checks;
            // The wall clock of that moment reads back as it -- or, in an hour
            // that happens twice, as its first time.
            for (int64_t probe : { t * 1000, t * 1000 - 1, t * 1000 + 3600000 })
            {
                const dil::Date w    = dil::date_from_epoch_ms(probe, handle);
                const int64_t   back = dil::date_to_epoch_ms(w);
                ++checks;
                if (back != probe && !(back < probe && dil::date_from_epoch_ms(back, handle) == w))
                {
                    if (!system)
                        ++failures;
                    if (++zone_fail <= 20)
                        std::printf("%s %s: %lld -> %s -> %lld\n", system ? "DIFF" : "FAIL", name.c_str(),
                                    (long long)probe, full(w).c_str(), (long long)back);
                }
            }
            prev = off;
        }
        else if (kind == "R")
        {
            std::string lang, unit;
            int         v = 0;
            ss >> lang >> v >> unit;
            std::string text;
            std::getline(ss, text);
            if (!text.empty() && text[0] == ' ')
                text.erase(0, 1);
            dil::i18n::set_language(lang.c_str());
            const std::string got = dil::date_format_relative(v, unit);
            ++checks;
            ++phrases;
            if (got != text)
            {
                ++failures;
                if (++rel_fail <= 30)
                    std::printf("FAIL relative %s %d %s: got \"%s\", node says \"%s\"\n", lang.c_str(), v,
                                unit.c_str(), got.c_str(), text.c_str());
            }
        }
    }
    dil::i18n::set_language("en");
    std::printf("oracle: %d transitions (%d differ), %d phrases (%d differ)\n", transitions, zone_fail, phrases,
                rel_fail);
}

//-----------------------------------------------------------------------------
// Zones
//-----------------------------------------------------------------------------

static void check_zones(bool system)
{
    // Names.
    expect_int("UTC by name", dil::date_zone("UTC"), dil::date_utc_zone());
    expect_int("Z is UTC", dil::date_zone("Z"), dil::date_utc_zone());
    expect_int("+00:00 is UTC", dil::date_zone("+00:00"), dil::date_utc_zone());
    expect_int("the machine's zone", dil::date_zone(""), 0);
    expect("a fixed offset's name", dil::date_detail::zone_id(dil::date_zone("+0530")), "+05:30");
    expect("UTC+2", dil::date_detail::zone_id(dil::date_zone("UTC+2")), "+02:00");
    expect("GMT-3", dil::date_detail::zone_id(dil::date_zone("GMT-3")), "-03:00");
    expect_int("one handle a name", dil::date_zone("+05:30"), dil::date_zone("+0530"));
    expect_int("no such zone", dil::date_zone("Mars/Olympus_Mons"), -1);
    expect_int("no way out of the directory", dil::date_zone("../../etc/passwd"), -1);
    expect_int("+25:00 is no offset", dil::date_zone("+25:00"), -1);
    expect("to an unknown zone", iso(dil::date_to_zone(dil::date_now(), "Nowhere/Land")), "invalid");

    // The same instant on two clocks, and comparisons across zones.
    const dil::Date sp  = in("America/Sao_Paulo", 2026, 8, 21, 14, 5, 9, 45);
    const dil::Date utc = dil::date_to_utc(sp);
    expect("Sao Paulo to UTC", full(utc), "2026-09-21 17:05:09.045 +00:00");
    expect("to Tokyo", full(dil::date_to_zone(sp, "Asia/Tokyo")), "2026-09-22 02:05:09.045 +09:00");
    expect("to Kolkata", full(dil::date_to_zone(sp, "Asia/Kolkata")), "2026-09-21 22:35:09.045 +05:30");
    // Chatham is on +12:45 until its daylight time starts, on the last Sunday of September.
    expect("to Chatham", full(dil::date_to_zone(sp, "Pacific/Chatham")), "2026-09-22 05:50:09.045 +12:45");
    expect("to Chatham in October", full(dil::date_to_zone(dil::date_add_days(sp, 14), "Pacific/Chatham")),
           "2026-10-06 06:50:09.045 +13:45");
    expect_int("equal across zones", sp == utc, 1);
    expect_int("not less across zones", sp < utc, 0);
    expect_int("earlier across zones", in("Asia/Tokyo", 2026, 8, 22, 2) < sp, 1);
    expect_int("later across zones", in("Asia/Tokyo", 2026, 8, 22, 3) > sp, 1);
    expect_int("instant", (long long)dil::date_to_epoch_ms(sp), 1790010309045LL);
    expect("from the instant", full(dil::date_from_epoch_ms(1790010309045LL, dil::date_zone("Europe/Paris"))),
           "2026-09-21 19:05:09.045 +02:00");
    expect_int("offset", dil::date_utc_offset(sp), -180);
    expect_int("UTC offset", dil::date_utc_offset(utc), 0);
    expect_int("daylight time in Paris in July", dil::date_is_dst(in("Europe/Paris", 2026, 6, 1, 12)), 1);
    expect_int("no daylight time in Paris in January", dil::date_is_dst(in("Europe/Paris", 2026, 0, 1, 12)), 0);
    expect("zone id", dil::date_zone_id(sp), "America/Sao_Paulo");
    expect("UTC's id", dil::date_zone_id(utc), "UTC");
    expect_int("same day across zones", dil::date_same_day(sp, dil::date_to_zone(sp, "Asia/Tokyo")), 1);
    expect_int("days to across zones", dil::date_days_to(sp, dil::date_to_zone(sp, "Asia/Tokyo")), 0);
    expect("local and back", full(dil::date_to_zone(dil::date_to_local(sp), "America/Sao_Paulo")), full(sp));

    // A wall clock a DST change skips is read with the offset before it, so it
    // moves forward by the gap; one it repeats is its first time.
    expect("New York's skipped hour", full(dil::date_to_utc(in("America/New_York", 2026, 2, 8, 2, 30))),
           "2026-03-08 07:30:00.000 +00:00");
    expect("New York's repeated hour", full(dil::date_to_utc(in("America/New_York", 2026, 10, 1, 1, 30))),
           "2026-11-01 05:30:00.000 +00:00");
    expect("Paris's skipped hour", full(dil::date_to_utc(in("Europe/Paris", 2026, 2, 29, 2, 30))),
           "2026-03-29 01:30:00.000 +00:00");
    expect("Lord Howe's half hour", full(dil::date_to_utc(in("Australia/Lord_Howe", 2026, 9, 4, 2, 15))),
           "2026-10-03 15:45:00.000 +00:00");
    expect("Apia skipped December 30, 2011", full(dil::date_to_zone(in("Pacific/Apia", 2011, 11, 29, 23, 59), "Pacific/Apia")),
           "2011-12-29 23:59:00.000 -10:00");
    expect("...and the minute after", full(dil::date_add_ms(in("Pacific/Apia", 2011, 11, 29, 23, 59), 60000)),
           "2011-12-31 00:00:00.000 +14:00");

    // Calendar arithmetic keeps the wall clock; elapsed time goes through the instant.
    const dil::Date ny = in("America/New_York", 2026, 2, 7, 12);
    expect("a day later across DST", full(dil::date_add_days(ny, 1)), "2026-03-08 12:00:00.000 -04:00");
    expect("24 hours later across DST", full(dil::date_add_ms(ny, 24 * 3600000LL)), "2026-03-08 13:00:00.000 -04:00");
    expect_int("that day is 23 hours", (long long)dil::date_ms_to(ny, dil::date_add_days(ny, 1)), 23 * 3600000LL);
    expect("2 hours through the gap", full(dil::date_add_ms(in("America/New_York", 2026, 2, 8, 1), 2 * 3600000LL)),
           "2026-03-08 04:00:00.000 -04:00");

    // The zone tokens.12 writes them for Sao Paulo ("GMT-3" for a zone
    // whose tz abbreviation is a number).
    expect("t", dil::date_format(sp, "t"), "GMT-3");
    expect("tt", dil::date_format(sp, "tt"), "-0300");
    expect("ttt", dil::date_format(sp, "ttt"), "-03:00");
    expect("tttt", dil::date_format(sp, "tttt"), "America/Sao_Paulo");
    expect("t of UTC", dil::date_format(utc, "t"), "UTC");
    expect("t of +05:30", dil::date_format(dil::date_to_zone(sp, "+05:30"), "t tttt"), "GMT+5:30 +05:30");
    expect("ttttt", dil::date_format(sp, "ttttt"), "America/Sao_PauloGMT-3");
    if (!system)
        expect("t from the tz data", dil::date_format(in("Europe/Paris", 2026, 6, 1), "t"), "CEST");

    // Which zones there are.
    const std::vector<std::string> zones = dil::date_zones();
    auto has = [&](const char* z) {
        for (const std::string& s : zones)
            if (s == z)
                return true;
        return false;
    };
    expect_int("zones has Paris", has("Europe/Paris"), 1);
    expect_int("zones has UTC", has("UTC"), 1);
    expect_int("zones leaves out legacy names", has("US/Eastern") || has("EST5EDT"), 0);
    if (system)
    {
        expect_int("a system has hundreds of zones", zones.size() > 300, 1);
        std::printf("the machine's zone: %s; %d zones\n", dil::date_local_zone().c_str(), (int)zones.size());
    }
    else
        expect_int("the bundle's zones", (long long)zones.size(), 17);
}

//-----------------------------------------------------------------------------
// Formats
//-----------------------------------------------------------------------------

static void check_formats()
{
    dil::i18n::set_language("pt");   // the fixed formats are English whatever the language
    const dil::Date local = dil::date_from_ymd(2026, 8, 21, 14, 5, 9, 45);
    const dil::Date sp    = dil::date_with_zone(local, "America/Sao_Paulo");
    const dil::Date utc   = dil::date_with_zone(local, "UTC");
    // the reference, a local date in Sao Paulo (tests/runtime-date notes).
    expect("ISODate", dil::date_format_date_time(local, dil::kISODate), "2026-09-21T14:05:09");
    expect("ISODateWithMs", dil::date_format_date_time(local, dil::kISODateWithMs), "2026-09-21T14:05:09.045");
    expect("RFC2822Date", dil::date_format_date_time(sp, dil::kRFC2822Date), "21 Sep 2026 14:05:09 -0300");
    expect("TextDate", dil::date_format_date_time(local, dil::kTextDate), "Mon Sep 21 14:05:09 2026");
    expect("ISODate, the date", dil::date_format(local, dil::kISODate), "2026-09-21");
    expect("ISODate, the time", dil::date_time_format(local, dil::kISODate), "14:05:09");
    expect("RFC2822Date, the date", dil::date_format(local, dil::kRFC2822Date), "21 Sep 2026");
    expect("RFC2822Date, the time", dil::date_time_format(local, dil::kRFC2822Date), "14:05:09");
    expect("TextDate, the date", dil::date_format(local, dil::kTextDate), "Mon Sep 21 2026");
    expect("TextDate, the time", dil::date_time_format(local, dil::kTextDate), "14:05:09");
    expect("ISODate in a zone", dil::date_format_date_time(sp, dil::kISODate), "2026-09-21T14:05:09-03:00");
    expect("ISODate in UTC", dil::date_format_date_time(utc, dil::kISODate), "2026-09-21T14:05:09Z");
    expect("ISODate before year 0", dil::date_format_date_time(dil::date_from_ymd(-50, 0, 1), dil::kISODate), "");
    expect("toISOString", dil::date_to_iso_string(sp), "2026-09-21T17:05:09.045Z");
    expect("toISOString, a big year", dil::date_to_iso_string(dil::date_with_zone(dil::date_from_ymd(12026, 0, 1), "UTC")),
           "+012026-01-01T00:00:00.000Z");
    expect("toISOString of nothing", dil::date_to_iso_string(dil::Date{}), "");
    expect("a Locale format, both halves", dil::date_format_date_time(local, dil::kShortFormat),
           dil::date_format(local, dil::kShortFormat) + " " + dil::date_time_format(local, dil::kShortFormat));
    dil::i18n::set_language("en");
}

//-----------------------------------------------------------------------------
// The calendar
//-----------------------------------------------------------------------------

static void check_calendar()
{
    using namespace dil;
    expect_int("day of year", date_day_of_year(date_from_ymd(2026, 8, 21)), 264);
    expect_int("day of year, leap", date_day_of_year(date_from_ymd(2024, 11, 31)), 366);
    expect_int("ISO week year", date_iso_week_year(date_from_ymd(2027, 0, 1)), 2026);
    expect_int("ISO week year, early", date_iso_week_year(date_from_ymd(2024, 11, 30)), 2025);
    expect_int("weeks in 2026", date_weeks_in_year(2026), 53);
    expect_int("weeks in 2025", date_weeks_in_year(2025), 52);
    expect_int("weeks in 2020", date_weeks_in_year(2020), 53);
    expect_int("leap 2000", date_is_leap_year(2000), 1);
    expect_int("leap 1900", date_is_leap_year(1900), 0);
    expect_int("days in 2024", date_days_in_year(2024), 366);

    const Date d = date_from_ymd(2026, 8, 23, 14, 5, 9);   // a Wednesday
    i18n::set_language("en");
    expect("start of week (Sunday)", iso(date_start_of_week(d)), "2026-09-20 00:00:00.000");
    expect("end of week (Saturday)", iso(date_end_of_week(d)), "2026-09-26 23:59:59.999");
    i18n::set_language("de");
    expect("start of week (Monday)", iso(date_start_of_week(d)), "2026-09-21 00:00:00.000");
    i18n::set_language("en");
    expect("start of month", iso(date_start_of_month(d)), "2026-09-01 00:00:00.000");
    expect("end of month", iso(date_end_of_month(date_from_ymd(2024, 1, 10))), "2024-02-29 23:59:59.999");
    expect("start of year", iso(date_start_of_year(d)), "2026-01-01 00:00:00.000");
    expect("end of year", iso(date_end_of_year(d)), "2026-12-31 23:59:59.999");
    expect("end of day", iso(date_end_of_day(d)), "2026-09-23 23:59:59.999");
    expect("a start keeps the zone", full(date_start_of_month(in("Asia/Tokyo", 2026, 8, 21, 5))),
           "2026-09-01 00:00:00.000 +09:00");

    expect("add years from February 29", iso(date_add_years(date_from_ymd(2024, 1, 29), 1)), "2025-02-28 00:00:00.000");
    expect("add years back", iso(date_add_years(date_from_ymd(2024, 1, 29), -4)), "2020-02-29 00:00:00.000");
    expect("with year", iso(date_with_year(date_from_ymd(2024, 1, 29), 2026)), "2026-02-28 00:00:00.000");
    expect("with month clamps", iso(date_with_month(date_from_ymd(2026, 0, 31), 1)), "2026-02-28 00:00:00.000");
    expect("with month 12", iso(date_with_month(date_from_ymd(2026, 0, 15), 12)), "2027-01-15 00:00:00.000");
    expect("with day 0", iso(date_with_day(date_from_ymd(2026, 2, 15), 0)), "2026-02-28 00:00:00.000");
    expect("with time", iso(date_with_time(d, 9, 30)), "2026-09-23 09:30:00.000");
    expect("with time running over", iso(date_with_time(d, 25, 0)), "2026-09-24 01:00:00.000");
    expect("add ms", iso(date_add_ms(date_from_ymd(2026, 0, 1), -1)), "2025-12-31 23:59:59.999");

    expect_int("months: Jan 31 to Feb 28", date_months_to(date_from_ymd(2026, 0, 31), date_from_ymd(2026, 1, 28)), 0);
    expect_int("months: Jan 31 to Mar 31", date_months_to(date_from_ymd(2026, 0, 31), date_from_ymd(2026, 2, 31)), 2);
    expect_int("months: an hour short", date_months_to(date_from_ymd(2026, 0, 15, 10), date_from_ymd(2026, 1, 15, 9)), 0);
    expect_int("months: back", date_months_to(date_from_ymd(2026, 2, 15), date_from_ymd(2026, 0, 16)), -1);
    expect_int("months: back, whole", date_months_to(date_from_ymd(2026, 2, 15), date_from_ymd(2026, 0, 15)), -2);
    expect_int("years: a leap birthday", date_years_to(date_from_ymd(2000, 1, 29), date_from_ymd(2026, 1, 28)), 25);
    expect_int("years: the day after", date_years_to(date_from_ymd(2000, 1, 29), date_from_ymd(2026, 2, 1)), 26);
    expect_int("ms to", (long long)date_ms_to(date_from_ymd(2026, 0, 1), date_from_ymd(2026, 0, 2)), 86400000LL);
    expect_int("invalid stays invalid", date_end_of_month(Date{}).valid(), 0);
    expect_int("today is midnight", date_today().ms, 0);
}

//-----------------------------------------------------------------------------
// Reading text
//-----------------------------------------------------------------------------

static void check_parse()
{
    using namespace dil;
    i18n::set_language("en");
    auto p = [](const char* s) { return full(date_from_string(s)); };
    auto l = [](const char* s) { return iso(date_from_string(s)); };   // on the machine's clock

    expect("date", l("2026-09-21"), "2026-09-21 00:00:00.000");
    expect("date, blanks around", l("  2026-09-21\n"), "2026-09-21 00:00:00.000");
    expect("date and time", l("2026-09-21T14:05"), "2026-09-21 14:05:00.000");
    expect("a blank for T", l("2026-09-21 14:05:09"), "2026-09-21 14:05:09.000");
    expect("fraction", l("2026-09-21T14:05:09.0456789"), "2026-09-21 14:05:09.045");
    expect("comma fraction", l("2026-09-21T14:05:09,5"), "2026-09-21 14:05:09.500");
    expect("basic", p("20260921T140509Z"), "2026-09-21 14:05:09.000 +00:00");
    expect("Z", p("2026-09-21T14:05:09Z"), "2026-09-21 14:05:09.000 +00:00");
    expect("offset", p("2026-09-21T14:05:09+05:30"), "2026-09-21 14:05:09.000 +05:30");
    expect("offset, no colon", p("2026-09-21T14:05:09-0300"), "2026-09-21 14:05:09.000 -03:00");
    expect("offset, hours", p("2026-09-21T14:05:09-03"), "2026-09-21 14:05:09.000 -03:00");
    expect("minus sign", p("2026-09-21T14:05:09\xE2\x88\x92" "03:00"), "2026-09-21 14:05:09.000 -03:00");
    expect("+00:00 is UTC", date_zone_id(date_from_string("2026-09-21T14:05:09+00:00")), "UTC");
    expect("zone in brackets", p("2026-09-21T14:05:09[Europe/Paris]"), "2026-09-21 14:05:09.000 +02:00");
    expect("offset and zone", p("2026-09-21T12:05:09Z[Asia/Tokyo]"), "2026-09-21 21:05:09.000 +09:00");
    expect("critical zone, annotation", p("2026-09-21T14:05+02:00[!Europe/Paris][u-ca=gregory]"),
           "2026-09-21 14:05:00.000 +02:00");
    expect("week date", l("2026-W39-1"), "2026-09-21 00:00:00.000");
    expect("week date, week 53", l("2026-W53-5"), "2027-01-01 00:00:00.000");
    expect("ordinal date", l("2026-264"), "2026-09-21 00:00:00.000");
    expect("year and month", l("2026-09"), "2026-09-01 00:00:00.000");
    expect("expanded year", l("+012026-01-02"), "+12026-01-02 00:00:00.000");
    expect("negative year", iso(date_from_string("-000050-06-01")), "-0050-06-01 00:00:00.000");
    expect("24:00", l("2026-09-21T24:00"), "2026-09-22 00:00:00.000");
    expect("leap second", l("2016-12-31T23:59:60Z").substr(0, 19), "2016-12-31 23:59:59");
    for (const char* bad : { "", "2026", "2026-02-30", "2026-13-01", "2026-09-21T25:00", "2026-09-21T14:61",
                             "2026-09-21T24:01", "2026-09-21X", "2026-09-21T14:05Zjunk", "2026-W54",
                             "2026-366", "26-09-21", "2026-09-21T14:05[Nowhere/Land]", "2026-09-21[", "-000000-01-01",
                             "2026-09-21T14:05+24:00" })
        expect(std::string("not a date: \"") + bad + "\"", l(bad), "invalid");

    auto f = [](const char* s, const char* pat) { return iso(date_from_string(s, pat)); };
    expect("dd/MM/yyyy", f("21/09/2026", "dd/MM/yyyy"), "2026-09-21 00:00:00.000");
    expect("d/M/yyyy", f("1/9/2026", "d/M/yyyy"), "2026-09-01 00:00:00.000");
    expect("dd needs two digits", f("1/09/2026", "dd/MM/yyyy"), "invalid");
    expect("names", f("Mon, Sep 21, 2026 2:05 PM", "ddd, MMM d, yyyy h:mm AP"), "2026-09-21 14:05:00.000");
    expect("names, any case", f("monday, SEPTEMBER 21, 2026", "dddd, MMMM d, yyyy"), "2026-09-21 00:00:00.000");
    expect("the wrong weekday", f("Tue, Sep 21, 2026", "ddd, MMM d, yyyy"), "invalid");
    expect("12 AM", f("12:30 am", "h:mm ap"), iso(date_with_time(date_today(), 0, 30)));
    expect("time only is today", f("14:05", "HH:mm"), iso(date_with_time(date_today(), 14, 5)));
    expect("month and year", f("September 2026", "MMMM yyyy"), "2026-09-01 00:00:00.000");
    expect("quoted", f("21 of 9", "d 'of' M").substr(5), "09-21 00:00:00.000");
    expect("millis", f("14:05:09.5", "HH:mm:ss.z").substr(11), "14:05:09.500");
    expect("two-digit year, near", f("21/09/26", "dd/MM/yy"), "2026-09-21 00:00:00.000");
    expect("two-digit year, past", f("21/09/80", "dd/MM/yy"), "1980-09-21 00:00:00.000");
    expect("offset token", full(date_from_string("2026-09-21 14:05 -03:00", "yyyy-MM-dd HH:mm ttt")),
           "2026-09-21 14:05:00.000 -03:00");
    expect("GMT token", full(date_from_string("2026-09-21 14:05 GMT+5:30", "yyyy-MM-dd HH:mm t")),
           "2026-09-21 14:05:00.000 +05:30");
    expect("zone name token", full(date_from_string("2026-09-21 14:05 Europe/Paris", "yyyy-MM-dd HH:mm tttt")),
           "2026-09-21 14:05:00.000 +02:00");
    // A four-digit year packed against the next field (review 2026-11-05d):
    // "yyyy" read up to six digits, took "202611" for the year and failed.
    // the reference reads four there; a year past 9999 still reads where a separator ends it.
    expect("yyyyMMdd", f("20261105", "yyyyMMdd"), "2026-11-05 00:00:00.000");
    expect("yyyyMMddHHmmss", f("20261105143009", "yyyyMMddHHmmss"), "2026-11-05 14:30:09.000");
    expect("yyyyMMMdd", f("2026Nov05", "yyyyMMMdd"), "2026-11-05 00:00:00.000");
    expect("a five-digit year, separated", f("12026-01-02", "yyyy-MM-dd").substr(0, 12), "+12026-01-02");
    expect("trailing text", f("21/09/2026x", "dd/MM/yyyy"), "invalid");
    expect("February 30", f("30/02/2026", "dd/MM/yyyy"), "invalid");
    expect("hour 13 with AM", f("13:00 AM", "h:mm AP"), "invalid");
    // Review 2026-11-21c: 'H' is a 24-hour clock even beside AP, which then
    // only has to agree with it.
    expect("HH with PM", f("14:30 PM", "HH:mm AP").substr(11), "14:30:00.000");
    expect("HH with AM, midnight", f("00:30 AM", "HH:mm AP").substr(11), "00:30:00.000");
    expect("HH with a PM it contradicts", f("09:00 PM", "HH:mm AP"), "invalid");
    expect("HH with an AM it contradicts", f("14:30 AM", "HH:mm AP"), "invalid");
    i18n::set_language("pt");
    expect("Portuguese names", f("segunda-feira, 21 de setembro de 2026", "dddd, d 'de' MMMM 'de' yyyy"),
           "2026-09-21 00:00:00.000");
    expect("English names in Portuguese too", f("21 Sep 2026", "d MMM yyyy"), "2026-09-21 00:00:00.000");
    expect("what Portuguese writes, read back",
           iso(date_from_string(date_format(date_from_ymd(2026, 2, 5), kLongFormat), "dddd, d 'de' MMMM 'de' yyyy")),
           "2026-03-05 00:00:00.000");
    i18n::set_language("de");
    expect("German's own short month", f("5. Sept. 2026", "d. MMM yyyy"), "2026-09-05 00:00:00.000");
    i18n::set_language("ru");
    expect("Russian, a generated locale", f("5 марта 2026", "d MMMM yyyy"), "2026-03-05 00:00:00.000");
    expect("Russian, capitalised", f("5 МАРТА 2026", "d MMMM yyyy"), "2026-03-05 00:00:00.000");
    i18n::set_language("en");
}

//-----------------------------------------------------------------------------
// Relative time
//-----------------------------------------------------------------------------

static void check_relative()
{
    using namespace dil;
    i18n::set_language("en");
    const Date base = date_from_ymd(2026, 8, 21, 10, 0);
    auto r = [&](int64_t ms) { return date_relative(date_add_ms(base, ms), base); };
    const int64_t M = 60000, H = 3600000, D = 86400000;
    expect("30 s", r(30000), "now");
    expect("-50 s", r(-50000), "now");
    expect("5 min", r(5 * M + 20000), "in 5 minutes");
    expect("-1 min", r(-61000), "1 minute ago");
    expect("44 min", r(44 * M), "in 44 minutes");
    expect("50 min is an hour", r(50 * M), "in 1 hour");
    expect("-3 h", r(-3 * H - 5 * M), "3 hours ago");
    expect("13 h, the same day", r(13 * H), "in 13 hours");
    expect("an hour before midnight, from 1 AM", date_relative(date_from_ymd(2026, 8, 20, 23, 0), date_from_ymd(2026, 8, 21, 1, 0)), "2 hours ago");
    expect("yesterday evening", date_relative(date_from_ymd(2026, 8, 20, 23, 0), base), "yesterday");
    expect("yesterday morning", date_relative(date_from_ymd(2026, 8, 20, 3, 0), base), "yesterday");
    expect("tomorrow", r(D), "tomorrow");
    expect("in 2 days", r(2 * D - H), "in 2 days");
    expect("-6 days", r(-6 * D), "6 days ago");
    expect("next week", r(10 * D), "next week");
    expect("in 3 weeks", r(25 * D), "in 3 weeks");
    expect("next month", r(45 * D), "next month");
    expect("5 months ago", r(-160 * D), "5 months ago");
    expect("next year", r(400 * D), "next year");
    expect("2 years ago", r(-800 * D), "2 years ago");
    expect("across zones", date_relative(date_to_zone(date_add_ms(base, 2 * D), "Asia/Tokyo"), base), "in 2 days");
    expect("invalid", date_relative(Date{}, base), "");
    i18n::set_language("pt");
    expect("Portuguese", r(-2 * D), "anteontem");
    expect("Portuguese hours", r(-3 * H), "há 3 horas");
    i18n::set_language("de");
    expect("German", r(2 * D), "übermorgen");
    i18n::set_language("en");
    expect("plural unit name", date_format_relative(3, "days"), "in 3 days");
    expect("unknown unit", date_format_relative(3, "fortnight"), "");

    expect("duration m:ss", date_format_duration(245000), "4:05");
    expect("duration h:mm:ss", date_format_duration(3723000), "1:02:03");
    expect("duration 0", date_format_duration(0), "0:00");
    expect("duration below a second", date_format_duration(999), "0:00");
    expect("duration negative", date_format_duration(-5000), "-0:05");
    expect("duration long", date_format_duration(100LL * 3600000 + 1000), "100:00:01");
    i18n::set_language("ar-EG");
    expect("duration in Arabic digits", date_format_duration(245000), "\xD9\xA4:\xD9\xA0\xD9\xA5");
    i18n::set_language("en");
}

int main(int argc, char** argv)
{
    const char* oracle = argc > 1 ? argv[1] : "tests/runtime-date/oracle.txt";
    const char* source = argc > 2 ? argv[2] : "tests/runtime-date/tzdata-mini";
    const bool  system = std::string(source) == "system";
    if (!system && !dil::date_use_tzdata(source))
    {
        std::printf("FAIL cannot read %s\n", source);
        return 1;
    }
    std::printf("zones from %s\n", system ? "the system" : source);
    check_oracle(oracle, system);
    check_zones(system);
    check_formats();
    check_calendar();
    check_parse();
    check_relative();
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
