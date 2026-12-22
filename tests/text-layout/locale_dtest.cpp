// Complex-text stage L: the CLDR locale tables (dil_locale.h) behind
// Number.toLocaleString() and the date formats. Links dil_i18n.cpp, dil_date.cpp
// and a handful of generated dil_loc_*.cpp, nothing else.
//
//   .\tests\text-layout\locale-dtest.ps1
#include "dil/runtime/dil_date.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_locale.h"
#include "dil/runtime/dil_screen.h"

#include "dil/test/dil_test.h"

// dil_screen.cpp is a whole runtime; the two things dil_date.cpp asks of it.
namespace dil { namespace platform {
int system_24_hour() { return -1; }
void set_day_hooks(uint32_t (*)(), void (*)()) {}
} }

using namespace dil;

namespace {
void is(const std::string& got, const std::string& want, const char* what)
{
    EXPECT2(got == want, std::string(what) + " (got '" + got + "', want '" + want + "')");
}
std::string num(const char* lang, double v, int decimals)
{
    i18n::set_language(lang);
    return i18n::format_number(v, decimals);
}
} // namespace

DIL_TEST(Locale, numbers_latin)
{
    is(num("en", 1234567.891, 2), "1,234,567.89", "en");
    is(num("de", 1234567.891, 2), "1.234.567,89", "de");
    is(num("de-CH", 1234567.5, 1), "1'234'567.5", "de-CH apostrophe");
    is(num("fr", 1234.5, 1), "1\xE2\x80\xAF" "234,5", "fr narrow no-break space");
    is(num("de", -1234.5, 1), "-1.234,5", "negative");
}

DIL_TEST(Locale, minimum_grouping)
{
    is(num("es", 1234, 0), "1234", "es: four digits are not grouped");
    is(num("es", 12345, 0), "12.345", "es: five are");
    is(num("pl", 1234, 0), "1234", "pl");
    is(num("en", 1234, 0), "1,234", "en groups four");
}

DIL_TEST(Locale, indian_grouping)
{
    is(num("hi", 1234567, 0), "12,34,567", "hi 3,2");
    is(num("en-IN", 123456789, 0), "12,34,56,789", "en-IN");
}

DIL_TEST(Locale, native_digits)
{
    is(num("fa", 1234.5, 1), "\xDB\xB1\xD9\xAC\xDB\xB2\xDB\xB3\xDB\xB4\xD9\xAB\xDB\xB5", "fa Persian digits");
    const std::string ar = num("ar-EG", 2026, 0);
    EXPECT2(ar.find("\xD9\xA2") != std::string::npos, "ar-EG uses Arabic-Indic digits: " + ar);
    EXPECT2(num("bn", 12, 0) == "\xE0\xA7\xA7\xE0\xA7\xA8", "bn Bengali digits");
}

DIL_TEST(Locale, falls_back_without_a_locale)
{
    // Nothing linked for Swahili's neighbour: the built-in rules answer.
    is(num("xx", 1234.5, 1), "1,234.5", "unknown language");
    is(num("", 1234.5, 1), "1,234.5", "no language");
}

// Review 2026-11-01b: printf takes a half to the even digit; the number formats (and so
// Number.toLocaleString and %L1) takes it up. Only an exact half: 1.005 is
// 1.00499... as a double, and stays "1.00" in both.
DIL_TEST(Locale, a_half_rounds_up)
{
    is(num("en", 2.5, 0), "3", "2.5");
    is(num("en", 1234.5, 0), "1,235", "1234.5");
    is(num("en", 0.125, 2), "0.13", "0.125");
    is(num("en", -2.5, 0), "-3", "-2.5");
    is(num("de", 0.5, 0), "1", "de, 0.5");
    is(num("en", 1.005, 2), "1.00", "1.005 is below the half");
    is(num("en", 3.5, 0), "4", "an odd digit up, as before");
    is(num("xx", 2.5, 0), "3", "the built-in rules too");
    is(num("en", 1e22 + 0.0, 1), "10,000,000,000,000,000,000,000.0", "a whole number has no half");
}

DIL_TEST(Locale, tag_matching)
{
    EXPECT2(locale::find("de-CH") && std::string(locale::find("de-CH")->tag) == "de-CH", "exact");
    EXPECT2(locale::find("de_AT") && std::string(locale::find("de_AT")->tag) == "de-AT", "underscore");
    EXPECT2(locale::find("de-DE") && std::string(locale::find("de-DE")->tag) == "de", "region falls to language");
    EXPECT2(locale::find("zh-TW") && std::string(locale::find("zh-TW")->tag) == "zh-Hant", "zh-TW");
    EXPECT2(locale::find("zh-CN") && std::string(locale::find("zh-CN")->tag) == "zh", "zh-CN");
    EXPECT2(locale::find("xx") == nullptr, "unknown");
}

DIL_TEST(Locale, dates)
{
    const Date d = date_from_ymd(2026, 9, 4, 15, 30, 0);   // Sunday 4 October 2026
    i18n::set_language("de");
    is(date_format(d, kLongFormat), "Sonntag, 4. Oktober 2026", "de long");
    is(date_format(d, kShortFormat), "04.10.26", "de short");
    is(date_time_format(d, kShortFormat), "15:30", "de time");
    is(date_month_name(9, kLongFormat), "Oktober", "de month");
    is(date_day_name(0, kLongFormat), "Sonntag", "de weekday");
    EXPECT2(date_first_day_of_week() == 1, "de weeks start on Monday");

    i18n::set_language("fa");
    is(date_format(d, "dd/MM/yyyy"), "\xDB\xB0\xDB\xB4/\xDB\xB1\xDB\xB0/\xDB\xB2\xDB\xB0\xDB\xB2\xDB\xB6", "fa native digits in dates");

    i18n::set_language("ar-EG");
    EXPECT2(date_first_day_of_week() == 6, "Egypt's weeks start on Saturday");

    i18n::set_language("en");
    EXPECT2(date_first_day_of_week() == 0, "en weeks start on Sunday");
    is(date_time_format(d, kShortFormat), "3:30\xE2\x80\xAF" "PM", "en 12-hour clock with narrow no-break space");

    i18n::set_language("ja");
    is(date_month_name(0, kLongFormat), "1\xE6\x9C\x88", "ja month");
}

