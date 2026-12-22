// Standalone unit test for dil/runtime/dil_i18n.cpp: no DIL, no dilc, just
// the catalog lookup, plural rule and version-bump logic in isolation.
#include "dil/runtime/dil_i18n.h"

#include <stdio.h>
#include <stdlib.h>

using namespace dil::i18n;

static int g_fail = 0;

static void check(bool cond, const char* what)
{
    if (!cond)
    {
        printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

static void check_str(const std::string& got, const char* want, const char* what)
{
    if (got != want)
    {
        printf("FAIL: %s -- got '%s', want '%s'\n", what, got.c_str(), want);
        ++g_fail;
    }
}

int main()
{
    // No catalog loaded: every tr() falls back to its source text.
    check_str(tr("", "", "Hello", -1), "Hello", "no catalog: singular falls back");
    check_str(tr("", "", "%n item(s)", 3), "3 item(s)", "no catalog: plural falls back, %n substituted");
    check_str(tr("", "", "%n item(s)", 1), "1 item(s)", "no catalog: n=1 still substitutes");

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

    // is_rtl: the scripts v11 committed to, and a plain negative.
    check(is_rtl("ar"), "is_rtl: ar");
    check(is_rtl("ar-EG"), "is_rtl: ar-EG (region suffix)");
    check(is_rtl("he"), "is_rtl: he");
    check(is_rtl("fa"), "is_rtl: fa");
    check(is_rtl("ur"), "is_rtl: ur");
    check(!is_rtl("en"), "is_rtl: en is not RTL");
    check(!is_rtl("fr"), "is_rtl: fr is not RTL");
    check(!is_rtl(nullptr), "is_rtl: null is not RTL");

    // format_number: en (default) grouping/decimal vs a comma-decimal locale.
    check_str(format_number(1234567.0, 0), "1,234,567", "en: integer grouping");
    check_str(format_number(1234.5, 2), "1,234.50", "en: real with 2 decimals");
    check_str(format_number(-42.0, 0), "-42", "en: a negative number keeps its sign");
    check_str(format_number(999.0, 0), "999", "en: no separator under 1000");
    set_language("fr");
    check_str(format_number(1234567.0, 0), "1.234.567", "fr: dot-grouped integer");
    check_str(format_number(1234.5, 2), "1.234,50", "fr: comma-decimal real");
    set_language("");

    if (g_fail)
    {
        printf("%d check(s) failed\n", g_fail);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
