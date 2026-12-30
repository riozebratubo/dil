// `date`, its calendar arithmetic, its zones' registry and the six languages'
// names. See dil_date.h.
//
// The names and patterns below are the CLDR-derived ones for en_US, pt_BR, es_ES, fr_FR, de_DE
// and it_IT, recorded in an app's suite: where a
// language spells a short month differently inside a date than on its own -- German
// "Sept." against "Sep" -- both are held, and formatting takes the first, a heading
// the second.
#include "dil/runtime/dil_date.h"
#include "dil/runtime/dil_date_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__ANDROID__) && !defined(__LP64__)
#include <time64.h>   // bionic's 64-bit time for 32-bit ABIs, whose time_t ends in 2038
#endif

#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_locale.h"
#include "dil/runtime/dil_screen.h"

namespace dil {

//-----------------------------------------------------------------------------
// The civil calendar
//-----------------------------------------------------------------------------

namespace date_detail {

int64_t floor_div(int64_t a, int64_t b)
{
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0)))
        --q;
    return q;
}

int days_from_civil(int64_t y, int m, int d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int)(era * 146097 + doe - 719468);
}

void civil_from_days(int z, int& y, int& m, int& d)
{
    const int64_t zz  = (int64_t)z + 719468;
    const int64_t era = (zz >= 0 ? zz : zz - 146096) / 146097;
    const int64_t doe = zz - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp  = (5 * doy + 2) / 153;
    d = (int)(doy - (153 * mp + 2) / 5 + 1);
    m = (int)(mp < 10 ? mp + 3 : mp - 9);
    y = (int)(yoe + era * 400 + (m <= 2));
}

// 1970-01-01 was a Thursday.
int weekday_of(int days)
{
    return (int)(((int64_t)days % 7 + 7 + 4) % 7);
}

Date make(int64_t days, int64_t ms, int zone)
{
    days += floor_div(ms, kDay);
    ms   -= floor_div(ms, kDay) * kDay;
    // Far beyond any calendar an app draws; it keeps the arithmetic inside an int.
    if (days > 1000000000 || days < -1000000000)
        return Date{};
    Date d;
    d.days = (int)days;
    d.ms   = (int)ms;
    d.zone = zone;
    return d;
}

} // namespace date_detail

using namespace date_detail;

namespace {

int64_t local_ms(const Date& d) { return (int64_t)d.days * kDay + d.ms; }

Date from_local_ms(int64_t local, int zone)
{
    return make(floor_div(local, kDay), local - floor_div(local, kDay) * kDay, zone);
}

//-----------------------------------------------------------------------------
// Languages
//-----------------------------------------------------------------------------

struct Lang
{
    const char*        code;               // the first two letters of the language
    const char*        months[12];         // standalone, long
    const char*        months_short[12];   // standalone, short
    const char* const* months_short_fmt;   // inside a date, short; null: as months_short
    const char*        days[7];            // Sunday first
    const char*        days_short[7];
    const char* const* days_short_fmt;
    const char*        days_narrow[7];     // null: the first letter of the long name
    const char*        long_format;
    const char*        short_format;
    int                first_day;

