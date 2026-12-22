// DIL - the Unicode Bidirectional Algorithm. See dil_bidi.h.
//
// Follows UAX #9 rule by rule: P2-P3 the paragraph level, X1-X8 explicit levels
// with a directional status stack, X10 isolating run sequences, W1-W7 weak types,
// N0 paired brackets, N1-N2 neutrals, I1-I2 implicit levels, L1-L2 on a line. The
// characters X9 removes (embedding controls, BN) are kept in the arrays and
// stepped over, so every index is the caller's own.
#include "dil/render/dil_bidi.h"

#include <string.h>

#include <algorithm>
#include <vector>

#include "dil/render/dil_bidi_tables.h"

namespace dil {
namespace bidi {

namespace {

constexpr int kMaxDepth   = 125;
constexpr int kMaxBracket = 63;

// ASCII has a table of its own: most text never leaves it.
const Class kAscii[128] = {
    BN, BN, BN, BN, BN, BN, BN, BN, BN, S, B, S, WS, B, BN, BN,
    BN, BN, BN, BN, BN, BN, BN, BN, BN, BN, BN, BN, B, B, B, S,
    WS, ON, ON, ET, ET, ET, ON, ON, ON, ON, ON, ES, CS, ES, CS, CS,
    EN, EN, EN, EN, EN, EN, EN, EN, EN, EN, CS, ON, ON, ON, ON, ON,
    ON, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L,
    L, L, L, L, L, L, L, L, L, L, L, ON, ON, ON, ON, ON,
    ON, L, L, L, L, L, L, L, L, L, L, L, L, L, L, L,
    L, L, L, L, L, L, L, L, L, L, L, ON, ON, ON, ON, BN,
};

inline bool is_isolate_init(Class c) { return c == LRI || c == RLI || c == FSI; }
inline bool is_removed(Class c)
{
    return c == RLE || c == LRE || c == RLO || c == LRO || c == PDF || c == BN;
}
inline bool is_ni(Class c)
{
    return c == B || c == S || c == WS || c == ON || c == FSI || c == LRI || c == RLI || c == PDI;
}
inline bool is_strong_or_num(Class c) { return c == L || c == R || c == AL; }

// BD9: for every isolate initiator the PDI that closes it, and the reverse;
// SIZE_MAX when there is none.
void match_isolates(const Class* cls, size_t n, std::vector<size_t>& match)
{
    match.assign(n, (size_t)-1);
    std::vector<size_t> open;
    for (size_t i = 0; i < n; ++i)
    {
        if (is_isolate_init(cls[i]))
            open.push_back(i);
        else if (cls[i] == PDI && !open.empty())
        {
            match[i]          = open.back();
            match[open.back()] = i;
            open.pop_back();
        }
        else if (cls[i] == B)
            open.clear();
    }
}

// P2-P3 over [from, to): the first L, R or AL outside any isolate; -1 if none.
int first_strong_in(const Class* cls, const std::vector<size_t>& match, size_t from, size_t to)
{
    for (size_t i = from; i < to; ++i)
    {
        const Class c = cls[i];
        if (c == L)
            return 0;
        if (c == R || c == AL)
            return 1;
        if (is_isolate_init(c))
        {
            // Skip to the matching PDI, or to the end of the paragraph.
            if (match[i] == (size_t)-1)
                return -1;
            i = match[i];
        }
    }
    return -1;
}

struct Status
{
    uint8_t level;
    int8_t  override_; // -1 neutral, else L or R
    bool    isolate;
};

// One isolating run sequence (BD13): the indices it holds, in order.
struct Sequence
{
    std::vector<size_t> idx;
    uint8_t             level = 0;
    Class               sos = L, eos = L;
};

} // namespace

Class class_of(char32_t cp)
{
    if (cp < 128)
        return kAscii[cp];
    // The last range whose first code point is <= cp.
    int lo = 0, hi = tables::kClassRangeCount - 1;
    while (lo < hi)
    {
        const int mid = (lo + hi + 1) / 2;
        if ((tables::kClassRanges[mid] >> 5) <= (uint32_t)cp)
            lo = mid;
        else
            hi = mid - 1;
    }
    return (Class)(tables::kClassRanges[lo] & 31);
}

char32_t mirror(char32_t cp)
{
    int lo = 0, hi = tables::kMirrorCount - 1;
    while (lo <= hi)
    {
        const int mid = (lo + hi) / 2;
        const uint32_t k = tables::kMirrors[mid].cp;
        if (k == cp)
            return tables::kMirrors[mid].mirrored;
        if (k < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return 0;
}

int first_strong(const char32_t* text, size_t n)
{
    std::vector<Class> cls(n);
    for (size_t i = 0; i < n; ++i)
        cls[i] = class_of(text[i]);
    std::vector<size_t> match;
    match_isolates(cls.data(), n, match);
    return first_strong_in(cls.data(), match, 0, n);
}

namespace {

// The bracket data of a code point, or null: type and the pair's (canonical)
// partner. U+2329/232A are U+3008/3009 for matching.
const tables::Bracket* bracket_of(char32_t cp)
{
    int lo = 0, hi = tables::kBracketCount - 1;
    while (lo <= hi)
    {
        const int mid = (lo + hi) / 2;
        const uint32_t k = tables::kBrackets[mid].cp;
        if (k == cp)
            return &tables::kBrackets[mid];
        if (k < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return nullptr;
}

inline char32_t canonical_bracket(char32_t cp)
{
    return cp == 0x2329 ? 0x3008 : cp == 0x232A ? 0x3009 : cp;
}

} // namespace

uint8_t resolve(const char32_t* text, size_t n, int dir, bool fallback_rtl, uint8_t* levels)
{
    if (n == 0)
        return 0;

    std::vector<Class> orig(n);
    for (size_t i = 0; i < n; ++i)
        orig[i] = class_of(text[i]);

    std::vector<size_t> match;
    match_isolates(orig.data(), n, match);

    uint8_t para;
    if (dir == kLtr)
        para = 0;
    else if (dir == kRtl)
        para = 1;
    else
    {
        const int f = first_strong_in(orig.data(), match, 0, n);
        para = f < 0 ? (fallback_rtl ? 1 : 0) : (uint8_t)f;
    }

    //-- X1-X8: explicit levels -------------------------------------------------
    std::vector<Class> cls(orig);           // classes after overrides
    std::vector<Status> stack;
    stack.reserve(kMaxDepth + 2);
    stack.push_back({ para, -1, false });
    int overflow_isolates = 0, overflow_embeddings = 0, valid_isolates = 0;

    auto apply_override = [&](size_t i) {
        const Status& top = stack.back();
        if (top.override_ >= 0 && !is_removed(orig[i]))
            cls[i] = (Class)top.override_;
    };

    for (size_t i = 0; i < n; ++i)
    {
        const Class c = orig[i];
        const Status top = stack.back();

        if (c == RLE || c == LRE || c == RLO || c == LRO)
        {
            levels[i] = top.level;
            const bool rtl = c == RLE || c == RLO;
            const int  nl  = rtl ? ((top.level + 1) | 1) : ((top.level + 2) & ~1);
            if (nl <= kMaxDepth && overflow_isolates == 0 && overflow_embeddings == 0)
                stack.push_back({ (uint8_t)nl, (int8_t)(c == RLO ? R : c == LRO ? L : -1), false });
            else if (overflow_isolates == 0)
                ++overflow_embeddings;
        }
        else if (c == RLI || c == LRI || c == FSI)
        {
            levels[i] = top.level;
            apply_override(i);
            bool rtl = c == RLI;
            if (c == FSI)
            {
                const size_t end = match[i] == (size_t)-1 ? n : match[i];
                rtl = first_strong_in(orig.data(), match, i + 1, end) == 1;
            }
            const int nl = rtl ? ((top.level + 1) | 1) : ((top.level + 2) & ~1);
            if (nl <= kMaxDepth && overflow_isolates == 0 && overflow_embeddings == 0)
            {
                ++valid_isolates;
                stack.push_back({ (uint8_t)nl, -1, true });
            }
            else
                ++overflow_isolates;
        }
        else if (c == PDI)
        {
            if (overflow_isolates > 0)
                --overflow_isolates;
            else if (valid_isolates > 0)
            {
                overflow_embeddings = 0;
                while (!stack.back().isolate)
                    stack.pop_back();
                stack.pop_back();
                --valid_isolates;
            }
            levels[i] = stack.back().level;
            apply_override(i);
        }
        else if (c == PDF)
        {
            levels[i] = top.level;
            if (overflow_isolates > 0)
            {
            }
            else if (overflow_embeddings > 0)
                --overflow_embeddings;
            else if (!top.isolate && stack.size() >= 2)
                stack.pop_back();
        }
        else if (c == B)
        {
            levels[i] = para;
        }
        else if (c == BN)
        {
            levels[i] = top.level;
        }
        else
        {
            levels[i] = top.level;
            apply_override(i);
        }
    }

    //-- X10: isolating run sequences --------------------------------------------
    // Level runs over the characters X9 keeps.
    struct Run { size_t first, last; };   // first and last kept index
    std::vector<Run> runs;
    {
        size_t start = (size_t)-1, prev = 0;
        uint8_t lvl = 0;
        for (size_t i = 0; i < n; ++i)
        {
            if (is_removed(orig[i]))
                continue;
            if (start == (size_t)-1)
            {
                start = prev = i;
                lvl = levels[i];
            }
            else if (levels[i] != lvl)
            {
                runs.push_back({ start, prev });
                start = prev = i;
                lvl = levels[i];
            }
            else
                prev = i;
        }
        if (start != (size_t)-1)
            runs.push_back({ start, prev });
    }

    // The run a kept index starts, to chain isolate initiators to their PDIs.
    std::vector<int> run_starting(n, -1);
    for (size_t r = 0; r < runs.size(); ++r)
        run_starting[runs[r].first] = (int)r;

    std::vector<Sequence> seqs;
    for (size_t r = 0; r < runs.size(); ++r)
    {
        // A run that starts with a PDI matching an initiator joins that one's
        // sequence; only the others start a new one.
        const size_t f = runs[r].first;
        if (orig[f] == PDI && match[f] != (size_t)-1)
            continue;
        Sequence s;
        int cur = (int)r;
        for (;;)
        {
            const Run& run = runs[(size_t)cur];
            for (size_t i = run.first; i <= run.last; ++i)
                if (!is_removed(orig[i]))
                    s.idx.push_back(i);
            const size_t last = run.last;
            if (is_isolate_init(orig[last]) && match[last] != (size_t)-1 &&
                run_starting[match[last]] >= 0)
                cur = run_starting[match[last]];
            else
                break;
        }
        s.level = levels[s.idx[0]];
        seqs.push_back(std::move(s));
    }

    // sos and eos: the higher of the sequence's level and its neighbour's.
    for (Sequence& s : seqs)
    {
        const size_t first = s.idx.front(), last = s.idx.back();
        uint8_t before = para, after = para;
        for (size_t i = first; i-- > 0;)
            if (!is_removed(orig[i]))
            {
                before = levels[i];
                break;
            }
        const bool open_isolate = is_isolate_init(orig[last]) && match[last] == (size_t)-1;
        if (!open_isolate)
            for (size_t i = last + 1; i < n; ++i)
                if (!is_removed(orig[i]))
                {
                    after = levels[i];
                    break;
                }
        s.sos = (std::max(before, s.level) & 1) ? R : L;
        s.eos = (std::max(after, s.level) & 1) ? R : L;
    }

    //-- each sequence ----------------------------------------------------------
    std::vector<Class> t;
    std::vector<char>  was_nsm;
    for (Sequence& s : seqs)
    {
        const size_t m = s.idx.size();
        t.resize(m);
        was_nsm.assign(m, 0);
        for (size_t k = 0; k < m; ++k)
        {
            t[k] = cls[s.idx[k]];
            was_nsm[k] = orig[s.idx[k]] == NSM && t[k] == NSM;
        }

        // W1
        {
            Class prev = s.sos;
            for (size_t k = 0; k < m; ++k)
            {
                if (t[k] == NSM)
                    t[k] = (prev == LRI || prev == RLI || prev == FSI || prev == PDI) ? ON : prev;
                prev = t[k];
            }
        }
        // W2
        {
            Class strong = s.sos;
            for (size_t k = 0; k < m; ++k)
            {
                if (t[k] == L || t[k] == R || t[k] == AL)
                    strong = t[k];
                else if (t[k] == EN && strong == AL)
                    t[k] = AN;
            }
        }
        // W3
        for (size_t k = 0; k < m; ++k)
            if (t[k] == AL)
                t[k] = R;
        // W4
        for (size_t k = 1; k + 1 < m; ++k)
        {
            if (t[k] == ES && t[k - 1] == EN && t[k + 1] == EN)
                t[k] = EN;
            else if (t[k] == CS && t[k - 1] == EN && t[k + 1] == EN)
                t[k] = EN;
            else if (t[k] == CS && t[k - 1] == AN && t[k + 1] == AN)
                t[k] = AN;
        }
        // W5
        for (size_t k = 0; k < m;)
        {
            if (t[k] != ET)
            {
                ++k;
                continue;
            }
            size_t e = k;
            while (e < m && t[e] == ET)
                ++e;
            const bool adj = (k > 0 && t[k - 1] == EN) || (e < m && t[e] == EN);
            if (adj)
                for (size_t j = k; j < e; ++j)
                    t[j] = EN;
            k = e;
        }
        // W6
        for (size_t k = 0; k < m; ++k)
            if (t[k] == ES || t[k] == ET || t[k] == CS)
                t[k] = ON;
        // W7
        {
            Class strong = s.sos;
            for (size_t k = 0; k < m; ++k)
            {
                if (t[k] == L || t[k] == R)
                    strong = t[k];
                else if (t[k] == EN && strong == L)
                    t[k] = L;
            }
        }

        // N0: paired brackets
        {
            struct Pair { size_t open, close; };
            std::vector<Pair> pairs;
            struct Opener { char32_t pair; size_t pos; };
            std::vector<Opener> stk;
            for (size_t k = 0; k < m; ++k)
            {
                if (t[k] != ON)
                    continue;
                const char32_t cp = text[s.idx[k]];
                const tables::Bracket* b = bracket_of(cp);
                if (!b)
                    continue;
                if (b->type == 'o')
                {
                    if ((int)stk.size() == kMaxBracket)
                        break;
                    stk.push_back({ canonical_bracket(b->pair), k });
                }
                else
                {
                    const char32_t me = canonical_bracket(cp);
                    for (size_t j = stk.size(); j-- > 0;)
                        if (stk[j].pair == me)
                        {
                            pairs.push_back({ stk[j].pos, k });
                            stk.resize(j);
                            break;
                        }
                }
            }
            std::sort(pairs.begin(), pairs.end(),
                      [](const Pair& a, const Pair& b) { return a.open < b.open; });

            const Class e = (s.level & 1) ? R : L;
            for (const Pair& p : pairs)
            {
                bool found_e = false, found_o = false;
                for (size_t k = p.open + 1; k < p.close; ++k)
                {
                    Class c = t[k];
                    if (c == EN || c == AN)
                        c = R;
                    if (c == L || c == R)
                    {
                        if (c == e)
                        {
                            found_e = true;
                            break;
                        }
                        found_o = true;
                    }
                }
                Class set = ON;
                if (found_e)
                    set = e;
                else if (found_o)
                {
                    Class ctx = s.sos;
                    for (size_t k = p.open; k-- > 0;)
                    {
                        Class c = t[k];
                        if (c == EN || c == AN)
                            c = R;
                        if (c == L || c == R)
                        {
                            ctx = c;
                            break;
                        }
                    }
                    set = ctx != e ? ctx : e;
                }
                if (set == ON)
                    continue;
                t[p.open] = t[p.close] = set;
                // NSMs right after a bracket that changed follow it.
                for (size_t b : { p.open, p.close })
                    for (size_t k = b + 1; k < m && was_nsm[k]; ++k)
                        t[k] = set;
            }
        }

        // N1, N2
        {
            const Class e = (s.level & 1) ? R : L;
            for (size_t k = 0; k < m;)
            {
                if (!is_ni(t[k]))
                {
                    ++k;
                    continue;
                }
                size_t end = k;
                while (end < m && is_ni(t[end]))
                    ++end;
                Class lead = k == 0 ? s.sos : t[k - 1];
                Class trail = end == m ? s.eos : t[end];
                if (lead == EN || lead == AN)
                    lead = R;
                if (trail == EN || trail == AN)
                    trail = R;
                const Class set = (lead == trail && (lead == L || lead == R)) ? lead : e;
                for (size_t j = k; j < end; ++j)
                    t[j] = set;
                k = end;
            }
        }

        // I1, I2
        for (size_t k = 0; k < m; ++k)
        {
            uint8_t lvl = s.level;
            if ((lvl & 1) == 0)
            {
                if (t[k] == R)
                    lvl += 1;
                else if (t[k] == AN || t[k] == EN)
                    lvl += 2;
            }
            else if (t[k] == L || t[k] == EN || t[k] == AN)
                lvl += 1;
            levels[s.idx[k]] = lvl;
        }
    }

    // What X9 removed takes the level of what is before it.
    {
        uint8_t prev = para;
        for (size_t i = 0; i < n; ++i)
        {
            if (is_removed(orig[i]))
                levels[i] = prev;
            else
                prev = levels[i];
        }
    }
    return para;
}

void line_levels(const char32_t* text, size_t n, const uint8_t* levels, size_t from, size_t to,
                 uint8_t para_level, uint8_t* out)
{
    (void)n;
    for (size_t i = from; i < to; ++i)
        out[i - from] = levels[i];
    // L1, from the end backwards: white space and isolate controls before a
    // separator, and at the end of the line.
    bool reset = true;
    for (size_t i = to; i-- > from;)
    {
        const Class c = class_of(text[i]);
        if (c == B || c == S)
        {
            out[i - from] = para_level;
            reset = true;
        }
        else if (c == WS || is_isolate_init(c) || c == PDI || is_removed(c))
        {
            if (reset)
                out[i - from] = para_level;
        }
        else
            reset = false;
    }
}

void reorder(const uint8_t* levels, size_t count, uint32_t* visual)
{
    for (size_t i = 0; i < count; ++i)
        visual[i] = (uint32_t)i;
    uint8_t hi = 0, lo_odd = 255;
    for (size_t i = 0; i < count; ++i)
    {
        hi = std::max(hi, levels[i]);
        if (levels[i] & 1)
            lo_odd = std::min(lo_odd, levels[i]);
    }
    if (lo_odd == 255)
        return;
    for (int lvl = hi; lvl >= lo_odd; --lvl)
        for (size_t i = 0; i < count;)
        {
            if (levels[visual[i]] < lvl)
            {
                ++i;
                continue;
            }
            size_t e = i;
            while (e < count && levels[visual[e]] >= lvl)
                ++e;
            std::reverse(visual + i, visual + e);
            i = e;
        }
}

} // namespace bidi
} // namespace dil
