// Unicode normalization, NFC and NFD, and the case mappings
// that depend on the language (Turkish, Azeri, Lithuanian).
//
//     "é".normalize()            // .dil: "é" (NFC)
//     "é".normalize("NFD")             // "é"
//     "istanbul".toLocaleUpperCase()   // "İSTANBUL" when the language is Turkish
//
// NFKC and NFKD (the compatibility forms) are not here: the user's pick, for
// the table size. Tables: dil_normalize_tables.h (tests/text-strings/
// gen_normalize.py, Unicode 16.0), about 21 KB, in this file's translation
// unit only -- an app that never normalizes links none of it.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

namespace dil {
namespace uni {

enum class Form : uint8_t { NFC, NFD };

std::string normalize(const std::string& s, Form f = Form::NFC);

// "NFC" and "NFD", what String.normalize() takes; false (and `f` untouched)
// for anything else.
bool parse_form(const std::string& name, Form& f);

// In place, on code points: what collation uses.
void nfd(std::vector<uint32_t>& cps);

// The canonical combining class: 0 for a starter.
uint8_t combining_class(uint32_t c);

// toLocaleUpperCase / toLocaleLowerCase: Unicode's full mappings
// (dil_unicode.h's upper()/lower()) with SpecialCasing.txt's language rules
// for `lang` -- "tr" and "az" (dotted and dotless i), "lt" (the dot kept over
// i and j under an accent). Any other language is the plain mapping. `lang` ""
// means the active one (dil::i18n::current_language()).
std::string upper_locale(const std::string& s, const std::string& lang = "");
std::string lower_locale(const std::string& s, const std::string& lang = "");

} // namespace uni
} // namespace dil
