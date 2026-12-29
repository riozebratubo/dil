// dil::search -- how well a typed needle matches a name.
//
// The engine under a "type to find" box: a list of names (files, apps,
// commands, settings) and what the user has typed so far, scored so the best
// match comes first. One header, templates only, no state: an app that never
// includes it carries none of it.
//
//     dil::search::Options opt = dil::search::Options::files();
//     int s = dil::search::score(name, needle, n, /*partial*/ true, opt, &hits);
//
// What it looks for, best first:
//
//   1. the needle held as written -- the whole name, then its start, then a
//      word's start, then anywhere; earlier and in a shorter name is better;
//   2. the needle's words each held somewhere, in any order ("studio visual"),
//      when Options::words_any_order;
//   3. the needle's letters in order (`partial`: "vsc" in "Visual Studio
//      Code"), letters side by side and at word starts counting most.
//
// A needle with * or ? is a pattern over the whole name when
// Options::wildcards. score() is 0 for no match and higher for better; only
// scores of the same Options are compared. find() answers the cheaper
// question -- does it match at all, and where.
//
// The engine does not fold text. Case, accents and width are the caller's:
// every system has its own idea of them, and an app usually has its names
// folded already. A name is handed over as anything with these members (a
// struct of the app's own, or Folded below):
//
//     int      size() const;            // how many units
//     Unit     at(int i) const;         // unit i, folded as the needle is
//     bool     word_start(int i) const; // a word starts at unit i
//     int      stem() const;            // where the extension's dot is, size() for none
//                                       //   (asked only with Options::stem)
//     uint64_t letters() const;         // letter_mask() of the folded name
//                                       //   (asked only with Options::letter_mask)
//
// and the needle as a pointer to units folded the same way. `Unit` is any
// integer type: char, wchar_t, char16_t, char32_t. at() and word_start() are
// called in the inner loops: keep them inline.
//
// Every rule and every weight is in Options, so apps whose lists want
// different things -- file names with extensions and patterns, a launcher's
// app names with words in any order -- share the code and keep their order.
// Two sets are given: Options::files() and Options::launcher().
#pragma once

#include <stdint.h>

#include <algorithm>
#include <climits>
#include <string>
#include <vector>

namespace dil {
namespace search {

struct Options
{
    //-- which rules ---------------------------------------------------------

    // * (any run of units, none too) and ? (one unit) in the needle make it a
    // pattern over the whole name, as "*.mp3": a full match or none.
    bool wildcards = false;
    // A needle with spaces whose words are each held somewhere in the name,
    // in any order, matches (under the needle held as one piece, over its
    // letters merely in order).
    bool words_any_order = false;
    // A needle of one unit counts only at the name's start or a word's: held
    // anywhere, "a" matches nearly every name.
    bool one_letter_at_word = false;
    // Names end in an extension: the needle being the whole name but its
    // extension counts as the whole name, and ending at the dot as ending at
    // a word's end. Name::stem() says where the dot is.
    bool stem = false;
    // Name::letters() is given: a needle with a letter the name has not got
    // is refused before the letters-in-order pass.
    bool letter_mask = false;
    // What an empty needle scores.
    int empty_score = 0;

    //-- held as written -----------------------------------------------------

    int held       = 10000;   // the needle is in the name, as written
    int at_start   = 1500;    // ...at its start
    int whole      = 3000;    // ...and is all of it (on top of at_start)
    int at_word    = 900;     // ...or at a word's start
    int ends_word  = 200;     // ...and ends where a word (or the name) does
    int place_cost = 3;       // less for each unit before it,
    int place_most = 200;     //   up to this many units
    int rest_most  = 300;     // less for each unit of the name beside it, up to this many

    // A pattern: this, less the name's length (up to pattern_len_most), so
    // the shorter name comes first.
    int pattern          = 1000;
    int pattern_len_most = 500;

    // Words in any order: words_base, and up to words_span more by its
    // weakest word's own score -- (weakest - words_floor) / words_step.
    // Keep the range under what held-as-written can score.
    int words_base  = 9000;
    int words_floor = 9100;
    int words_step  = 50;
    int words_span  = 99;

    //-- letters in order ----------------------------------------------------

