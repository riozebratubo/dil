// Verifies a dilc --compile-catalog output actually registers and works: the
// generated fr.catalog.cpp (from tests/runtime-platform/fr.po, via
// tests/runtime-platform/gen/fr.catalog.cpp) is linked in as a second translation
// unit, exactly as an app would link every language it ships.
#include "dil/runtime/dil_i18n.h"

#include <stdio.h>

using namespace dil::i18n;

static int g_fail = 0;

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
    // Before set_language(): the catalog is registered (static init already
    // ran) but not active, so every lookup still falls back to source.
    check_str(tr("", "", "Hello", -1), "Hello", "fr registered but not active: falls back");

    set_language("fr");
    check_str(tr("", "", "Hello", -1), "Bonjour", "singular, no context");
    check_str(tr("MainScreen", "", "Open", -1), "Ouvrir", "singular, with context");
    check_str(tr("MainScreen", "", "Close", -1), "Fermer", "a second context entry");
    check_str(tr("", "", "%n item(s)", 0), "0 objet", "plural form 0 (French n<=1) at n=0");
    check_str(tr("", "", "%n item(s)", 1), "1 objet", "plural form 0 at n=1");
    check_str(tr("", "", "%n item(s)", 2), "2 objets", "plural form 1 at n=2");
    check_str(tr("MainScreen", "", "%n file(s)", 5), "5 fichiers", "context-qualified plural");
    check_str(tr("", "", "Goodbye", -1), "Goodbye", "untranslated entry (was in .pot, not in .po) falls back");

    if (g_fail)
    {
        printf("%d check(s) failed\n", g_fail);
        return 1;
    }
    printf("all checks passed\n");
    return 0;
}
