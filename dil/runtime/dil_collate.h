// DIL collation: comparing strings the way a language sorts them.
//
// The Unicode Collation Algorithm over CLDR's root order -- generated into
// dil_collate_root.cpp by tests/text-layout/gen_collate.py, trimmed to Latin,
// Greek, Cyrillic, Hebrew, Arabic, Devanagari and the common symbols, every
// other character sorting after them by code point -- plus, per language, the
// CLDR tailoring of a locale the app lists in LOCALES (dil_coll_<tag>.cpp):
// Swedish puts å ä ö after z, Spanish ñ after n, Czech ch after h.
//
//     "é".localeCompare("f")              // .dil: -1, by the active language
//     dil::collate::compare(a, b)         // C++, the same
//     dil::collate::Collator sv("sv");    // a fixed language, kept for many compares
//     std::sort(v.begin(), v.end(), sv.less());
//
// Defaults are ICU's and JavaScript's Intl.Collator's: tertiary strength
// (base letters, then accents, then case), numeric off ("10" < "2"); Options
// change both. Ties at the chosen strength compare equal (0).
#pragma once

#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

namespace dil {
namespace collate {

enum class Strength : uint8_t
{
    Primary   = 1,   // base letters: a = A = á
    Secondary = 2,   // and accents: a = A < á
    Tertiary  = 3,   // and case: a < A < á (the default)
    Identical = 4    // and then code points: nothing distinct compares equal
};

struct Options
{
    Strength strength = Strength::Tertiary;
    bool     numeric  = false;   // digit runs compare by value: "2" < "10"
};

// "base", "accent", "variant" (JS's sensitivity names) and "numeric", in any
// order, separated by spaces or commas: what localeCompare's third argument
// takes in a .dil. Unknown words are ignored.
Options parse_options(std::string_view words);

// -1, 0 or 1, by the active language (dil::i18n::current_language()), or by
// `locale` when it is given and not empty.
int compare(std::string_view a, std::string_view b, const Options& o = Options(), const char* locale = nullptr);

struct Tailoring;

// One language's order, looked up once.
class Collator
{
public:
    explicit Collator(const char* locale = nullptr, Options o = Options());
    int compare(std::string_view a, std::string_view b) const;
    // For std::sort and its kin.
    struct Less
    {
        const Collator* c;
        bool operator()(std::string_view a, std::string_view b) const { return c->compare(a, b) < 0; }
    };
    Less less() const { return Less{ this }; }

private:
    const Tailoring* t_;
    Options          o_;
};

//-----------------------------------------------------------------------------
// The generated tables' shapes
//-----------------------------------------------------------------------------

// A collation element as compared: the root's weights scaled up (primary * 256,
// secondary * 16, tertiary * 8) so a tailoring fits between them.
struct Ce
{
    uint32_t p;
    uint16_t s;
    uint8_t  t;
    uint8_t  upper;   // the case bit [caseFirst upper] sorts by, above the tertiary
};

// A contraction of the root: up to four code points weighed as one.
struct Contraction
{
    uint32_t cps[4];
    uint8_t  len;
    uint16_t ce;      // index into the root's kCes
    uint8_t  count;
};

// A string a tailoring weighs itself (one character or a contraction like "ch").
struct TailoredEntry
{
    uint32_t cps[4];
    uint8_t  len;
    uint16_t ce;      // index into the tailoring's ces
    uint8_t  count;
};

// [reorder Cyrl]: a script's block of primaries moved, so its letters sort
// before the others (Russian puts Cyrillic first, Greek Greek, ...).
struct Reorder
{
    uint32_t lo, hi;    // scaled primaries, inclusive
    int32_t  delta;
};

struct Tailoring
{
    const char*          tag;
    const TailoredEntry* entries;   // by first code point, longest first
    int                  count;
    const Ce*            ces;
    bool                 upper_first;   // [caseFirst upper] (Danish)
    const Reorder*       reorder;
    int                  reorder_count;
};

// Called by a generated dil_coll_<tag>.cpp before main(). A tailoring is
// compared on decomposed text, as ICU compares it -- "n" + tilde is the "ñ" a
// rule names, "d" + "z" + caron reaches Hungarian's "dz" -- so it hands over
// the decomposition (dil::uni::nfd) itself: an app with no tailoring links no
// normalization tables.
void register_tailoring(const Tailoring* t, void (*nfd)(std::vector<uint32_t>&));

// The tailoring for a language tag ("sv-SE" finds "sv"), or null: the root.
const Tailoring* find_tailoring(const char* tag);

} // namespace collate
} // namespace dil
