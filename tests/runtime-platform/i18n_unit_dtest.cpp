// i18n_unit_test.cpp ported onto dil/test's DIL_TEST/
// EXPECT2. Already a plain unit test against dil/runtime/dil_i18n.cpp (no
// .dil, no dilc, no Screen<T>), so the port is mechanical: every check()/
// check_str() call becomes EXPECT2, one DIL_TEST per original scenario.
//
// Kept in its own binary, not linked beside i18n_catalog_dtest.cpp's real
// fr.catalog.cpp: this file's own register_and_switch test registers a
// *hand-built* "fr" catalog at run time, and dil_i18n.h says plainly
// "registering the same language twice replaces the earlier one" -- sharing
// a process with the real catalog would make whichever test ran last silently
// blow away the other's "fr", exactly the kind of global-state collision
// md's Risks section warns about (and -shuffle would have to catch
// it project-wide instead of this file naming the reason up front).
//
//   .\tests\runtime-platform\i18n-unit-dtest.ps1
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_plural_rules.h"

#include "dil/test/dil_test.h"

using namespace dil::i18n;

namespace {
void check(bool ok, const std::string& what) { EXPECT2(ok, what); }
void check_str(const std::string& got, const char* want, const std::string& what)
{
    EXPECT2(got == want, what + " (got '" + got + "', want '" + want + "')");
}
} // namespace

DIL_TEST(I18nUnit, no_catalog_falls_back)
{
    // No catalog loaded: every tr() falls back to its source text.
    check_str(tr("", "", "Hello", -1), "Hello", "no catalog: singular falls back");
    check_str(tr("", "", "%n item(s)", 3), "3 item(s)", "no catalog: plural falls back, %n substituted");
    check_str(tr("", "", "%n item(s)", 1), "1 item(s)", "no catalog: n=1 still substitutes");
}

DIL_TEST(I18nUnit, register_and_switch)
{
    // A hand-built catalog, sorted by (context, msgid) as dilc would emit it.
    static const char* const kFileForms[] = { "%n files" };
    static const CatalogEntry kEntries[] = {
        { "", "%n file(s)", "%n file", kFileForms, 1 },
        { "", "Close",      "Fermer",  nullptr,     0 },
        { "", "Hello",      "Bonjour", nullptr,     0 },
        { "MainScreen", "Open", "Ouvrir", nullptr,  0 },
    };
    static const Catalog kFrench = { "fr", PluralRule::ZeroOneOther, kEntries, 4 };
    register_catalog(&kFrench);

    check(current_language() == std::string(""), "current_language starts empty");
    const uint32_t v0 = version();

    set_language("fr");
    check(version() != v0, "set_language bumps version");
    const uint32_t v1 = version();
    check_str(current_language(), "fr", "current_language reflects the switch");

    check_str(tr("", "", "Hello", -1), "Bonjour", "simple lookup");
    check_str(tr("MainScreen", "", "Open", -1), "Ouvrir", "context-qualified lookup");
    check_str(tr("", "", "Goodbye", -1), "Goodbye", "missing entry falls back to source");

    // ZeroOneOther: n==0 or n==1 -> form 0 ("%n file"), else form 1 ("%n files").
    check_str(tr("", "", "%n file(s)", 0), "0 file", "plural form 0 at n=0 (French rule)");
    check_str(tr("", "", "%n file(s)", 1), "1 file", "plural form 0 at n=1");
    check_str(tr("", "", "%n file(s)", 2), "2 files", "plural form 1 at n=2");
    check_str(tr("", "", "%n file(s)", 5), "5 files", "plural form 1 at n=5");

    // Re-asserting the same language is a no-op: no version bump, no reload cost.
    set_language("fr");
    check(version() == v1, "re-setting the same language does not bump version");

    set_language("");
    check(version() != v1, "clearing the language bumps version");
    check_str(tr("", "", "Hello", -1), "Hello", "cleared language falls back to source");
}

DIL_TEST(I18nUnit, plural_rules)
{
    // Plural rule families in isolation, a few representative counts each.
    check(plural_index(PluralRule::None, 0) == 0, "None: always form 0 (n=0)");
    check(plural_index(PluralRule::None, 5) == 0, "None: always form 0 (n=5)");
    check(plural_index(PluralRule::OneOther, 1) == 0, "OneOther: n=1 -> 0");
    check(plural_index(PluralRule::OneOther, 0) == 1, "OneOther: n=0 -> 1");
    check(plural_index(PluralRule::OneOther, 2) == 1, "OneOther: n=2 -> 1");
    // Slavic (ru-like): 1,21,31.. -> 0; 2-4,22-24.. -> 1; else -> 2.
    check(plural_index(PluralRule::Slavic, 1) == 0,  "Slavic: n=1 -> 0");
    check(plural_index(PluralRule::Slavic, 21) == 0, "Slavic: n=21 -> 0");
    check(plural_index(PluralRule::Slavic, 11) == 2, "Slavic: n=11 -> 2 (teen exception)");
    check(plural_index(PluralRule::Slavic, 2) == 1,  "Slavic: n=2 -> 1");
    check(plural_index(PluralRule::Slavic, 22) == 1, "Slavic: n=22 -> 1");
    check(plural_index(PluralRule::Slavic, 12) == 2, "Slavic: n=12 -> 2 (teen exception)");
    check(plural_index(PluralRule::Slavic, 5) == 2,  "Slavic: n=5 -> 2");
    check(plural_index(PluralRule::Slavic, 0) == 2,  "Slavic: n=0 -> 2");
}

