// The text selection bar's words in the active language. A long
// press on the field selects a word and shows the bar; its picture under Turkish
// and under English is written to build/dil-selbar/ for a person to look at, and
// the two have to differ where the words are.

#include "selbar.dil.h"

#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_framework_strings.h"
#include "dil/runtime/dil_i18n.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <filesystem>
#include <fstream>

using dil::test::Screen;

namespace {

void save(const dil::test::Bitmap& b, const std::string& name)
{
    std::filesystem::create_directories("build/dil-selbar");
    const std::vector<uint8_t> png = dil::encode_png(b.rgba.data(), b.w, b.h);
    std::ofstream("build/dil-selbar/" + name, std::ios::binary).write((const char*)png.data(), (std::streamsize)png.size());
}

dil::test::Bitmap bar_in(const char* lang)
{
    dil::i18n::set_language(lang);
    Screen<ui::SelBar> s;
    s.frames(2);
    s.long_press("#field");
    s.frames(3);
    return s.grab();
}

} // namespace

DIL_TEST(SelBar, words_in_the_language)
{
    dil::i18n::set_language("tr");
    COMPARE(dil::framework_string(dil::FrameworkString::Cut), std::string("Kes"));
    COMPARE(dil::framework_string(dil::FrameworkString::SelectAll), std::string("Tümünü seç"));
    dil::i18n::set_language("pt-BR");
    COMPARE(dil::framework_string(dil::FrameworkString::Paste), std::string("Colar"));
    dil::i18n::set_language("zh-TW");
    COMPARE(dil::framework_string(dil::FrameworkString::Copy), std::string("複製"));
    dil::i18n::set_language("xx");
    COMPARE(dil::framework_string(dil::FrameworkString::Cut), std::string("Cut"));
    dil::i18n::set_language("");
}

DIL_TEST(SelBar, the_app_catalog_wins)
{
    static const dil::i18n::CatalogEntry kEntries[] = { { "DIL", "Cut", "Kesip al", nullptr, 0 } };
    static const dil::i18n::Catalog      kCat = { "tr", dil::i18n::PluralRule::OneOther, kEntries, 1 };
    dil::i18n::register_catalog(&kCat);
    dil::i18n::set_language("tr");
    COMPARE(dil::framework_string(dil::FrameworkString::Cut), std::string("Kesip al"));
    COMPARE(dil::framework_string(dil::FrameworkString::Copy), std::string("Kopyala"));
    dil::i18n::set_language("");
}

DIL_TEST(SelBar, the_bar_as_a_picture)
{
    const dil::test::Bitmap tr = bar_in("tr");
    const dil::test::Bitmap en = bar_in("");
    if (!tr.ok() || !en.ok())
        SKIP("no offscreen GL here to grab with");
    save(tr, "selbar_tr.png");
    save(en, "selbar_en.png");
    VERIFY(tr.w == en.w && tr.h == en.h);
    VERIFY2(tr.rgba != en.rgba, "the bar looks the same in Turkish and English");
}