    int letter         = 10;   // each letter found
    int letter_at_word = 15;   // ...at a word's start
    int letter_beside  = 20;   // ...right after the one before it
    int letter_first   = 10;   // ...being the name's first unit
    int gap_cost       = 1;    // less for each unit skipped between two letters
    int lead_cost      = 1;    // less for each unit before the first letter,
    int lead_most      = 30;   //   up to this many
    // A needle of up to this many units must begin at a word's start ("np"
    // scattered through "Snipping Tool" no more). 0: none must.
    int strict_len = 0;
    // The score is then: the letters' sum + order_add, less a quarter-point
    // (1 / order_rest_div) for each unit of the name beside the needle, up to
    // order_rest_most units (0: none) -- and, with order_bounded, kept within
    // order_least .. order_most, so that it stays positive and under every
    // held-as-written score however long the needle.
    int  order_add       = 0;
    int  order_rest_most = 100;
    int  order_rest_div  = 4;
    bool order_bounded   = false;
    int  order_least     = 1;
    int  order_most      = 8999;
    // Over a name longer than this the first way the letters are found is
    // taken, not the best one (the best costs needle x name). 0: always the
    // best.
    int first_way_past = 512;

    // File names: extensions, patterns, the best of every placing.
    static Options files()
    {
        Options o;
        o.wildcards = true;
        o.stem      = true;
        return o;
    }

    // A launcher's names (apps, commands): words in any order, a lone letter
    // only at a word's start, short needles begun at one, and
    // letters-in-order always under a needle held as written.
    static Options launcher()
    {
        Options o;
        o.words_any_order    = true;
        o.one_letter_at_word = true;
        o.letter_mask        = true;
        o.empty_score        = 1;
        o.at_start           = 2000;
        o.whole              = 2000;
        o.at_word            = 1000;
        o.ends_word          = 0;
        o.letter_first       = 0;
        o.gap_cost           = 2;
        o.lead_most          = 20;
        o.strict_len         = 2;
        o.order_add          = 200;
        o.order_rest_most    = 0;
        o.order_bounded      = true;
        o.first_way_past     = 0;
        return o;
    }
};

// The units a text has, roughly: a bit for each (several share one past a-z
// and 0-9). A needle whose mask has a bit the name's lacks cannot be in it,
// even letter by letter. Of folded text (lower case, for the a-z bits to be
// of use).
template <class Unit>
inline uint64_t letter_mask(const Unit* s, size_t n)
{
    uint64_t m = 0;
    for (size_t i = 0; i < n; ++i)
    {
        const uint32_t c = (uint32_t)s[i];
        unsigned       bit;
        if (c >= 'a' && c <= 'z')
            bit = c - 'a';
        else if (c >= '0' && c <= '9')
            bit = 26 + (c - '0');
        else
            bit = 36 + c % 28;
        m |= 1ull << bit;
    }
    return m;
}

// A name folded ahead of time, as an app that searches the same list at
// every key keeps it: its units, where its words start, and its letters.
template <class Unit>
struct Folded
{
    const Unit*              text   = nullptr;
    int                      length = 0;
    const std::vector<bool>* starts = nullptr;   // per unit; null: none known but the first
    uint64_t                 mask   = ~0ull;

