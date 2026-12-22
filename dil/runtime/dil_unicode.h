// Unicode for DIL's string functions: full case mapping, case folding and
// grapheme clusters.
//
// Its tables (dil_unicode_tables.h, about 12 KB, Unicode 16.0) are in this
// translation unit only, so an app whose .dil never upper-cases a string, folds
// one or counts its characters links none of it. dil_case.h is the small,
// inline, Latin-Greek-Cyrillic mapping a Text's font.capitalization uses; this
// is the whole of Unicode, for toUpperCase(), toLowerCase(), characterCount and
// the comparisons and regular expressions that ignore case.

#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>

namespace dil {
namespace uni {

// Decodes the code point at s[i] and moves i past it. A malformed byte is taken
// as U+FFFD and skipped alone, so a walk never stalls.
uint32_t decode(const std::string& s, size_t& i);
void     encode(uint32_t c, std::string& out);

// Unicode's full case mapping, not locale-sensitive: "Straße" upper-cases to
// "STRASSE", and a capital sigma lower-cases to the final form at the end of a
// word.
std::string upper(const std::string& s);
std::string lower(const std::string& s);

// Unicode's simple case folding (CaseFolding.txt's C and S lines): the one code
// point a comparison that ignores case compares.
uint32_t fold(uint32_t c);
std::string fold(const std::string& s);

// The one-to-one part of the mappings: a character whose full mapping is
// several (U+00DF) maps to itself here.
uint32_t simple_upper(uint32_t c);
uint32_t simple_lower(uint32_t c);

// Whether the full upper-case mapping of `c` is several code points (U+00DF
// "SS", U+FB00 "FF"): what JavaScript's Canonicalize asks of a character in a
// regexp with the i flag and no u.
bool upper_expands(uint32_t c);

// Whether a code point has another case: what "cased" means to the regex
// engine's word-boundary-free checks and to the final-sigma rule.
bool cased(uint32_t c);

// Grapheme clusters, by UAX #29's extended rules (emoji sequences, regional
// indicator pairs, Hangul syllables, Indic conjuncts included): what a reader
// counts as one character. "👨‍👩‍👧‍👦" is one; "🇦🇿🇿🇦" is two.
int grapheme_count(const std::string& s);

// The byte offset where the grapheme starting at byte `i` ends.
size_t grapheme_end(const std::string& s, size_t i);

// The same over code points: where the grapheme starting at `i` of the `n` in
// `s` ends, and where the one holding s[i - 1] starts (0 for i == 0).
size_t grapheme_end(const char32_t* s, size_t n, size_t i);
size_t grapheme_start_before(const char32_t* s, size_t n, size_t i);

} // namespace uni
} // namespace dil
