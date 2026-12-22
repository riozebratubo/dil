// Following the system's language -- dil::i18n and dil::dyntr
// against a faked host answer (what dil/platform/dil_i18n_host.cpp would hand
// over from the platform).
//
//   .\tests\text-layout\i18n-system-dtest.ps1

#include "dil/runtime/dil_dyntr.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_locale.h"

#include "dil/test/dil_test.h"

#include <memory>
#include <string>

using namespace dil;

namespace {

const i18n::CatalogEntry kDe[] = { { "", "Hello", "Hallo", nullptr, 0 } };
const i18n::CatalogEntry kPt[] = { { "", "Hello", "Olá", nullptr, 0 } };
const i18n::Catalog      kCatDe = { "de", i18n::PluralRule::OneOther, kDe, 1 };
const i18n::Catalog      kCatPt = { "pt_BR", i18n::PluralRule::OneOther, kPt, 1 };

void catalogs()
{
    i18n::register_catalog(&kCatDe);
    i18n::register_catalog(&kCatPt);
}

std::string hello() { return i18n::tr("", "", "Hello", -1); }

} // namespace

DIL_TEST(i18n_system, best_match_rules)
{
    const std::vector<std::string> avail = { "de", "pt_BR", "fr-CA" };
    DIL_COMPARE(i18n::best_language({ "pt-BR" }, avail), std::string("pt_BR"));
    DIL_COMPARE(i18n::best_language({ "de-CH" }, avail), std::string("de"));          // shorter tag
    DIL_COMPARE(i18n::best_language({ "pt-PT" }, avail), std::string("pt_BR"));       // same language
    DIL_COMPARE(i18n::best_language({ "fr" }, avail), std::string("fr-CA"));
    DIL_COMPARE(i18n::best_language({ "ja", "de-AT" }, avail), std::string("de"));    // down the list
    DIL_COMPARE(i18n::best_language({ "ja" }, avail), std::string(""));
    DIL_COMPARE(i18n::best_language({ "pt_BR.UTF-8@x" }, avail), std::string("pt_BR"));
}

DIL_TEST(i18n_system, follows_then_the_app_chooses)
{
    catalogs();
    i18n::set_follow_system(true);

    i18n::system_languages_changed({ "pt-PT", "en-US" });
    DIL_COMPARE(std::string(i18n::current_language()), std::string("pt_BR"));
    DIL_COMPARE(hello(), std::string("Olá"));

    // English first: the source text, though "de" and "pt" are shipped.
    const uint32_t v = i18n::version();
    i18n::system_languages_changed({ "en-GB", "de" });
    DIL_COMPARE(std::string(i18n::current_language()), std::string(""));
    DIL_COMPARE(hello(), std::string("Hello"));
    DIL_VERIFY(i18n::version() != v);   // every translated binding recomputes

    i18n::system_languages_changed({ "ja", "de-CH" });
    DIL_COMPARE(hello(), std::string("Hallo"));

    // The app chose: a later change is not followed.
    i18n::set_language("pt_BR");
    DIL_VERIFY(!i18n::follows_system());
    i18n::system_languages_changed({ "de" });
    DIL_COMPARE(hello(), std::string("Olá"));

    // ...until it asks to follow again.
    i18n::set_follow_system(true);
    DIL_COMPARE(hello(), std::string("Hallo"));
}

DIL_TEST(i18n_system, the_source_language_is_settable)
{
    catalogs();
    i18n::set_follow_system(true);
    i18n::set_source_language("de");   // an app written in German
    i18n::system_languages_changed({ "de-DE", "pt-BR" });
    // "de" has a catalog too here, so it is the catalog that is used.
    DIL_COMPARE(hello(), std::string("Hallo"));
    i18n::set_source_language("en");
}

DIL_TEST(i18n_system, dyntr_follows_too)
{
    i18n::set_follow_system(true);
    i18n::system_languages_changed({ "pt-BR", "en" });
    dyntr::Translator t;
    t.registerLanguages({ "pt_br" }, { { "Save", "Salvar" } });
    t.registerLanguages({ "fr" }, { { "Save", "Enregistrer" } });
    // Registered after the list arrived: picked at registration.
    DIL_COMPARE(t.t("Save"), std::string("Salvar"));

    i18n::system_languages_changed({ "fr-FR" });
    DIL_COMPARE(t.t("Save"), std::string("Enregistrer"));

    // English, which the app wrote its keys in and registered no table for.
    i18n::system_languages_changed({ "en-US", "fr" });
    DIL_COMPARE(t.t("Save"), std::string("Save"));

    // The app's own setting wins from then on.
    t.setActiveLanguage("pt_br");
    i18n::system_languages_changed({ "fr" });
    DIL_COMPARE(t.t("Save"), std::string("Salvar"));
    DIL_VERIFY(!t.followsSystem());
}

// A Translator whose languageChanged handler destroys the last one made: the
// system's change still reaches the one between, and the gone one not at all.
// The listener walked the live list with a range-for, so after the erase its
// stale end reached into the slot the destroyed one had left and called it --
// freed memory, which an ASan build of this test reports (review 2026-11-03e).
DIL_TEST(i18n_system, dyntr_handler_destroying_a_translator)
{
    i18n::set_follow_system(true);
    i18n::system_languages_changed({ "pt-BR" });
    auto first  = std::make_unique<dyntr::Translator>();
    auto middle = std::make_unique<dyntr::Translator>();
    auto last   = std::make_unique<dyntr::Translator>();
    int  middle_told = 0;
    for (dyntr::Translator* t : { first.get(), middle.get(), last.get() })
    {
        t->registerLanguages({ "pt_br" }, { { "Save", "Salvar" } });
        t->registerLanguages({ "fr" }, { { "Save", "Enregistrer" } });
    }
    first->setLanguageChangedHook([&] { last.reset(); });
    middle->setLanguageChangedHook([&] { ++middle_told; });

    i18n::system_languages_changed({ "fr-FR" });
    DIL_VERIFY(!last);
    DIL_COMPARE(middle_told, 1);
    DIL_COMPARE(middle->t("Save"), std::string("Enregistrer"));
}

DIL_TEST(i18n_system, nothing_shipped_nothing_changes)
{
    // A fresh process would have no catalogs; here they are registered, so this
    // checks the other half: a list nothing matches leaves the language alone.
    catalogs();
    i18n::set_follow_system(true);
    i18n::system_languages_changed({ "de" });
    i18n::system_languages_changed({ "ja", "ko" });
    DIL_COMPARE(hello(), std::string("Hallo"));
}