    // Only a generated locale (dil_locale.h) fills these; the six built-in
    // languages leave them as they are.
    const char* const* months_fmt    = nullptr;   // long, inside a date; null: months
    const char* const* months_narrow = nullptr;   // null: the first letter of months
    const char*        am            = "AM";
    const char*        pm            = "PM";
    const char*        time24[2]     = { nullptr, nullptr };   // short, long
    const char*        time12[2]     = { nullptr, nullptr };
    int                h24_default   = -1;      // 1 the locale's clock is 24-hour, 0 12-hour, -1 by language
    const locale::Data* loc          = nullptr; // native digits
};

const char* const kDeMonthsShortFmt[12] = {
    "Jan.", "Feb.", "März", "Apr.", "Mai", "Juni", "Juli", "Aug.", "Sept.", "Okt.", "Nov.", "Dez."
};
const char* const kDeDaysShortFmt[7] = { "So.", "Mo.", "Di.", "Mi.", "Do.", "Fr.", "Sa." };

const Lang kLangs[] = {
    { "en",
      { "January", "February", "March", "April", "May", "June", "July", "August", "September",
        "October", "November", "December" },
      { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" },
      nullptr,
      { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" },
      { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" },
      nullptr,
      { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr },
      "dddd, MMMM d, yyyy", "M/d/yy", 0 },

    { "pt",
      { "janeiro", "fevereiro", "março", "abril", "maio", "junho", "julho", "agosto", "setembro",
        "outubro", "novembro", "dezembro" },
      { "jan.", "fev.", "mar.", "abr.", "mai.", "jun.", "jul.", "ago.", "set.", "out.", "nov.", "dez." },
      nullptr,
      { "domingo", "segunda-feira", "terça-feira", "quarta-feira", "quinta-feira", "sexta-feira",
        "sábado" },
      { "dom.", "seg.", "ter.", "qua.", "qui.", "sex.", "sáb." },
      nullptr,
      { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr },
      "dddd, d 'de' MMMM 'de' yyyy", "dd/MM/yyyy", 0 },

    { "es",
      { "enero", "febrero", "marzo", "abril", "mayo", "junio", "julio", "agosto", "septiembre",
        "octubre", "noviembre", "diciembre" },
      { "ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sept", "oct", "nov", "dic" },
      nullptr,
      { "domingo", "lunes", "martes", "miércoles", "jueves", "viernes", "sábado" },
      { "dom", "lun", "mar", "mié", "jue", "vie", "sáb" },
      nullptr,
      { nullptr, nullptr, nullptr, "X", nullptr, nullptr, nullptr },
      "dddd, d 'de' MMMM 'de' yyyy", "d/M/yy", 1 },

    { "fr",
      { "janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre",
        "octobre", "novembre", "décembre" },
      { "janv.", "févr.", "mars", "avr.", "mai", "juin", "juil.", "août", "sept.", "oct.",
        "nov.", "déc." },
      nullptr,
      { "dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi" },
      { "dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam." },
      nullptr,
      { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr },
      "dddd d MMMM yyyy", "dd/MM/yyyy", 1 },

    { "de",
      { "Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September",
        "Oktober", "November", "Dezember" },
      { "Jan", "Feb", "Mär", "Apr", "Mai", "Jun", "Jul", "Aug", "Sep", "Okt", "Nov", "Dez" },
      kDeMonthsShortFmt,
      { "Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag" },
      { "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa" },
      kDeDaysShortFmt,
      { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr },
      "dddd, d. MMMM yyyy", "dd.MM.yy", 1 },

    { "it",
      { "gennaio", "febbraio", "marzo", "aprile", "maggio", "giugno", "luglio", "agosto", "settembre",
        "ottobre", "novembre", "dicembre" },
      { "gen", "feb", "mar", "apr", "mag", "giu", "lug", "ago", "set", "ott", "nov", "dic" },
      nullptr,
      { "domenica", "lunedì", "martedì", "mercoledì", "giovedì", "venerdì", "sabato" },
      { "dom", "lun", "mar", "mer", "gio", "ven", "sab" },
      nullptr,
      { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr },
      "dddd d MMMM yyyy", "dd/MM/yy", 1 },
};

// A generated locale's row, made once. The cache lives at namespace scope: a
// function-local static is not made thread-safely in DIL's builds
// (-fno-threadsafe-statics, /Zc:threadSafeInit-), and two threads formatting
// their first date at once could both construct it.
std::mutex                          g_lang_mu;
std::map<const locale::Data*, Lang> g_lang_cache;

const Lang& lang_of(const locale::Data& d)
{
    std::mutex&                          mu    = g_lang_mu;
    std::map<const locale::Data*, Lang>& cache = g_lang_cache;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(&d);
    if (it != cache.end())
        return it->second;
    Lang l{};
    l.code = d.tag;
    for (int i = 0; i < 12; ++i)
    {
        l.months[i]       = d.months_standalone[i];
        l.months_short[i] = d.months_short_standalone[i];
    }
    for (int i = 0; i < 7; ++i)
    {
        l.days[i]        = d.days[i];
        l.days_short[i]  = d.days_short[i];
        l.days_narrow[i] = d.days_narrow[i];
    }
    l.months_short_fmt = d.months_short;
    l.months_fmt       = d.months;
    l.months_narrow    = d.months_narrow;
    l.days_short_fmt   = nullptr;
    l.long_format      = d.date_long;
    l.short_format     = d.date_short;
    l.first_day        = d.first_day;
    l.am               = d.am;
    l.pm               = d.pm;
    l.time24[0]        = d.time_short_24;
    l.time24[1]        = d.time_long_24;
    l.time12[0]        = d.time_short_12;
    l.time12[1]        = d.time_long_12;
    l.h24_default      = d.time_24_default ? 1 : 0;
    l.loc              = &d;
    return cache.emplace(&d, l).first->second;
}

// The active language's row: a generated locale when one is linked for it, else
// one of the six built in; English when it is none of them.
const Lang& lang_for(const char* code)
{
    if (code && strcmp(code, "C") == 0)
        return kLangs[0];
    if (const locale::Data* d = locale::find(code))
        return lang_of(*d);
    if (code && code[0] && code[1])
        for (const Lang& l : kLangs)
            if ((code[0] | 0x20) == l.code[0] && (code[1] | 0x20) == l.code[1])
                return l;
    return kLangs[0];
}

const Lang& lang() { return lang_for(i18n::current_language()); }

// A number's digits in the locale's own script, when it has one.
std::string native_digits_of(const Lang& l, const std::string& ascii)
{
    if (!l.loc || !l.loc->digits[0])
        return ascii;
    std::string out;
    for (char c : ascii)
        if (c >= '0' && c <= '9')
            out += l.loc->digits[c - '0'];
        else
            out += c;
    return out;
}

// The first letter of a name, in capitals when it is ASCII: the
// narrow form of a month or a weekday.
std::string narrow_of(const char* s)
{
    std::string out;
    const unsigned char c = (unsigned char)*s;
    if (c < 0x80)
        out += (char)((c >= 'a' && c <= 'z') ? c - 32 : c);
    else
    {
        const int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        for (int i = 0; i < n && s[i]; ++i)
            out += s[i];
    }
    return out;
}

const char* short_month(const Lang& l, int m, bool in_date)
{
    return in_date && l.months_short_fmt ? l.months_short_fmt[m] : l.months_short[m];
}

const char* short_day(const Lang& l, int d, bool in_date)
{
    return in_date && l.days_short_fmt ? l.days_short_fmt[d] : l.days_short[d];
}

std::string pad(int v, int width)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%0*d", width, v);
    return buf;
}

// Only the year past 9999 or before 0 needs more than four digits.
std::string year_text(int y)
{
    char buf[16];
    snprintf(buf, sizeof(buf), y < 0 ? "-%04d" : "%04d", y < 0 ? -y : y);
    return buf;
}

} // namespace

//-----------------------------------------------------------------------------
// The language, for the other date files
//-----------------------------------------------------------------------------

namespace date_detail {

void lang_names(LangNames& out)
{
    const Lang& l = lang();
    out.code = l.code;
    for (int i = 0; i < 12; ++i)
    {
        out.months_alone[i]       = l.months[i];
        out.months[i]             = l.months_fmt ? l.months_fmt[i] : l.months[i];
        out.months_short_alone[i] = l.months_short[i];
        out.months_short[i]       = short_month(l, i, true);
    }
    for (int i = 0; i < 7; ++i)
    {
        out.days[i]           = l.days[i];
        out.days_short[i]     = l.days_short[i];
        out.days_short_fmt[i] = short_day(l, i, true);
    }
    out.am = l.am;
    out.pm = l.pm;
}

void english_names(LangNames& out)
{
    const Lang& l = kLangs[0];
    out.code = l.code;
    for (int i = 0; i < 12; ++i)
        out.months[i] = out.months_alone[i] = l.months[i], out.months_short[i] = out.months_short_alone[i] = l.months_short[i];
    for (int i = 0; i < 7; ++i)
        out.days[i] = l.days[i], out.days_short[i] = out.days_short_fmt[i] = l.days_short[i];
    out.am = l.am;
    out.pm = l.pm;
}

const char*         lang_code() { return lang().code; }
const locale::Data* lang_locale() { return lang().loc; }
std::string         native_digits(const std::string& ascii) { return native_digits_of(lang(), ascii); }

std::string (*g_local_zone_name)() = nullptr;

std::string offset_text(int64_t offset_ms, bool colon)
{
    const int64_t mins = floor_div(offset_ms, 60000);
    const int64_t a    = mins < 0 ? -mins : mins;
    char          buf[24];
    snprintf(buf, sizeof(buf), colon ? "%c%02d:%02d" : "%c%02d%02d", mins < 0 ? '-' : '+', (int)(a / 60),
             (int)(a % 60));
    return buf;
}

std::string gmt_name(int64_t offset_ms)
{
    const int64_t mins = floor_div(offset_ms, 60000);
    if (mins == 0)
        return "GMT";
    const int64_t a = mins < 0 ? -mins : mins;
    char          buf[24];
    if (a % 60)
        snprintf(buf, sizeof(buf), "GMT%c%d:%02d", mins < 0 ? '-' : '+', (int)(a / 60), (int)(a % 60));
    else
        snprintf(buf, sizeof(buf), "GMT%c%d", mins < 0 ? '-' : '+', (int)(a / 60));
    return buf;
}

} // namespace date_detail

//-----------------------------------------------------------------------------
// Making
//-----------------------------------------------------------------------------

Date date_from_ymd(int year, int month, int day, int hour, int minute, int second, int ms)
{
    const int64_t months = (int64_t)year * 12 + month;
    const int64_t y      = floor_div(months, 12);
    const int     m      = (int)(months - y * 12);
    if (y > 5000000 || y < -5000000)
        return Date{};
    const int64_t days = (int64_t)days_from_civil(y, m + 1, 1) + day - 1;
    const int64_t time = (int64_t)hour * 3600000 + (int64_t)minute * 60000 + (int64_t)second * 1000 + ms;
    return make(days, time, 0);
}

// The machine's zone, both ways, for any year an app is likely to hold -- a
// birthday in 1950 as much as a contract ending in 2045. The C library's
// localtime/mktime would not do: Microsoft's refuse anything before 1970 (and
// after 3000), and a 32-bit Android ABI's time_t stops in January 2038 (review
// 2026-11-02i, the user's call: "an important issue").
namespace {

#ifdef _WIN32
// FILETIME counts 100 ns from 1601-01-01 UTC; SYSTEMTIME runs to 30827.
constexpr int64_t kMsFrom1601 = 11644473600000LL;
constexpr int64_t kMsTo30828  = 910670515200000LL;   // 30828-01-01 UTC, in unix ms

// The zone's standard offset, local minus UTC in ms: for a moment outside what
// Windows converts.
int64_t standard_offset_ms()
{
    TIME_ZONE_INFORMATION tz;
    ::GetTimeZoneInformation(&tz);
    return -(int64_t)tz.Bias * 60000;
}

// A TZ variable (the CRT's "EST5EDT"-style zone) overrides the machine's zone,
// as it does for localtime/mktime and the local time: a test pins a zone with
// DST this way, and Windows' own zone APIs never read it. The CRT converts
// 1970..3000 only, so outside that the machine's zone is used all the same.
// Read every call, as _tzset does, so a later _putenv_s is seen.
bool crt_zone_set()
{
    size_t n = 0;
    return getenv_s(&n, nullptr, 0, "TZ") == 0 && n > 1;
}
constexpr int64_t kCrtFirstSec = 0;
constexpr int64_t kCrtLastSec  = 32535215999LL;   // 3000-12-31 23:59:59 UTC
#endif

// An abbreviation worth showing: letters, as "CEST" -- not "-03", which tz data
// gives a zone with no name of its own.
bool alphabetic(const char* s)
{
    if (!s || !*s)
        return false;
    for (; *s; ++s)
        if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z')))
            return false;
    return true;
}

// UTC ms -> the wall clock there, as ms since 1970-01-01 on the local calendar;
// and, when asked, whether it is daylight time and the zone's abbreviation.
bool local_ms_of(int64_t utc_ms, int64_t& local_ms, bool* dst = nullptr, std::string* abbr = nullptr)
{
#ifdef _WIN32
    if (crt_zone_set())
    {
        const int64_t secs = floor_div(utc_ms, 1000);
        struct tm     t;
        if (secs >= kCrtFirstSec && secs <= kCrtLastSec && _localtime64_s(&t, &secs) == 0)
        {
            local_ms = (int64_t)days_from_civil((int64_t)t.tm_year + 1900, t.tm_mon + 1, t.tm_mday) * kDay +
                       t.tm_hour * 3600000LL + t.tm_min * 60000LL + t.tm_sec * 1000LL + (utc_ms - secs * 1000);
            if (dst)
                *dst = t.tm_isdst > 0;
            if (abbr)
            {
                char   name[64] = {};
                size_t n        = 0;
                if (_get_tzname(&n, name, sizeof(name), t.tm_isdst > 0 ? 1 : 0) == 0 && alphabetic(name))
                    *abbr = name;
            }
            return true;
        }
    }
    if (utc_ms >= -kMsFrom1601 && utc_ms < kMsTo30828)
    {
        ULARGE_INTEGER v;
        v.QuadPart = (uint64_t)(utc_ms + kMsFrom1601) * 10000ULL;
        FILETIME   ft;
        SYSTEMTIME u, l;
        ft.dwLowDateTime  = v.LowPart;
        ft.dwHighDateTime = v.HighPart;
        // A null zone is the one in effect, with its rules for that year.
        if (::FileTimeToSystemTime(&ft, &u) && ::SystemTimeToTzSpecificLocalTimeEx(nullptr, &u, &l))
        {
            local_ms = (int64_t)days_from_civil(l.wYear, l.wMonth, l.wDay) * kDay + l.wHour * 3600000LL +
                       l.wMinute * 60000LL + l.wSecond * 1000LL + l.wMilliseconds;
            if (dst)
            {
                // Daylight time is an offset other than that year's standard one,
                // in a year that has a change at all.
                TIME_ZONE_INFORMATION tz;
                *dst = false;
                if (::GetTimeZoneInformationForYear(l.wYear, nullptr, &tz) && tz.DaylightDate.wMonth != 0)
                    *dst = local_ms - utc_ms != -(int64_t)(tz.Bias + tz.StandardBias) * 60000;
            }
            return true;
        }
    }
    local_ms = utc_ms + standard_offset_ms();
    if (dst)
        *dst = false;
    return true;
#else
#ifdef __ANDROID__
    // Android: the machine's zone by its name, through dil_date_zone.cpp's own TZif
    // reading (machine_named_zone, dil_date_internal.h); the C library only when the
    // name is unknown.
    const int named = machine_named_zone();
    if (named > 0)
    {
        local_ms = utc_ms + zone_offset(named, utc_ms, dst, abbr);
        return true;
    }
#endif
    const int64_t secs = floor_div(utc_ms, 1000);
    struct tm     t;
#if defined(__ANDROID__) && !defined(__LP64__)
    const time64_t s64 = (time64_t)secs;
    if (!localtime64_r(&s64, &t))
        return false;
#else
    const time_t st = (time_t)secs;
    if ((int64_t)st != secs || !localtime_r(&st, &t))
        return false;
#endif
    local_ms = (int64_t)days_from_civil((int64_t)t.tm_year + 1900, t.tm_mon + 1, t.tm_mday) * kDay +
               t.tm_hour * 3600000LL + t.tm_min * 60000LL + t.tm_sec * 1000LL + (utc_ms - secs * 1000);
    if (dst)
        *dst = t.tm_isdst > 0;
#if !defined(__NEWLIB__)
    // (newlib's tm has no zone name: a board's clock is UTC, with none.)
    if (abbr && alphabetic(t.tm_zone))
        *abbr = t.tm_zone;
#else
    (void)abbr;
#endif
    return true;
#endif
}

// The wall-clock moment -> UTC ms. A time a DST change skips or repeats is
// taken as the zone's rules say (mktime's tm_isdst = -1, Windows' own choice).
bool utc_ms_of(int y, int m, int d, int ms_of_day, int64_t& utc_ms)
{
#ifdef _WIN32
    if (crt_zone_set() && y >= 1970 && y <= 3000)
    {
        struct tm t = {};
        t.tm_year     = y - 1900;
        t.tm_mon      = m - 1;
        t.tm_mday     = d;
        t.tm_hour     = ms_of_day / 3600000;
        t.tm_min      = ms_of_day / 60000 % 60;
        t.tm_sec      = ms_of_day / 1000 % 60;
        t.tm_isdst    = -1;
        const __time64_t secs = _mktime64(&t);
        if (secs != -1)
        {
            utc_ms = (int64_t)secs * 1000 + ms_of_day % 1000;
            return true;
        }
    }
    if (y >= 1601 && y <= 30827)
    {
        SYSTEMTIME l = {}, u;
        l.wYear         = (WORD)y;
        l.wMonth        = (WORD)m;
        l.wDay          = (WORD)d;
        l.wHour         = (WORD)(ms_of_day / 3600000);
        l.wMinute       = (WORD)(ms_of_day / 60000 % 60);
        l.wSecond       = (WORD)(ms_of_day / 1000 % 60);
        l.wMilliseconds = (WORD)(ms_of_day % 1000);
        FILETIME ft;
        if (::TzSpecificLocalTimeToSystemTimeEx(nullptr, &l, &u) && ::SystemTimeToFileTime(&u, &ft))
        {
            ULARGE_INTEGER v;
            v.LowPart  = ft.dwLowDateTime;
            v.HighPart = ft.dwHighDateTime;
            utc_ms     = (int64_t)(v.QuadPart / 10000ULL) - kMsFrom1601;
            return true;
        }
    }
    utc_ms = (int64_t)days_from_civil(y, m, d) * kDay + ms_of_day - standard_offset_ms();
    return true;
#else
#ifdef __ANDROID__
    // As local_ms_of: the machine's zone by its name, through the TZif reading.
    const int named = machine_named_zone();
    if (named > 0)
    {
        utc_ms = zone_utc(named, (int64_t)days_from_civil(y, m, d) * kDay + ms_of_day);
        return true;
    }
#endif
    struct tm t = {};
    t.tm_year  = y - 1900;
    t.tm_mon   = m - 1;
    t.tm_mday  = d;
    t.tm_hour  = ms_of_day / 3600000;
    t.tm_min   = ms_of_day / 60000 % 60;
    t.tm_sec   = ms_of_day / 1000 % 60;
    t.tm_isdst = -1;   // whatever the zone says it was then
#if defined(__ANDROID__) && !defined(__LP64__)
    const int64_t secs = (int64_t)mktime64(&t);
#else
    const int64_t secs = (int64_t)mktime(&t);
#endif
    // -1 is a real moment too (1969-12-31 23:59:59 UTC), so it is not taken as a failure --
    // unless that moment is not this wall clock: then mktime refused the date. Apple's does
    // for any year before 1900 (glibc's takes them all), and the year 1650 came back 320
    // years off (rdil's R12 found it on the Mac, 2026-12-11). The zone's offset there, as
    // localtime_r has it (which does reach those years), gives the moment instead: read at
    // the wall clock taken as UTC, then again at the moment that gives.
    const int64_t naive = (int64_t)days_from_civil(y, m, d) * kDay + ms_of_day;
    int64_t       at_minus_one = 0;
    if (secs == -1 && !(local_ms_of(-1000, at_minus_one) && at_minus_one == floor_div(naive, 1000) * 1000))
    {
        int64_t local = 0;
        int64_t guess = local_ms_of(naive, local) ? naive - (local - naive) : naive;
        if (local_ms_of(guess, local))
            guess = naive - (local - guess);
        utc_ms = guess;
        return true;
    }
    utc_ms = secs * 1000 + ms_of_day % 1000;
    return true;
#endif
}

//-----------------------------------------------------------------------------
// The zones' registry
//-----------------------------------------------------------------------------

struct ZoneRec
{
    std::string             id;
    int64_t                 fixed = 0;         // local minus UTC, for a fixed zone
    date_detail::NamedZone* named = nullptr;   // the rules, for a named one
};

// Append-only: a handle, once given, names the same zone for the life of the
// process, and a reader on any thread finds it without a lock. In blocks of 64
// made as they fill, so an app that never names a zone holds 512 bytes for it.
constexpr int         kBlock    = 64;
constexpr int         kMaxZones = 64 * kBlock;
ZoneRec**             g_blocks[kMaxZones / kBlock];
std::atomic<int>      g_zone_count{ 1 };   // 0 is the machine's zone
std::mutex            g_zone_mu;

ZoneRec*& slot(int zone) { return g_blocks[zone / kBlock][zone % kBlock]; }

const ZoneRec* zone_rec(int zone)
{
    if (zone <= 0 || zone >= g_zone_count.load(std::memory_order_acquire))
        return nullptr;
    return slot(zone);
}

// The instant of a wall-clock moment in a zone whose offsets only `offset_at`
// knows: of the (at most two) offsets in force a day either side, the one that
// reads back as that wall clock -- the earlier instant when both do (a repeated
// hour), and the offset before the change when neither does (a skipped one),
// which moves the time forward by the gap, as Temporal's "compatible" does.
int64_t resolve_named(date_detail::NamedZone& z, int64_t local)
{
    const int64_t before = z.offset_at(local - kDay, nullptr, nullptr);
    const int64_t after  = z.offset_at(local + kDay, nullptr, nullptr);
    const int64_t u1     = local - before;
    const int64_t u2     = local - after;
    const bool    ok1    = z.offset_at(u1, nullptr, nullptr) == before;
    const bool    ok2    = z.offset_at(u2, nullptr, nullptr) == after;
    if (ok1 && ok2)
        return u1 < u2 ? u1 : u2;
    if (ok1)
        return u1;
    if (ok2)
        return u2;
    return u1;
}

} // namespace

namespace date_detail {

int register_zone(const std::string& id, int64_t fixed_offset_ms, NamedZone* named)
{
    std::lock_guard<std::mutex> lock(g_zone_mu);
    const int n = g_zone_count.load(std::memory_order_relaxed);
    for (int i = 1; i < n; ++i)
        if (slot(i)->id == id)
        {
            delete named;
            return i;
        }
    if (n >= kMaxZones)
    {
        delete named;
        return -1;
    }
    if (!g_blocks[n / kBlock])
        g_blocks[n / kBlock] = new ZoneRec*[kBlock]();
    ZoneRec* r = new ZoneRec;
    r->id      = id;
    r->fixed   = fixed_offset_ms;
    r->named   = named;
    slot(n)    = r;
    g_zone_count.store(n + 1, std::memory_order_release);
    return n;
}

int find_zone(const std::string& id)
{
    const int n = g_zone_count.load(std::memory_order_acquire);
    for (int i = 1; i < n; ++i)
        if (slot(i)->id == id)
            return i;
    return -1;
}

std::string zone_id(int zone)
{
    const ZoneRec* r = zone_rec(zone);
    return r ? r->id : std::string();
}

int fixed_zone(const std::string& text)
{
    std::string s = text;
    if (s == "Z" || s == "UTC" || s == "GMT" || s == "z" || s == "utc" || s == "Etc/UTC" || s == "Etc/GMT")
        return date_utc_zone();
    if (s.compare(0, 3, "UTC") == 0 || s.compare(0, 3, "GMT") == 0)
        s = s.substr(3);
    if (s.size() < 2 || (s[0] != '+' && s[0] != '-'))
        return -1;
    // +h, +hh, +hhmm, +hh:mm (and +h:mm after "GMT").
    int    h = 0, m = 0;
    size_t i = 1, digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9' && digits < 4)
    {
        ++digits;
        ++i;
    }
    const std::string num = s.substr(1, digits);
    if (i < s.size() && s[i] == ':')
    {
        if (digits < 1 || digits > 2 || s.size() != i + 3 || !isdigit((unsigned char)s[i + 1]) ||
            !isdigit((unsigned char)s[i + 2]))
            return -1;
        h = atoi(num.c_str());
        m = atoi(s.substr(i + 1).c_str());
    }
    else if (i != s.size())
        return -1;
    else if (digits <= 2 && digits >= 1)
        h = atoi(num.c_str());
    else if (digits == 4)
    {
        h = atoi(num.substr(0, 2).c_str());
        m = atoi(num.substr(2).c_str());
    }
    else
        return -1;
    if (h > 18 || m > 59)
        return -1;
    const int64_t off = (s[0] == '-' ? -1 : 1) * ((int64_t)h * 3600000 + (int64_t)m * 60000);
    if (off == 0)
        return date_utc_zone();
    return register_zone(offset_text(off, true), off, nullptr);
}

int64_t zone_offset(int zone, int64_t utc_ms, bool* dst, std::string* abbr)
{
    if (zone == 0)
    {
        int64_t local = utc_ms;
        if (!local_ms_of(utc_ms, local, dst, abbr))
            return 0;
        return local - utc_ms;
    }
    const ZoneRec* r = zone_rec(zone);
    if (!r)
        return 0;
    if (r->named)
        return r->named->offset_at(utc_ms, dst, abbr);
    if (dst)
        *dst = false;
    if (abbr && r->fixed == 0)
        *abbr = "UTC";
    return r->fixed;
}

int64_t zone_utc(int zone, int64_t local)
{
    if (zone == 0)
    {
        int y, m, d;
        const int64_t days = floor_div(local, kDay);
        civil_from_days((int)days, y, m, d);
        int64_t utc = 0;
        utc_ms_of(y, m, d, (int)(local - days * kDay), utc);
        return utc;
    }
    const ZoneRec* r = zone_rec(zone);
    if (!r)
        return local;
    if (r->named)
        return resolve_named(*r->named, local);
    return local - r->fixed;
}

} // namespace date_detail

int date_utc_zone()
{
    static const int utc = register_zone("UTC", 0, nullptr);
    return utc;
}

Date date_from_epoch_ms(int64_t utc_ms)
{
    int64_t local = 0;
    if (!local_ms_of(utc_ms, local))
        return Date{};
    return from_local_ms(local, 0);
}

Date date_from_epoch_ms(int64_t utc_ms, int zone)
{
    if (zone == 0)
        return date_from_epoch_ms(utc_ms);
    if (!zone_rec(zone))
        return Date{};
    return from_local_ms(utc_ms + zone_offset(zone, utc_ms), zone);
}

#if defined(DIL_TEST_HOOKS)
namespace {
int64_t g_test_now_ms = -1;
}
// A test's clock: date_now() answers this instant until it is moved (-1: the system's).
void date_test_set_now(int64_t utc_ms) { g_test_now_ms = utc_ms; }
#endif

Date date_now()
{
#if defined(DIL_TEST_HOOKS)
    if (g_test_now_ms >= 0)
        return date_from_epoch_ms(g_test_now_ms);
#endif
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return date_from_epoch_ms((int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

Date date_today() { return date_start_of_day(date_now()); }

namespace {

// The local day date_day_version() last saw, and when to look again. The quick
// answer is one clock read and two compares; the slow one -- the clock past
// `g_day_next`, set back before `g_day_seen`, or a recheck asked for -- works
// the local date out again, under the lock.
std::mutex            g_day_mutex;
std::atomic<int64_t>  g_day_seen{ 0 };           // UTC ms of the last full look
std::atomic<int64_t>  g_day_next{ INT64_MIN };   // UTC ms of the next one; INT64_MIN: now
std::atomic<uint32_t> g_day_version{ 1 };
int                   g_day_days = INT32_MIN;    // the local day, as Date::days
void (*g_day_wake)(double)       = nullptr;      // the first reader's want_frame_in

int64_t day_now_utc_ms()
{
#if defined(DIL_TEST_HOOKS)
    if (g_test_now_ms >= 0)
        return g_test_now_ms;
#endif
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

uint32_t day_check()
{
    const int64_t now = day_now_utc_ms();
    if (now < g_day_next.load(std::memory_order_acquire) && now >= g_day_seen.load(std::memory_order_relaxed))
        return g_day_version.load(std::memory_order_relaxed);

    std::lock_guard<std::mutex> lock(g_day_mutex);
    const Date    d     = date_from_epoch_ms(now);
    const int64_t kHour = 3600000;
    int64_t       ahead = kHour;
    if (d.valid())
    {
        if (g_day_days != INT32_MIN && d.days != g_day_days)
            g_day_version.fetch_add(1, std::memory_order_relaxed);
        g_day_days = d.days;
        // To the local midnight by the wall clock, which a daylight-saving
        // change before it moves: the hour's cap bounds how late that can make
        // the look, and an early one only looks again.
        if (kDay - d.ms < ahead)
            ahead = kDay - d.ms;
    }
    g_day_seen.store(now, std::memory_order_relaxed);
    g_day_next.store(now + ahead, std::memory_order_release);
    return g_day_version.load(std::memory_order_relaxed);
}

// The counter, and a frame at the next look: what a reader's dependency asks
// (date_day_version), and what globals_epoch() adds once something has read the
// day, so a computed global reading it is looked at again then too.
uint32_t day_epoch()
{
    const uint32_t v = day_check();
    if (g_day_wake)
    {
        const int64_t left = g_day_next.load(std::memory_order_relaxed) - day_now_utc_ms();
        g_day_wake(left > 0 ? left / 1000.0 : 0.0);
    }
    return v;
}

// The host's clock_changed(): look again at the next read, not within the hour.
void day_recheck() { g_day_next.store(INT64_MIN, std::memory_order_release); }

} // namespace

uint32_t date_day_version(void (*wake)(double seconds))
{
    static std::once_flag hooked;
    std::call_once(hooked, [wake] {
        g_day_wake = wake;
        platform::set_day_hooks(&day_epoch, &day_recheck);
    });
    return day_epoch();
}

int64_t date_to_epoch_ms(const Date& d)
{
    if (!d.valid())
        return 0;
    return zone_utc(d.zone, local_ms(d));
}

int date_compare(const Date& a, const Date& b)
{
    if (!a.valid() || !b.valid())
        return a.valid() == b.valid() ? 0 : a.valid() ? 1 : -1;
    if (a.zone == b.zone)
        return a.days != b.days ? (a.days < b.days ? -1 : 1) : a.ms != b.ms ? (a.ms < b.ms ? -1 : 1) : 0;
    const int64_t x = date_to_epoch_ms(a), y = date_to_epoch_ms(b);
    return x < y ? -1 : x > y ? 1 : 0;
}

//-----------------------------------------------------------------------------
// Zones, by handle; by name in dil_date_zone.cpp
//-----------------------------------------------------------------------------

Date date_to_zone(const Date& d, int zone)
{
    if (!d.valid() || zone < 0)
        return Date{};
    if (zone == d.zone)
        return d;
    return date_from_epoch_ms(date_to_epoch_ms(d), zone);
}

Date date_to_utc(const Date& d) { return date_to_zone(d, date_utc_zone()); }
Date date_to_local(const Date& d) { return date_to_zone(d, 0); }

int date_utc_offset(const Date& d)
{
    if (!d.valid())
        return 0;
    return (int)floor_div(zone_offset(d.zone, date_to_epoch_ms(d)), 60000);
}

bool date_is_dst(const Date& d)
{
    if (!d.valid())
        return false;
    bool dst = false;
    zone_offset(d.zone, date_to_epoch_ms(d), &dst, nullptr);
    return dst;
}

//-----------------------------------------------------------------------------
// Reading
//-----------------------------------------------------------------------------

int date_year(const Date& d)
{
    if (!d.valid()) return 0;
    int y, m, day;
    civil_from_days(d.days, y, m, day);
    return y;
}

int date_month(const Date& d)
{
    if (!d.valid()) return 0;
    int y, m, day;
    civil_from_days(d.days, y, m, day);
    return m - 1;
}

int date_day(const Date& d)
{
    if (!d.valid()) return 0;
    int y, m, day;
    civil_from_days(d.days, y, m, day);
    return day;
}

int date_weekday(const Date& d) { return d.valid() ? weekday_of(d.days) : 0; }
int date_hours(const Date& d)   { return d.valid() ? d.ms / 3600000 : 0; }
int date_minutes(const Date& d) { return d.valid() ? d.ms / 60000 % 60 : 0; }
int date_seconds(const Date& d) { return d.valid() ? d.ms / 1000 % 60 : 0; }
int date_millis(const Date& d)  { return d.valid() ? d.ms % 1000 : 0; }

int date_day_of_year(const Date& d)
{
    if (!d.valid()) return 0;
    int y, m, day;
    civil_from_days(d.days, y, m, day);
    return d.days - days_from_civil(y, 1, 1) + 1;
}

namespace {

// The Thursday of the date's ISO week: its year is the week's year.
int iso_thursday(int days)
{
    return days - (weekday_of(days) + 6) % 7 + 3;
}

} // namespace

int date_iso_week(const Date& d)
{
    if (!d.valid()) return 0;
    const int thursday = iso_thursday(d.days);
    int y, m, day;
    civil_from_days(thursday, y, m, day);
    return (thursday - days_from_civil(y, 1, 1)) / 7 + 1;
}

int date_iso_week_year(const Date& d)
{
    if (!d.valid()) return 0;
    int y, m, day;
    civil_from_days(iso_thursday(d.days), y, m, day);
    return y;
}

bool date_is_leap_year(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

int date_days_in_year(int year) { return date_is_leap_year(year) ? 366 : 365; }

// A year has 53 ISO weeks when it starts on a Thursday, or is a leap year
// starting on a Wednesday: when December 28 is in week 53.
int date_weeks_in_year(int year)
{
    const Date dec28 = date_from_ymd(year, 11, 28);
    return dec28.valid() ? date_iso_week(dec28) : 0;
}

//-----------------------------------------------------------------------------
// Arithmetic
//-----------------------------------------------------------------------------

int date_days_in_month(int year, int month)
{
    static const int kDays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    const int64_t months = (int64_t)year * 12 + month;
    const int     y      = (int)floor_div(months, 12);
    const int     m      = (int)(months - (int64_t)y * 12);
    return m == 1 && date_is_leap_year(y) ? 29 : kDays[m];
}

namespace {

// A date's fields replaced, the day clamped to its month's last when `clamp`, the
// rest running over as date_from_ymd's; on the date's own zone.
Date rebuild(const Date& d, int64_t year, int64_t month, int day, int64_t ms, bool clamp)
{
    const int64_t months = year * 12 + month;
    const int64_t ny     = floor_div(months, 12);
    const int     nm     = (int)(months - ny * 12);
    if (ny > 5000000 || ny < -5000000)
        return Date{};
    if (clamp)
    {
        const int last = date_days_in_month((int)ny, nm);
        if (day > last)
            day = last;
    }
    return make((int64_t)days_from_civil(ny, nm + 1, 1) + day - 1, ms, d.zone);
}

struct Ymd
{
    int y, m, d;   // m 0..11
};

Ymd ymd_of(const Date& d)
{
    Ymd r;
    civil_from_days(d.days, r.y, r.m, r.d);
    --r.m;
    return r;
}

} // namespace

Date date_start_of_day(const Date& d)
{
    Date out = d;
    out.ms   = 0;
    return out;
}

Date date_end_of_day(const Date& d)
{
    if (!d.valid())
        return d;
    Date out = d;
    out.ms   = (int)kDay - 1;
    return out;
}

Date date_start_of_week(const Date& d)
{
    if (!d.valid())
        return d;
    const int back = (weekday_of(d.days) - date_first_day_of_week() + 7) % 7;
    return make((int64_t)d.days - back, 0, d.zone);
}

Date date_end_of_week(const Date& d)
{
    if (!d.valid())
        return d;
    const Date s = date_start_of_week(d);
    return make((int64_t)s.days + 6, kDay - 1, d.zone);
}

Date date_start_of_month(const Date& d)
{
    if (!d.valid())
        return d;
    const Ymd t = ymd_of(d);
    return make((int64_t)d.days - (t.d - 1), 0, d.zone);
}

Date date_end_of_month(const Date& d)
{
    if (!d.valid())
        return d;
    const Ymd t = ymd_of(d);
    return make((int64_t)d.days - t.d + date_days_in_month(t.y, t.m), kDay - 1, d.zone);
}

Date date_start_of_year(const Date& d)
{
    if (!d.valid())
        return d;
    return make(days_from_civil(ymd_of(d).y, 1, 1), 0, d.zone);
}

Date date_end_of_year(const Date& d)
{
    if (!d.valid())
        return d;
    return make(days_from_civil(ymd_of(d).y, 12, 31), kDay - 1, d.zone);
}

Date date_add_days(const Date& d, int n)
{
    if (!d.valid())
        return d;
    return make((int64_t)d.days + n, d.ms, d.zone);
}

Date date_add_months(const Date& d, int n)
{
    if (!d.valid())
        return d;
    const Ymd t = ymd_of(d);
    return rebuild(d, t.y, (int64_t)t.m + n, t.d, d.ms, true);
}

Date date_add_years(const Date& d, int n)
{
    if (!d.valid())
        return d;
    const Ymd t = ymd_of(d);
    return rebuild(d, (int64_t)t.y + n, t.m, t.d, d.ms, true);
}

Date date_with_year(const Date& d, int year)
{
    if (!d.valid())
        return d;
    const Ymd t = ymd_of(d);
    return rebuild(d, year, t.m, t.d, d.ms, true);
}

Date date_with_month(const Date& d, int month)
{
    if (!d.valid())
        return d;
    const Ymd t = ymd_of(d);
    return rebuild(d, t.y, month, t.d, d.ms, true);
}

Date date_with_day(const Date& d, int day)
{
    if (!d.valid())
        return d;
    const Ymd t = ymd_of(d);
    return rebuild(d, t.y, t.m, day, d.ms, false);
}

Date date_with_time(const Date& d, int hour, int minute, int second, int ms)
{
    if (!d.valid())
        return d;
    const int64_t t = (int64_t)hour * 3600000 + (int64_t)minute * 60000 + (int64_t)second * 1000 + ms;
    return make(d.days, t, d.zone);
}

Date date_add_ms(const Date& d, int64_t ms)
{
    if (!d.valid())
        return d;
    if (d.zone != 0 && zone_rec(d.zone) && !zone_rec(d.zone)->named)
        return from_local_ms(local_ms(d) + ms, d.zone);   // a fixed offset: no conversion needed
    return date_from_epoch_ms(date_to_epoch_ms(d) + ms, d.zone);
}

namespace {

// `b` on `a`'s clock, for the calendar differences.
Date on_clock_of(const Date& a, const Date& b) { return b.zone == a.zone ? b : date_to_zone(b, a.zone); }

} // namespace

int date_days_to(const Date& a, const Date& b)
{
    if (!a.valid() || !b.valid())
        return 0;
    return on_clock_of(a, b).days - a.days;
}

int date_months_to(const Date& a, const Date& b)
{
    if (!a.valid() || !b.valid())
        return 0;
    const Date    c  = on_clock_of(a, b);
    const Ymd     x  = ymd_of(a), y = ymd_of(c);
    int64_t       n  = ((int64_t)y.y * 12 + y.m) - ((int64_t)x.y * 12 + x.m);
    // Not yet a whole month until the day of the month and the time come round.
    const int64_t ax = (int64_t)x.d * kDay + a.ms, cy = (int64_t)y.d * kDay + c.ms;
    if (n > 0 && cy < ax)
        --n;
    else if (n < 0 && cy > ax)
        ++n;
    return (int)n;
}

int date_years_to(const Date& a, const Date& b) { return date_months_to(a, b) / 12; }

int64_t date_ms_to(const Date& a, const Date& b)
{
    return a.valid() && b.valid() ? date_to_epoch_ms(b) - date_to_epoch_ms(a) : 0;
}

bool date_same_day(const Date& a, const Date& b)
{
    return a.valid() && b.valid() && a.days == on_clock_of(a, b).days;
}

//-----------------------------------------------------------------------------
// The active language
//-----------------------------------------------------------------------------

int date_first_day_of_week() { return lang().first_day; }

std::string date_month_name(int month, int format)
{
    if (month < 0 || month > 11)
        return std::string();
    const Lang& l = lang();
    switch (format)
    {
    case kShortFormat:  return l.months_short[month];
    case kNarrowFormat: return l.months_narrow ? std::string(l.months_narrow[month])
                                               : narrow_of(l.months[month]);
    default:            return l.months[month];
    }
}

std::string date_day_name(int day, int format)
{
    if (day < 0 || day > 6)
        return std::string();
    const Lang& l = lang();
    switch (format)
    {
    case kShortFormat:  return l.days_short[day];
    case kNarrowFormat: return l.days_narrow[day] ? std::string(l.days_narrow[day])
                                                  : narrow_of(l.days[day]);
    default:            return l.days[day];
    }
}

std::string date_month_name_in(const std::string& locale, int month, int format, bool standalone)
{
    if (month < 0 || month > 11)
        return std::string();
    // The "C" locale (a name it does not know) has no narrow month names: the number.
    if (format == kNarrowFormat && !locale.empty() && i18n::dil_locale_name(locale) == "C")
        return std::to_string(month + 1);
    const Lang& l = lang_for(locale.empty() ? i18n::current_language() : locale.c_str());
    switch (format)
    {
    case kShortFormat:  return standalone ? l.months_short[month] : short_month(l, month, true);
    case kNarrowFormat: return l.months_narrow ? std::string(l.months_narrow[month]) : narrow_of(l.months[month]);
    default:            return !standalone && l.months_fmt ? l.months_fmt[month] : l.months[month];
    }
}

std::string date_day_name_in(const std::string& locale, int day, int format, bool standalone)
{
    if (day < 0 || day > 6)
        return std::string();
    const Lang& l = lang_for(locale.empty() ? i18n::current_language() : locale.c_str());
    switch (format)
    {
    case kShortFormat:  return standalone ? l.days_short[day] : short_day(l, day, true);
    case kNarrowFormat: return l.days_narrow[day] ? std::string(l.days_narrow[day]) : narrow_of(l.days[day]);
    default:            return l.days[day];
    }
}

namespace {

// Dil.TextDate, Dil.ISODate, Dil.ISODateWithMs and Dil.RFC2822Date: the fixed
// formats, in English whatever the language.
// `what` is 1 the date, 2 the time, 3 both.
std::string fixed_format(const Date& d, int format, int what)
{
    const Lang& en = kLangs[0];
    const Ymd   t  = ymd_of(d);
    const int   wd = weekday_of(d.days);
    char        date[64] = {}, time[32] = {};
    std::string zone;

    switch (format)
    {
    case kISODate:
    case kISODateWithMs:
        // No ISO date is written outside 0..9999.
        if (t.y < 0 || t.y > 9999)
            return std::string();
        snprintf(date, sizeof(date), "%04d-%02d-%02d", t.y, t.m + 1, t.d);
        if (format == kISODateWithMs)
            snprintf(time, sizeof(time), "%02d:%02d:%02d.%03d", d.ms / 3600000, d.ms / 60000 % 60,
                     d.ms / 1000 % 60, d.ms % 1000);
        else
            snprintf(time, sizeof(time), "%02d:%02d:%02d", d.ms / 3600000, d.ms / 60000 % 60, d.ms / 1000 % 60);
        if (what == 1)
            return date;
        if (what == 2)
            return time;
        // The machine's clock says nothing of its zone; UTC is
        // "Z" and any other zone its offset then.
        if (d.zone == date_utc_zone())
            zone = "Z";
        else if (d.zone != 0)
            zone = offset_text(zone_offset(d.zone, date_to_epoch_ms(d)), true);
        return std::string(date) + "T" + time + zone;

    case kRFC2822Date:
        snprintf(date, sizeof(date), "%02d %s %s", t.d, en.months_short[t.m], year_text(t.y).c_str());
        snprintf(time, sizeof(time), "%02d:%02d:%02d", d.ms / 3600000, d.ms / 60000 % 60, d.ms / 1000 % 60);
        if (what == 1)
            return date;
        if (what == 2)
            return time;
        return std::string(date) + " " + time + " " + offset_text(zone_offset(d.zone, date_to_epoch_ms(d)), false);

    default:   // kTextDate
        snprintf(time, sizeof(time), "%02d:%02d:%02d", d.ms / 3600000, d.ms / 60000 % 60, d.ms / 1000 % 60);
        if (what == 1)
        {
            snprintf(date, sizeof(date), "%s %s %d %d", en.days_short[wd], en.months_short[t.m], t.d, t.y);
            return date;
        }
        if (what == 2)
            return time;
        snprintf(date, sizeof(date), "%s %s %d %s %d", en.days_short[wd], en.months_short[t.m], t.d, time, t.y);
        if (d.zone == date_utc_zone())
            zone = " GMT";
        else if (d.zone != 0)
            zone = " GMT" + offset_text(zone_offset(d.zone, date_to_epoch_ms(d)), true);
        return date + zone;
    }
}

bool is_fixed_format(int format)
{
    return format == kTextDate || format == kISODate || format == kISODateWithMs || format == kRFC2822Date;
}

} // namespace

std::string date_format(const Date& d, int format)
{
    if (is_fixed_format(format))
        return d.valid() ? fixed_format(d, format, 1) : std::string();
    const Lang& l = lang();
    return date_format(d, std::string(format == kLongFormat ? l.long_format : l.short_format));
}

std::string date_format_date_time(const Date& d, int format)
{
    if (is_fixed_format(format))
        return d.valid() ? fixed_format(d, format, 3) : std::string();
    if (!d.valid())
        return std::string();
    return date_format(d, format) + " " + date_time_format(d, format);
}

std::string date_time_pattern(int format)
{
    const Lang& l = lang();
    bool      h24 = l.h24_default >= 0 ? l.h24_default == 1 : std::string(l.code) != "en";
    const int system = dil::platform::system_24_hour();
    if (system >= 0)
        h24 = system == 1;
    const bool secs = format == kLongFormat;
    if (const char* p = (h24 ? l.time24 : l.time12)[secs ? 1 : 0])
        return p;
    if (h24)
        return secs ? "HH:mm:ss" : "HH:mm";
    return secs ? "h:mm:ss AP" : "h:mm AP";
}

std::string date_time_format(const Date& d, int format)
{
    if (is_fixed_format(format))
        return d.valid() ? fixed_format(d, format, 2) : std::string();
    return date_format(d, date_time_pattern(format));
}

std::string date_to_iso_string(const Date& d)
{
    if (!d.valid())
        return std::string();
    const Date u = date_to_utc(d);
    const Ymd  t = ymd_of(u);
    char       year[16];
    // JavaScript's expanded years: six digits and a sign outside 0..9999.
    if (t.y < 0 || t.y > 9999)
        snprintf(year, sizeof(year), "%c%06d", t.y < 0 ? '-' : '+', t.y < 0 ? -t.y : t.y);
    else
        snprintf(year, sizeof(year), "%04d", t.y);
    char buf[64];
    snprintf(buf, sizeof(buf), "%s-%02d-%02dT%02d:%02d:%02d.%03dZ", year, t.m + 1, t.d, u.ms / 3600000,
             u.ms / 60000 % 60, u.ms / 1000 % 60, u.ms % 1000);
    return buf;
}

std::string date_format(const Date& d, const std::string& p)
{
    if (!d.valid())
        return std::string();

    const Lang& l = lang();
    auto nd = [&](const std::string& n) { return native_digits_of(l, n); };
    int y, m, day;
    civil_from_days(d.days, y, m, day);
    const int wd   = weekday_of(d.days);
    const int hour = d.ms / 3600000;

    // "h" is a 12-hour clock when an AM/PM marker is written anywhere in the
    // pattern.
    bool meridiem = false;
    {
        bool quoted = false;
        for (size_t i = 0; i < p.size(); ++i)
        {
            if (p[i] == '\'')
                quoted = !quoted;
            else if (!quoted && (p[i] == 'A' || p[i] == 'a'))
                meridiem = true;
        }
    }

    // The zone's offset then, worked out once, when a 't' asks for it.
    bool        have_zone = false;
    int64_t     offset    = 0;
    std::string abbr;
    auto zone_info = [&]() {
        if (!have_zone)
        {
            offset    = zone_offset(d.zone, date_to_epoch_ms(d), nullptr, &abbr);
            have_zone = true;
        }
    };

    std::string out;
    for (size_t i = 0; i < p.size();)
    {
        const char c = p[i];

        if (c == '\'')
        {
            // 'quoted text', and '' for an apostrophe -- on its own or inside
            // the quotes ('it''s').
            if (i + 1 < p.size() && p[i + 1] == '\'')
            {
                out += '\'';
                i += 2;
                continue;
            }
            for (++i; i < p.size(); ++i)
            {
                if (p[i] != '\'')
                    out += p[i];
                else if (i + 1 < p.size() && p[i + 1] == '\'')
                    out += p[i++];
                else
                    break;
            }
            if (i < p.size())
                ++i;
            continue;
        }

        size_t run = 1;
        while (i + run < p.size() && p[i + run] == c)
            ++run;

        switch (c)
        {
        case 'd':
            if (run == 1)       out += nd(std::to_string(day));
            else if (run == 2)  out += nd(pad(day, 2));
            else if (run == 3)  out += short_day(l, wd, true);
            else                out += l.days[wd];
            i += run > 4 ? 4 : run;
            continue;
        case 'M':
            if (run == 1)       out += nd(std::to_string(m));
            else if (run == 2)  out += nd(pad(m, 2));
            else if (run == 3)  out += short_month(l, m - 1, true);
            else                out += l.months_fmt ? l.months_fmt[m - 1] : l.months[m - 1];
            i += run > 4 ? 4 : run;
            continue;
        case 'y':
            // four or more take "yyyy", two or three "yy", and what is
            // left over is read again ("yyy" is "26y", "yyyyy" "2026y"). A
            // year past 9999 is signed.
            if (run >= 4)       { out += (y > 9999 ? "+" : "") + nd(year_text(y)); i += 4; continue; }
            if (run >= 2)       { out += nd(pad((y % 100 + 100) % 100, 2)); i += 2; continue; }
            break;
        case 'h':
        case 'H':
        {
            const int v = c == 'h' && meridiem ? (hour % 12 == 0 ? 12 : hour % 12) : hour;
            out += nd(run == 1 ? std::to_string(v) : pad(v, 2));
            i += run > 2 ? 2 : run;
            continue;
        }
        case 'm':
            out += nd(run == 1 ? std::to_string(d.ms / 60000 % 60) : pad(d.ms / 60000 % 60, 2));
            i += run > 2 ? 2 : run;
            continue;
        case 's':
            out += nd(run == 1 ? std::to_string(d.ms / 1000 % 60) : pad(d.ms / 1000 % 60, 2));
            i += run > 2 ? 2 : run;
            continue;
        case 'z':
        {
            // The milliseconds as the fraction of the second they are --
            // "zzz" always three digits, "z" and "zz" without the trailing
            // zeros (50 ms "05", 500 ms "5", 0 ms "0").
            std::string f = pad(d.ms % 1000, 3);
            if (run < 3)
                while (f.size() > 1 && f.back() == '0')
                    f.pop_back();
            out += nd(f);
            i += run > 3 ? 3 : run;
            continue;
        }
        case 't':
        {
            // Zone tokens: t the abbreviation ("CEST", or "GMT-3" for a
            // zone that has none), tt "-0300", ttt "-03:00", tttt the zone's name;
            // a longer run is read again.
            zone_info();
            const size_t n = run > 4 ? 4 : run;
            if (n == 1)
                out += abbr.empty() ? gmt_name(offset) : abbr;
            else if (n == 2)
                out += offset_text(offset, false);
            else if (n == 3)
                out += offset_text(offset, true);
            else
            {
                std::string name = d.zone != 0 ? zone_id(d.zone)
                                 : g_local_zone_name ? g_local_zone_name() : std::string();
                out += name.empty() ? (abbr.empty() ? gmt_name(offset) : abbr) : name;
            }
            i += n;
            continue;
        }
        case 'A':
        case 'a':
        {
            const bool   two  = i + 1 < p.size() && (p[i + 1] == 'P' || p[i + 1] == 'p');
            const bool   pm   = hour >= 12;
            const bool   upper = c == 'A';
            {
                std::string t = pm ? l.pm : l.am;
                if (!upper)
                    for (char& ch : t)
                        if (ch >= 'A' && ch <= 'Z')
                            ch = (char)(ch + 32);
                out += t;
            }
            i += two ? 2 : 1;
            continue;
        }
        default:
            break;
        }

        // Not a token: written as it is.
        out.append(run, c);
        i += run;
    }
    return out;
}

//-----------------------------------------------------------------------------
// Calendar
//-----------------------------------------------------------------------------

std::vector<CalendarDay> date_calendar_days(int year, int month)
{
    std::vector<CalendarDay> cells;
    cells.reserve(42);

    const Date first = date_from_ymd(year, month, 1);
    if (!first.valid())
        return cells;

    // The cell the 1st falls in: as many days before it as it is past the first
    // weekday, and never none -- a month that starts on the first day of the week
    // still opens with a whole row of the month before.
    int lead = (weekday_of(first.days) - date_first_day_of_week() + 7) % 7;
    if (lead == 0)
        lead = 7;

    const Date today = date_now();
    for (int i = 0; i < 42; ++i)
    {
        CalendarDay c;
        c.date        = Date{};
        c.date.days   = first.days - lead + i;
        c.date.ms     = 0;
        int y, m, d;
        civil_from_days(c.date.days, y, m, d);
        c.day         = d;
        c.month       = m - 1;
        c.year        = y;
        c.today       = c.date.days == today.days;
        c.week_number = date_iso_week(c.date);
        cells.push_back(c);
    }
    return cells;
}

std::vector<WeekdayName> date_calendar_weekdays()
{
    std::vector<WeekdayName> days;
    days.reserve(7);
    const int first = date_first_day_of_week();
    for (int i = 0; i < 7; ++i)
    {
        WeekdayName w;
        w.day         = (first + i) % 7;
        w.short_name  = date_day_name(w.day, kShortFormat);
        w.narrow_name = date_day_name(w.day, kNarrowFormat);
        w.long_name   = date_day_name(w.day, kLongFormat);
        days.push_back(w);
    }
    return days;
}

} // namespace dil