// The pattern letters.12 writes them (the reference run's Dil.formatDateTime,
// review 2026-11-01): "z" is the fraction of the second without its trailing
// zeros, a run of y's longer than a token leaves the rest to be read again,
// and '' inside quotes is an apostrophe.
DIL_TEST(Locale, date_tokens)
{
    i18n::set_language("en");
    const Date d = date_from_ymd(2026, 0, 5, 13, 4, 5, 50);
    is(date_format(d, "h:m:s.z|zz|zzz|y|yyy|yyyyy|hhh|AP|ap|a|A"), "1:4:5.05|05|050|y|26y|2026y|011|PM|pm|pm|PM",
       "tokens at 13:04:05.050");
    const Date e = date_from_ymd(2026, 0, 5, 0, 4, 5, 500);
    is(date_format(e, "h AP|z|zzz|MMMMM|ddddd|'it''s'|''"), "12 AM|5|500|January1|Monday5|it's|'",
       "tokens at 00:04:05.500");
    is(date_format(date_from_ymd(2026, 0, 5, 1, 2, 3, 0), "s.z"), "3.0", "z of no milliseconds");
    is(date_format(date_from_ymd(12026, 0, 5), "yyyy"), "+12026", "a five-digit year is signed");
}

DIL_TEST(Locale, ru_month_cases)
{
    const Date d = date_from_ymd(2026, 0, 5);
    i18n::set_language("ru");
    EXPECT2(date_format(d, "d MMMM yyyy").find("\xD1\x8F\xD0\xBD\xD0\xB2\xD0\xB0\xD1\x80\xD1\x8F") != std::string::npos,
            "ru: in a date the month is genitive (января)");
    is(date_month_name(0, kLongFormat), "\xD1\x8F\xD0\xBD\xD0\xB2\xD0\xB0\xD1\x80\xD1\x8C", "ru: alone it is nominative (январь)");
}

// Review 2026-11-02i: date_to_epoch_ms / date_from_epoch_ms went through the C
// library, whose Windows build refuses anything before 1970 (an invalid date one
// way, -1000 the other) and whose 32-bit Android time_t ends in January 2038.
// Each date must come back as it went, and sit within a day of its UTC reading
// (no zone is more than 14 hours off).
DIL_TEST(Date, epoch_conversions_reach_before_1970_and_past_2038)
{
    struct Ymd { int y, mo, d, h, mi, s; };
    const Ymd cases[] = { { 1650, 0, 1, 12, 0, 0 },  { 1900, 2, 1, 12, 0, 0 },   { 1950, 5, 15, 8, 30, 0 },
                          { 1969, 11, 31, 23, 59, 59 }, { 1970, 0, 1, 0, 0, 0 }, { 2026, 10, 2, 12, 0, 0 },
                          { 2038, 0, 19, 12, 0, 0 },  { 2045, 6, 4, 18, 0, 0 },   { 2100, 1, 28, 12, 0, 0 },
                          { 3500, 3, 3, 12, 0, 0 } };
    for (const Ymd& c : cases)
    {
        const dil::Date d = dil::date_from_ymd(c.y, c.mo, c.d, c.h, c.mi, c.s, 250);
        VERIFY(d.valid());
        const int64_t utc   = dil::date_to_epoch_ms(d);
        const int64_t naive = (int64_t)d.days * 86400000LL + d.ms;   // the wall clock read as UTC
        const int64_t off   = naive - utc;
        VERIFY2(off >= -14 * 3600000LL && off <= 14 * 3600000LL,
                std::to_string(c.y) + ": " + std::to_string(off / 60000) + " minutes from UTC");
        const dil::Date back = dil::date_from_epoch_ms(utc);
        VERIFY2(back == d, std::to_string(c.y) + " did not come back as it went");
    }
    // One millisecond before the epoch is a real moment on every system.
    VERIFY(dil::date_from_epoch_ms(-1).valid());
    VERIFY(dil::date_from_epoch_ms(-2208988800000LL).valid());   // 1900-01-01 UTC
}

// Dil.locale(name) and the Number.toLocaleString(locale, format, precision),
// the Locale's properties and names, Number.fromLocaleString: the reference run's
// answers for 12 locales (en_US de_DE pt_BR fr_FR ar_EG hi_IN ja_JP ru_RU de_CH
// es_ES; "de", a language alone; "xx_YY", one the reference does not know -- the "C"
// locale), review 2026-11-05f. locale_cases.inc is generated from them.
namespace {
std::string num_text(double v)
{
    char b[64];
    snprintf(b, sizeof b, "%.10g", v);
    return b;
}
struct RefCase
{
    const char* what;
    std::string got;
    const char* want;
};
} // namespace

DIL_TEST(Locale, locale_answers)
{
    i18n::set_language("en");
    const RefCase cases[] = {
#include "locale_cases.inc"
    };
    int bad = 0;
    for (const RefCase& c : cases)
        if (c.got != c.want)
        {
            printf("  %s: got '%s', want '%s'\n", c.what, c.got.c_str(), c.want);
            ++bad;
        }
    COMPARE(bad, 0);
}