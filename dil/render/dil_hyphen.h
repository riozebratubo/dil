// DIL - hyphenation: where a word may be broken across two lines, by Liang's
// algorithm (the one TeX uses) over the TeX hyphenation patterns.
//
// Opt-in: `HYPHENATION en de` in dil_app() links the pattern tables of those
// languages (dil/render/hyph/, made from the hyph-utf8 patterns by
// tests/text-layout/gen_hyph.py) and defines DIL_TEXT_HYPHEN; an app that lists none
// has none of this, and a soft hyphen (U+00AD) is then drawn as the font draws it.
// With it, soft hyphens are honoured too -- invisible, and a break point that
// shows a hyphen where the line breaks -- in every Text; the patterns apply to a
// Text that says `hyphenation: true`.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dil {
namespace hyph {

// One language's patterns. `blob` holds each pattern as [byte length][UTF-8 key,
// '.' marking a word's edge][digits, one nibble each, one more than the key has
// characters]; `index` the offset of each in key order; `exceptions` the same for
// whole words with their break points.
struct Patterns
{
    const char*          lang;              // "en", "en-GB", "de"
    const unsigned char* blob;
    const uint32_t*      index;
    uint32_t             count;
    const unsigned char* exc_blob;          // [byte length][UTF-8 word][one nibble per gap: 1 = break]
    const uint32_t*      exc_index;
    uint32_t             exc_count;
    uint8_t              max_len;           // the longest key, in characters
    uint8_t              left_min, right_min;
};

// Called by a generated table before main().
void register_patterns(const Patterns* p);

// The patterns for a language tag ("de-CH" finds "de"; "en-GB" its own, else "en"),
// or null: none linked for it.
const Patterns* find(const char* lang);

// For the word `w` of n characters: allowed[i], i in 1..n-1, is nonzero where a
// hyphen may go before character i. `allowed` has n + 1 entries, all written.
void hyphenate(const Patterns& p, const char32_t* w, size_t n, uint8_t* allowed);

} // namespace hyph
} // namespace dil