// dilc review 2026-10-19 T-7: a catalog of a family beyond PluralRule's points
// plural_fn at dil_plural_rules.h. Czech says form 2 for 21, where the
// Slavic rule every 3-form catalog used to get said form 0.
DIL_TEST(I18nUnit, plural_function)
{
    static const char* const kForms[] = { "%n soubory", "%n souboru" };
    static const CatalogEntry kEntries[] = {
        { "", "%n file(s)", "%n soubor", kForms, 2 },
    };
    static const Catalog kCzech = { "cs", PluralRule::Function, kEntries, 1, &plural::czech };
    register_catalog(&kCzech);
    set_language("cs");
    check_str(tr("", "", "%n file(s)", 1), "1 soubor", "Czech: n=1 -> form 0");
    check_str(tr("", "", "%n file(s)", 3), "3 soubory", "Czech: n=3 -> form 1");
    check_str(tr("", "", "%n file(s)", 5), "5 souboru", "Czech: n=5 -> form 2");
    check_str(tr("", "", "%n file(s)", 21), "21 souboru", "Czech: n=21 -> form 2 (Slavic said 0)");
    set_language("");

    check(plural::polish(22) == 1 && plural::polish(12) == 2 && plural::polish(1) == 0, "Polish");
    check(plural::romanian(0) == 1 && plural::romanian(19) == 1 && plural::romanian(20) == 2 &&
          plural::romanian(101) == 1, "Romanian");
    check(plural::lithuanian(21) == 0 && plural::lithuanian(11) == 2 && plural::lithuanian(15) == 2 &&
          plural::lithuanian(22) == 1 &&
          plural::lithuanian(10) == 2, "Lithuanian");
    check(plural::latvian(0) == 2 && plural::latvian(21) == 0 && plural::latvian(11) == 1, "Latvian");
    check(plural::slovenian(101) == 0 && plural::slovenian(2) == 1 && plural::slovenian(4) == 2 &&
          plural::slovenian(5) == 3, "Slovenian");
    check(plural::arabic(0) == 0 && plural::arabic(2) == 2 && plural::arabic(103) == 3 &&
          plural::arabic(111) == 4 && plural::arabic(100) == 5, "Arabic");
}

DIL_TEST(I18nUnit, rtl)
{
    // is_rtl: the scripts v11 committed to, and a plain negative.
    check(is_rtl("ar"), "is_rtl: ar");
    check(is_rtl("ar-EG"), "is_rtl: ar-EG (region suffix)");
    check(is_rtl("he"), "is_rtl: he");
    check(is_rtl("fa"), "is_rtl: fa");
    check(is_rtl("ur"), "is_rtl: ur");
    check(!is_rtl("en"), "is_rtl: en is not RTL");
    check(!is_rtl("fr"), "is_rtl: fr is not RTL");
    check(!is_rtl(nullptr), "is_rtl: null is not RTL");
}

DIL_TEST(I18nUnit, format_number)
{
    // en (default) grouping/decimal vs a comma-decimal locale.
    check_str(format_number(1234567.0, 0), "1,234,567", "en: integer grouping");
    check_str(format_number(1234.5, 2), "1,234.50", "en: real with 2 decimals");
    check_str(format_number(-42.0, 0), "-42", "en: a negative number keeps its sign");
    check_str(format_number(999.0, 0), "999", "en: no separator under 1000");
    // Past what a 64-byte buffer held (2026-10-24): every digit, none cut off.
    {
        const std::string big = format_number(1e80, 0);
        size_t digits = 0;
        for (char ch : big)
            digits += ch >= '0' && ch <= '9';
        check(digits == 81 && big.compare(0, 4, "100,") == 0, "en: 1e80 keeps its 81 digits");
        check(format_number(0.5, 70).size() == 72, "en: 70 decimals are all written");
    }
    set_language("fr");
    check_str(format_number(1234567.0, 0), "1.234.567", "fr: dot-grouped integer");
    check_str(format_number(1234.5, 2), "1.234,50", "fr: comma-decimal real");
    set_language("");
}
