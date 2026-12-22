// DIL locale data: how a language writes numbers, dates and times.
//
// Opt-in. Nothing here is linked into an app that does not ask for it: a locale
// is one generated file (dil/runtime/locale/dil_loc_<tag>.cpp, made from Unicode
// CLDR by tests/text-layout/gen_locale.py) that an app's CMake `LOCALES` lists, and
// that registers itself before main(). With none linked, number and date
// formatting is what it always was (dil_i18n.cpp's separators, dil_date.cpp's six
// built-in languages); with one linked for the active language, it wins:
//
//     dil_android_app(... LOCALES de fr ar hi)        # CMake
//     dil::i18n::set_language("ar");                  # 1234.5.toLocaleString() -> ١٬٢٣٤٫٥
//
// A language tag is matched whole first ("de-CH"), then without its last
// subtag, down to the language ("de"); "zh-TW", "zh-HK" and "zh-MO" read as
// "zh-Hant". Calendars are the Gregorian one for every locale (Thai Buddhist,
// Persian and Hijri years are not computed), and currencies are not formatted.
#pragma once

#include <stdint.h>

#include <vector>

namespace dil {
namespace locale {

struct Data
{
    const char* tag;                // "de-CH"

    // Numbers. `digits` is ten UTF-8 digits when the locale's own are not 0-9
    // (Arabic-Indic, Devanagari, Bengali...), else digits[0] is null.
    const char* decimal;
    const char* group;
    const char* minus;
    const char* percent;
    const char* digits[10];
    uint8_t     group_primary;      // digits in the lowest group; 0: no grouping
    uint8_t     group_secondary;    // in the others (Indian 3,2)
    uint8_t     min_grouping;       // the leading group must have this many digits (Spanish, Polish: 2)

    // Dates. Months are January first, weekdays Sunday first.
    const char* months[12];             // in a date, long ("января")
    const char* months_standalone[12];  // alone, long ("январь")
    const char* months_short[12];       // in a date, abbreviated
    const char* months_short_standalone[12];
    const char* months_narrow[12];
    const char* days[7];                // long
    const char* days_short[7];          // abbreviated
    const char* days_narrow[7];
    const char* am;
    const char* pm;
    const char* date_long;              // DIL's patterns: dddd d MMMM yyyy
    const char* date_short;
    const char* time_short_24;          // HH:mm
    const char* time_short_12;          // h:mm AP
    const char* time_long_24;           // HH:mm:ss
    const char* time_long_12;
    bool        time_24_default;        // the locale's own clock, when the system says nothing
    uint8_t     first_day;              // 0 Sunday .. 6 Saturday

    // Relative time, CLDR's long forms (dil_date_relative.cpp): for second, minute,
    // hour, day, week, month and year, the future then the past pattern ("in {0}
    // days") in each plural category -- zero, one, two, few, many, other, null
    // where the language has none -- so [unit * 12 + past * 6 + category]; the
    // words for -2..2 of each ("yesterday"; null where there are none), [unit * 5
    // + 2 + n]; and the cardinal plural rule that picks the category for a count.
    const char* const* relative       = nullptr;
    const char* const* relative_words = nullptr;
    int (*plural)(int n)              = nullptr;   // 0 zero .. 5 other
};

// Called by a generated locale file before main().
void register_locale(const Data* d);

// The data for a language tag, or null: nothing linked for it.
const Data* find(const char* tag);

// The tags of every table linked into the app (what LOCALES listed).
std::vector<const char*> tags();

} // namespace locale
} // namespace dil
