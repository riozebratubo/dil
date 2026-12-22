// What dil_date.cpp shares with dil_date_zone.cpp, dil_date_parse.cpp and
// dil_date_relative.cpp: the civil calendar, the zone registry and the active
// language's names. Not for apps; dil_date.h is the interface.
#pragma once

#include <stdint.h>

#include <string>

#include "dil/runtime/dil_date.h"

namespace dil {
namespace locale {
struct Data;
}

namespace date_detail {

constexpr int64_t kDay = 86400000;   // ms

int64_t floor_div(int64_t a, int64_t b);

// Howard Hinnant's civil-calendar algorithms: days since 1970-01-01 for a proleptic
// Gregorian year, month 1..12 and day 1..31, and back.
int  days_from_civil(int64_t y, int m, int d);
void civil_from_days(int z, int& y, int& m, int& d);
int  weekday_of(int days);   // 0 Sunday

// A date from days and milliseconds that may run over (ms past a day carries),
// on `zone`'s clock; invalid far outside any calendar.
Date make(int64_t days, int64_t ms, int zone);

// A named zone's rules, which dil_date_zone.cpp reads from the system.
struct NamedZone
{
    virtual ~NamedZone() = default;
    // Local minus UTC, in ms, at the UTC instant; whether it is daylight time,
    // and the abbreviation the tz data gives ("CEST", "-03"), when asked.
    virtual int64_t offset_at(int64_t utc_ms, bool* dst, std::string* abbr) = 0;
};

// The registry of zones a Date's `zone` names. Handle 0 is the machine's zone
// and has no entry. A name registers once; later calls return its handle.
// `named` is owned by the registry from then on.
int register_zone(const std::string& id, int64_t fixed_offset_ms, NamedZone* named);
int find_zone(const std::string& id);                 // -1: not registered yet
// "UTC", "Z", "GMT", "+05:30", "-0300", "+02", "UTC+2", "GMT-3": the fixed zone's
// handle; -1 when `text` is none of those forms.
int fixed_zone(const std::string& text);
std::string zone_id(int zone);                        // "" for 0

// Local minus UTC at the instant, in the zone; and the instant of a wall-clock
// moment there (ms since 1970-01-01 on the zone's calendar).
int64_t zone_offset(int zone, int64_t utc_ms, bool* dst = nullptr, std::string* abbr = nullptr);
int64_t zone_utc(int zone, int64_t local_ms);

// What dil_date_zone.cpp lends the rest once it is linked: the machine's zone by
// name. Null when it is not.
extern std::string (*g_local_zone_name)();

#ifdef __ANDROID__
// Android only: the machine's zone as a named zone (persist.sys.timezone, read from the
// system's tzdata by dil_date_zone.cpp), or -1 when its name is unknown. The machine's
// local time is read through it, not the C library: bionic's 64-bit-time shim on the
// 32-bit ABIs (localtime64_r, mktime64) is wrong around 1970 -- a two-hour offset, then a
// year's jump (found by rdil's tests on the phone, 2026-12-05). Referenced from
// dil_date.cpp, so on Android a date links dil_date_zone.cpp.
int machine_named_zone();
#endif

// "GMT-3", "GMT+5:30", "GMT": how ICU writes an offset that has no
// abbreviation.
std::string gmt_name(int64_t offset_ms);
// "+05:30" (colon) or "+0530".
std::string offset_text(int64_t offset_ms, bool colon);

// The active language's names, for reading them back (dil_date_parse.cpp).
struct LangNames
{
    const char* code;
    const char* months[12];        // long, inside a date
    const char* months_alone[12];  // long, standalone
    const char* months_short[12];  // short, inside a date
    const char* months_short_alone[12];
    const char* days[7];
    const char* days_short[7];
    const char* days_short_fmt[7];
    const char* am;
    const char* pm;
};
void lang_names(LangNames& out);
void english_names(LangNames& out);

// The active language's two-letter code, and its generated CLDR locale when one
// is linked (dil_locale.h), for dil_date_relative.cpp.
const char*         lang_code();
const locale::Data* lang_locale();
// ASCII digits in the active language's own ones, where it has them.
std::string native_digits(const std::string& ascii);

} // namespace date_detail
} // namespace dil
