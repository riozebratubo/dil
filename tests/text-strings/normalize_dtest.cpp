// NFC/NFD against Unicode 16.0's NormalizationTest.txt (every
// line, every invariant that involves the canonical forms), and the language case
// mappings (Turkish i, Lithuanian dot).
//
//   .\tests\text-strings\normalize-dtest.ps1

#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_normalize.h"
#include "dil/runtime/dil_unicode.h"

#include "dil/test/dil_test.h"

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace dil;

namespace {

std::string from_hex(const std::string& field)
{
    std::istringstream in(field);
    std::string out, h;
    while (in >> h)
        uni::encode((uint32_t)std::stoul(h, nullptr, 16), out);
    return out;
}

} // namespace

DIL_TEST(normalize, unicode_conformance)
{
    std::ifstream f("tests/text-strings/ucd/NormalizationTest.txt");
    DIL_VERIFY2((bool)f, "no NormalizationTest.txt in tests/text-strings/ucd");
    std::string line;
    int lines = 0, bad = 0;
    std::string first;
    while (std::getline(f, line))
    {
        if (line.empty() || line[0] == '#' || line[0] == '@')
            continue;
        std::vector<std::string> c;
        size_t at = 0;
        for (int k = 0; k < 5; ++k)
        {
            const size_t semi = line.find(';', at);
            c.push_back(from_hex(line.substr(at, semi - at)));
            at = semi + 1;
        }
        ++lines;
        auto nfc = [](const std::string& s) { return uni::normalize(s, uni::Form::NFC); };
        auto nfd = [](const std::string& s) { return uni::normalize(s, uni::Form::NFD); };
        const bool ok = c[1] == nfc(c[0]) && c[1] == nfc(c[1]) && c[1] == nfc(c[2]) && c[3] == nfc(c[3]) &&
                        c[3] == nfc(c[4]) && c[2] == nfd(c[0]) && c[2] == nfd(c[1]) && c[2] == nfd(c[2]) &&
                        c[4] == nfd(c[3]) && c[4] == nfd(c[4]);
        if (!ok && ++bad <= 5)
            first += "\n      " + line.substr(0, line.find('#'));
    }
    dil::test::detail::note(std::to_string(lines - bad) + " of " + std::to_string(lines) + " lines" + first, DIL_TEST_LOC_);
    DIL_COMPARE(bad, 0);
}

DIL_TEST(normalize, everyday)
{
    DIL_COMPARE(uni::normalize("e\xCC\x81"), std::string("\xC3\xA9"));                     // e + acute -> é
    DIL_COMPARE(uni::normalize("\xC3\xA9", uni::Form::NFD), std::string("e\xCC\x81"));
    DIL_COMPARE(uni::normalize("\xEA\xB0\x80", uni::Form::NFD), std::string("\xE1\x84\x80\xE1\x85\xA1"));   // 가
    DIL_COMPARE(uni::normalize("\xE1\x84\x80\xE1\x85\xA1"), std::string("\xEA\xB0\x80"));
    DIL_COMPARE(uni::normalize("plain ascii"), std::string("plain ascii"));
    uni::Form f;
    DIL_VERIFY(uni::parse_form("NFD", f) && f == uni::Form::NFD);
    DIL_VERIFY(!uni::parse_form("NFKC", f));
}

// Text that is already normal comes back as it is, without the whole
// algorithm; these look normal character by character and are not, so each has
// to be noticed and rewritten.
DIL_TEST(normalize, lookalikes_of_normal_text)
{
    // Text already in NFC, accents and all.
    const std::string pt = "Ac\xCC\xA7\xC3\xA3o"; // "Aç" written decomposed, then "ão"
    DIL_COMPARE(uni::normalize("A\xC3\xA7\xC3\xA3o, cora\xC3\xA7\xC3\xA3o"), std::string("A\xC3\xA7\xC3\xA3o, cora\xC3\xA7\xC3\xA3o"));
    DIL_COMPARE(uni::normalize(pt), std::string("A\xC3\xA7\xC3\xA3o"));
    // A singleton: U+212B ANGSTROM SIGN is U+00C5 in NFC.
    DIL_COMPARE(uni::normalize("\xE2\x84\xAB"), std::string("\xC3\x85"));
    // A mark after a composite: é + dot below is ẹ + acute (the marks reorder).
    DIL_COMPARE(uni::normalize("\xC3\xA9\xCC\xA3"), std::string("\xE1\xBA\xB9\xCC\x81"));
    // A syllable and a trailing jamo: 가 + ᆨ is 각.
    DIL_COMPARE(uni::normalize("\xEA\xB0\x80\xE1\x86\xA8"), std::string("\xEA\xB0\x81"));
    // Two starters that compose: Tamil o, written as its two halves.
    DIL_COMPARE(uni::normalize("\xE0\xAF\x86\xE0\xAE\xBE"), std::string("\xE0\xAF\x8A"));
    // Two composites, where the second's first half joins the first again:
    // U+16D69 U+16D68 is U+16D6A U+16D67 (Kirat Rai, Unicode 16).
    DIL_COMPARE(uni::normalize("\xF0\x96\xB5\xA9\xF0\x96\xB5\xA8"), std::string("\xF0\x96\xB5\xAA\xF0\x96\xB5\xA7"));
    // Marks out of canonical order: acute (230) before dot below (220).
    DIL_COMPARE(uni::normalize("a\xCC\x81\xCC\xA3", uni::Form::NFD), std::string("a\xCC\xA3\xCC\x81"));
    // An overlong encoding is not passed through as it is -- nor read as the
    // 'A' it spells: a U+FFFD for each of its bytes (uni::decode).
    DIL_COMPARE(uni::normalize("\xC3\xA9\xE0\x81\x81"),
                std::string("\xC3\xA9\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD"));
}