    int      size() const { return length; }
    Unit     at(int i) const { return text[i]; }
    bool     word_start(int i) const { return starts ? (size_t)i < starts->size() && (*starts)[(size_t)i] : i == 0; }
    int      stem() const { return length; }
    uint64_t letters() const { return mask; }
};

namespace detail {

const int kNone = INT_MIN / 4;

template <class Unit>
inline bool has_wild(const Unit* needle, int n)
{
    for (int k = 0; k < n; ++k)
        if (needle[k] == (Unit)'*' || needle[k] == (Unit)'?')
            return true;
    return false;
}

// A pattern over the whole name. Classic one-star backtracking: on a miss
// after a star, the star takes one more unit and the hits from there are
// dropped. The units written are the hits.
template <class Name, class Unit>
bool glob(const Name& name, const Unit* needle, int n, std::vector<int>* hits)
{
    const int len = name.size();
    int       i = 0, j = 0, star = -1, mark = 0;
    size_t    hmark = 0;
    while (i < len)
    {
        if (j < n && needle[j] != (Unit)'*' && (needle[j] == (Unit)'?' || name.at(i) == needle[j]))
        {
            if (hits && needle[j] != (Unit)'?')
                hits->push_back(i);
            ++i;
            ++j;
        }
        else if (j < n && needle[j] == (Unit)'*')
        {
            star  = j++;
            mark  = i;
            hmark = hits ? hits->size() : 0;
        }
        else if (star >= 0)
        {
            j = star + 1;
            i = ++mark;
            if (hits)
                hits->resize(hmark);
        }
        else
            return false;
    }
    while (j < n && needle[j] == (Unit)'*')
        ++j;
    return j == n;
}

// The first way the needle's letters are found in order; false when they are
// not all there. `hits` gets them (and is left with what was found so far
// when it fails).
template <class Name, class Unit>
bool first_way(const Name& name, const Unit* needle, int n, std::vector<int>* hits)
{
    const int len = name.size();
    int       k = 0;
    for (int i = 0; i < len && k < n; ++i)
        if (name.at(i) == needle[k])
        {
            if (hits)
                hits->push_back(i);
            ++k;
        }
    return k == n;
}

// The needle held as written: the best score of every place it is held at
// (0: nowhere), and that place.
template <class Name, class Unit>
int held(const Name& name, const Unit* needle, int n, const Options& o, int* best_at)
{
    const int  len  = name.size();
    const int  stem = o.stem ? name.stem() : len;
    const bool one  = o.one_letter_at_word && n == 1;
    int        best = 0;
    for (int s = 0; s + n <= len; ++s)
    {
        int k = 0;
        while (k < n && name.at(s + k) == needle[k])
            ++k;
        if (k < n)
            continue;
        const bool ws = s > 0 && (o.at_word || one) ? name.word_start(s) : false;
        if (one && s != 0 && !ws)
            continue;
        int sc = o.held;
        if (s == 0)
        {
            sc += o.at_start;
            if (n == len || n == stem)
                sc += o.whole;
        }
        else if (ws)
            sc += o.at_word;
        if (o.ends_word && (s + n == len || s + n == stem || (s + n < len && name.word_start(s + n))))
            sc += o.ends_word;
        sc -= std::min(s, o.place_most) * o.place_cost;
        sc -= std::min(len - n, o.rest_most);
        if (sc > best)
        {
            best = sc;
            if (best_at)
                *best_at = s;
        }
    }
    return best;
}

} // namespace detail

// How well `name` matches `needle` (n units, folded as the name's are): 0 for
// no match, higher for better. `partial`: the needle's letters in order count
// too. `hits`, when given, gets the index of each unit of the name the best
// match is made of (none for words in any order).
template <class Name, class Unit>
int score(const Name& name, const Unit* needle, int n, bool partial, const Options& o, std::vector<int>* hits = nullptr)
{
    using namespace detail;
    if (hits)
        hits->clear();
    if (n <= 0)
        return o.empty_score;
    const int len = name.size();
    if (o.wildcards && has_wild(needle, n))
    {
        if (!glob(name, needle, n, hits))
            return 0;
        return o.pattern - std::min(len, o.pattern_len_most);
    }
    {
        int       at   = -1;
        const int best = held(name, needle, n, o, &at);
        if (best > 0)
        {
            if (hits)
                for (int i = 0; i < n; ++i)
                    hits->push_back(at + i);
            return best;
        }
    }
    // Several words, each held as written somewhere, in any order: scored by
    // its weakest word.
    if (o.words_any_order)
    {
        bool spaced = false;
        for (int k = 0; k < n && !spaced; ++k)
            spaced = needle[k] == (Unit)' ';
        if (spaced)
        {
            int weakest = INT_MAX, words = 0, from = 0;
            while (from < n)
            {
                int a = from;
                while (a < n && needle[a] == (Unit)' ')
                    ++a;
                if (a >= n)
                    break;
                int b = a;
                while (b < n && needle[b] != (Unit)' ')
                    ++b;
                int w = held(name, needle + a, b - a, o, nullptr);
                // A word of one letter counts only at the start of one of the
                // name's words: over o.held is the name's start or a word's.
                if (b - a == 1 && w <= o.held)
                    w = 0;
                if (w <= 0)
                {
                    weakest = 0;
                    break;
                }
                weakest = std::min(weakest, w);
                ++words;
                from = b;
            }
            if (words > 0 && weakest > 0)
                return o.words_base + std::max(0, std::min((weakest - o.words_floor) / o.words_step, o.words_span));
        }
    }
    if (!partial || n > len)
        return 0;
    if (o.letter_mask && (letter_mask(needle, (size_t)n) & ~name.letters()) != 0)
        return 0;   // a letter the name has not got
    // Its letters in order. Over a long name, the first way found.
    if (o.first_way_past > 0 && len > o.first_way_past)
    {
        std::vector<int> way;
        if (!first_way(name, needle, n, &way))
            return 0;
        int sc = 0;
        for (size_t q = 0; q < way.size(); ++q)
            sc += o.letter + (name.word_start(way[q]) ? o.letter_at_word : 0) +
                  (q > 0 && way[q] == way[q - 1] + 1 ? o.letter_beside : 0);
        if (hits)
            *hits = way;
        return sc;
    }
    // The best way to pick them: side by side and at word starts count most,
    // each unit skipped a little against -- the best placing, not the
    // leftmost. A dynamic program: row k holds, for each unit i of the name,
    // the best score with the needle's letter k at i (kNone: it cannot be
    // there). Two rows are enough for the score; the whole table, and the way
    // back through it, only when the letters are wanted. Kept per thread
    // between names: a list of 100,000 is scored at every key.
    static thread_local std::vector<int> t_rows, t_from;
    const bool                           strict = n <= o.strict_len;
    const size_t                         width  = (size_t)len;
    const size_t                         depth  = hits ? (size_t)n : 2;
    t_rows.assign(depth * width, kNone);
    if (hits)
        t_from.assign((size_t)n * width, -1);
    int* const rows = t_rows.data();
    int* const from = hits ? t_from.data() : nullptr;
    for (int k = 0; k < n; ++k)
    {
        int* const       cur  = rows + (hits ? (size_t)k : (size_t)(k & 1)) * width;
        const int* const prev = k > 0 ? rows + (hits ? (size_t)(k - 1) : (size_t)((k - 1) & 1)) * width : nullptr;
        // The best of prev[j] + gap_cost * j for j <= i - 2: a step from j to
        // i over a gap scores prev[j] - gap_cost * (i - j - 1).
        int run = kNone, run_at = -1;
        for (int i = 0; i < len; ++i)
        {
            if (k > 0 && i >= 2)
            {
                const int j = i - 2;
                const int v = prev[j];
                if (v > kNone && v + o.gap_cost * j > run)
                {
                    run    = v + o.gap_cost * j;
                    run_at = j;
                }
            }
            cur[i] = kNone;
            if (name.at(i) != needle[k])
                continue;
            const bool ws   = name.word_start(i);
            const int  here = o.letter + (ws ? o.letter_at_word : 0) + (i == 0 ? o.letter_first : 0);
            int        v = kNone, at = -1;
            if (k == 0)
            {
                if (!strict || ws)
                    v = here - o.lead_cost * std::min(i, o.lead_most);
            }
            else
            {
                if (i >= 1 && prev[i - 1] > kNone)
                {
                    v  = prev[i - 1] + here + o.letter_beside;
                    at = i - 1;
                }
                if (run > kNone && run - o.gap_cost * (i - 1) + here > v)
                {
                    v  = run - o.gap_cost * (i - 1) + here;
                    at = run_at;
                }
            }
            cur[i] = v;
            if (from)
                from[(size_t)k * width + (size_t)i] = at;
        }
    }
    const int* const last = rows + (hits ? (size_t)(n - 1) : (size_t)((n - 1) & 1)) * width;
    int              end = -1, top = kNone;
    for (int i = 0; i < len; ++i)
        if (last[i] > top)
        {
            top = last[i];
            end = i;
        }
    if (end < 0)
        return 0;
    if (hits)
    {
        hits->assign((size_t)n, 0);
        int i = end;
        for (int k = n - 1; k >= 0 && i >= 0; --k)
        {
            (*hits)[(size_t)k] = i;
            i                  = from[(size_t)k * width + (size_t)i];
        }
    }
    int sc = top + o.order_add;
    if (o.order_rest_most > 0)
        sc -= std::min(len - n, o.order_rest_most) / o.order_rest_div;
    if (o.order_bounded)
        sc = std::max(o.order_least, std::min(sc, o.order_most));
    return sc;
}

// Whether `name` matches `needle` at all, cheaply: 2 when it holds it as
// written (at `*at`, its first place) or, with Options::wildcards, as a
// pattern; 1 when `partial` and it holds its letters in order; 0 otherwise.
// An empty needle is 2. `hits`, when given, has the index of each unit
// matched added to it (the first way they are found).
template <class Name, class Unit>
int find(const Name& name, const Unit* needle, int n, bool partial, const Options& o, int* at = nullptr,
         std::vector<int>* hits = nullptr)
{
    using namespace detail;
    if (n <= 0)
        return 2;
    const int len = name.size();
    if (o.wildcards && has_wild(needle, n))
    {
        if (glob(name, needle, n, hits))
        {
            if (at)
                *at = hits && !hits->empty() ? (*hits)[0] : 0;
            return 2;
        }
        if (hits)
            hits->clear();
        return 0;
    }
    for (int s = 0; s + n <= len; ++s)
    {
        if (name.at(s) != needle[0])
            continue;
        int k = 1;
        while (k < n && name.at(s + k) == needle[k])
            ++k;
        if (k == n)
        {
            if (at)
                *at = s;
            if (hits)
                for (int i = 0; i < n; ++i)
                    hits->push_back(s + i);
            return 2;
        }
    }
    if (!partial)
        return 0;
    if (first_way(name, needle, n, hits))
        return 1;
    if (hits)
        hits->clear();
    return 0;
}

} // namespace search
} // namespace dil
