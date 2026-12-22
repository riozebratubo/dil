// The i18n finishers from a screen -- i18n_finishers.dil driven
// headless through dil::test::Screen, with Swedish and Turkish tailorings linked
// as `LOCALES sv tr` links them.
//
//   .\tests\text-layout\i18n-finishers-dtest.ps1

#include "i18n_finishers.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_i18n.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

DIL_TEST(I18nFinishers, a_model_sorted_by_the_language)
{
    dil::i18n::set_language("sv");
    Screen<ui::I18nFinishers> s;
    s.frames(2);
    COMPARE(s->fn_order(), std::string("apa zebra ål ära öl "));

    // German puts å, ä and ö with their base letters: the rows sort again.
    dil::i18n::set_language("de");
    s.frames(2);
    COMPARE(s->fn_order(), std::string("ål apa ära öl zebra "));   // å is a: "al" < "apa"

    // Without sortLocaleAware: code points ("z" < "ä" < "å").
    s->set_aware(false);
    s.frames(2);
    COMPARE(s->fn_order(), std::string("apa zebra ära ål öl "));
    dil::i18n::set_language("");
}

DIL_TEST(I18nFinishers, localeCompare_from_a_dil)
{
    Screen<ui::I18nFinishers> s;
    s.frames(1);
    dil::i18n::set_language("sv");
    VERIFY(s->fn_cmp("ä", "z") > 0);              // Swedish: ä after z
    VERIFY(s->fn_cmpIn("ä", "z", "de") < 0);      // German: ä with a
    VERIFY(s->fn_cmp("a", "B") < 0);              // not code points ("B" < "a")
    VERIFY(s->fn_cmpNumeric("item 2", "item 10") < 0);
    VERIFY(s->fn_cmp("item 2", "item 10") > 0);
    dil::i18n::set_language("");
}

DIL_TEST(I18nFinishers, normalize_and_language_case)
{
    Screen<ui::I18nFinishers> s;
    s.frames(1);
    COMPARE(s->fn_nfd("é"), std::string("e\xCC\x81"));
    COMPARE(s->fn_nfc("e\xCC\x81"), std::string("é"));
    COMPARE(s->fn_up("istanbul"), std::string("ISTANBUL"));
    COMPARE(s->fn_upIn("istanbul", "tr"), std::string("İSTANBUL"));
    dil::i18n::set_language("tr");
    COMPARE(s->fn_up("istanbul"), std::string("İSTANBUL"));
    COMPARE(s->fn_low("ISTANBUL"), std::string("ıstanbul"));
    dil::i18n::set_language("");
}