DIL_TEST(locale_case, turkish_i_round_trip)
{
    DIL_COMPARE(uni::upper_locale("istanbul", "tr"), std::string("\xC4\xB0STANBUL"));      // İSTANBUL
    DIL_COMPARE(uni::lower_locale("\xC4\xB0STANBUL", "tr"), std::string("istanbul"));
    DIL_COMPARE(uni::lower_locale("ISPARTA", "tr"), std::string("\xC4\xB1sparta"));        // ısparta
    DIL_COMPARE(uni::upper_locale("\xC4\xB1sparta", "tr"), std::string("ISPARTA"));
    // I + combining dot above lowers to a plain i.
    DIL_COMPARE(uni::lower_locale("I\xCC\x87", "tr"), std::string("i"));
    // The same text without the language: Unicode's own mapping.
    DIL_COMPARE(uni::upper_locale("istanbul", "en"), std::string("ISTANBUL"));
    DIL_COMPARE(uni::lower_locale("\xC4\xB0", "en"), std::string("i\xCC\x87"));
    // Azeri shares the rule.
    DIL_COMPARE(uni::upper_locale("i", "az"), std::string("\xC4\xB0"));
    // The active language when none is given.
    i18n::set_language("tr");
    DIL_COMPARE(uni::upper_locale("i"), std::string("\xC4\xB0"));
    i18n::set_language("");
    // Greek final sigma survives in a Turkish string.
    DIL_COMPARE(uni::lower_locale("\xCE\x9F\xCE\x94\xCE\x9F\xCE\xA3", "tr"), std::string("\xCE\xBF\xCE\xB4\xCE\xBF\xCF\x82"));
}

// uni::decode, under every case mapping, regex and string builtin: what UTF-8
// cannot hold is one U+FFFD a byte, as a bad lead byte already was. Overlong
// forms, surrogates and code points past U+10FFFF used to come back as
// themselves (E0 80 AF as '/').
DIL_TEST(unicode, decode_refuses_what_utf8_cannot_hold)
{
    auto cps = [](const std::string& s) {
        std::vector<uint32_t> v;
        for (size_t i = 0; i < s.size();)
            v.push_back(uni::decode(s, i));
        return v;
    };
    const uint32_t R = 0xFFFD;
    DIL_COMPARE(cps("\xE0\x80\xAF"), (std::vector<uint32_t>{ R, R, R }));          // overlong '/'
    DIL_COMPARE(cps("\xF0\x80\x80\xAF"), (std::vector<uint32_t>{ R, R, R, R }));   // overlong '/', 4 bytes
    DIL_COMPARE(cps("\xED\xA0\x80"), (std::vector<uint32_t>{ R, R, R }));          // U+D800
    DIL_COMPARE(cps("\xF4\x90\x80\x80"), (std::vector<uint32_t>{ R, R, R, R }));   // U+110000
    DIL_COMPARE(cps("\xF5\x80\x80\x80"), (std::vector<uint32_t>{ R, R, R, R }));   // no lead past F4
    // The ends of what is allowed still read.
    DIL_COMPARE(cps("\xE0\xA0\x80"), (std::vector<uint32_t>{ 0x800 }));
    DIL_COMPARE(cps("\xED\x9F\xBF\xEE\x80\x80"), (std::vector<uint32_t>{ 0xD7FF, 0xE000 }));
    DIL_COMPARE(cps("\xF0\x90\x80\x80\xF4\x8F\xBF\xBF"), (std::vector<uint32_t>{ 0x10000, 0x10FFFF }));
    DIL_COMPARE(uni::upper("a\xE0\x80\xAF" "b"), std::string("A\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD" "B"));
}

DIL_TEST(locale_case, lithuanian_dot)
{
    // Ì lowers with the dot kept: i + dot + grave.
    DIL_COMPARE(uni::lower_locale("\xC3\x8C", "lt"), std::string("i\xCC\x87\xCC\x80"));
    // I + acute: the dot added between.
    DIL_COMPARE(uni::lower_locale("I\xCC\x81", "lt"), std::string("i\xCC\x87\xCC\x81"));
    // Upper-casing drops it again.
    DIL_COMPARE(uni::upper_locale("i\xCC\x87\xCC\x80", "lt"), std::string("I\xCC\x80"));
    DIL_COMPARE(uni::lower_locale("LABAS", "lt"), std::string("labas"));
}
