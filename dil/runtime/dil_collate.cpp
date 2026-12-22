// DIL collation -- see dil_collate.h. The root's tables are in the generated
// dil_collate_root.cpp; a language's tailoring in dil/runtime/locale/dil_coll_<tag>.cpp.

#include "dil/runtime/dil_collate.h"
#include "dil/runtime/dil_i18n.h"

#include <string.h>

#include <algorithm>
#include <vector>

namespace dil {
namespace collate {

namespace root {
extern const uint16_t    kCps[];
extern const uint32_t    kInfo[];
extern const uint32_t    kCes[];
extern const Contraction kContractions[];
extern const int         kCpCount;
extern const int         kContractionCount;
extern const int         kCeCount;
} // namespace root

namespace {

//-----------------------------------------------------------------------------
// The registry
//-----------------------------------------------------------------------------

std::vector<const Tailoring*>& tailorings()
{
    static std::vector<const Tailoring*> v;
    return v;
}

void (*g_nfd)(std::vector<uint32_t>&) = nullptr;

bool same_lang(const char* tag, const char* want, size_t n)
{
    for (size_t i = 0; i < n; ++i)
    {
        const char a = tag[i] == '_' ? '-' : tag[i];
        const char b = want[i] == '_' ? '-' : want[i];
        if (a == 0 || (a | 0x20) != (b | 0x20))   // a shorter tag ends here: not read past
            return false;
    }
    return tag[n] == 0;
}

//-----------------------------------------------------------------------------
// UTF-8 in
//-----------------------------------------------------------------------------

void decode(std::string_view s, std::vector<uint32_t>& out)
{
    out.clear();
    size_t i = 0;
    while (i < s.size())
    {
        const unsigned char c = (unsigned char)s[i];
        uint32_t cp;
        int      n;
        if (c < 0x80)
        {
            cp = c;
            n  = 1;
        }
        else if ((c >> 5) == 6)
        {
            cp = c & 0x1F;
            n  = 2;
        }
        else if ((c >> 4) == 14)
        {
            cp = c & 0x0F;
            n  = 3;
        }
        else if ((c >> 3) == 30)
        {
            cp = c & 0x07;
            n  = 4;
        }
        else
        {
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        if (i + (size_t)n > s.size())
        {
            out.push_back(0xFFFD);
            break;
        }
        bool ok = true;
        for (int k = 1; k < n; ++k)
        {
            const unsigned char d = (unsigned char)s[i + (size_t)k];
            if ((d >> 6) != 2)
                ok = false;
            cp = (cp << 6) | (d & 0x3F);
        }
        out.push_back(ok ? cp : 0xFFFD);
        i += ok ? (size_t)n : 1;
    }
}

//-----------------------------------------------------------------------------
// Collation elements
//-----------------------------------------------------------------------------

Ce unpack(uint32_t v)
{
    Ce c;
    c.p = ((v >> 14) & 0xFFFF) << 8;
    c.s = (uint16_t)(((v >> 5) & 0x1FF) << 4);
    c.t = (uint8_t)((v & 0x1F) << 3);
    // UCA's upper-case tertiary weights: upper, wide, compat, font and circled upper.
    const uint32_t base = v & 0x1F;
    c.upper = (uint8_t)(base >= 0x08 && base <= 0x0C);
    return c;
}

void implicit(uint32_t cp, std::vector<Ce>& out)
{
    uint32_t base;
    if ((cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF))
        base = 0xFB40;
    else if ((cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x20000 && cp <= 0x3FFFF))
        base = 0xFB80;
    else
        base = 0xFBC0;
    out.push_back(Ce{ (base + (cp >> 15)) << 8, 0x20 << 4, 0x02 << 3, 0 });
    out.push_back(Ce{ ((cp & 0x7FFF) | 0x8000) << 8, 0, 0, 0 });
}

int find_root(uint32_t cp)
{
    if (cp > 0xFFFF)
        return -1;
    int lo = 0, hi = root::kCpCount - 1;
    while (lo <= hi)
    {
        const int mid = (lo + hi) / 2;
        if (root::kCps[mid] == cp)
            return mid;
        if (root::kCps[mid] < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

template <typename E>
bool matches(const E& e, const std::vector<uint32_t>& cps, size_t i)
{
    if (i + e.len > cps.size())
        return false;
    for (int k = 0; k < e.len; ++k)
        if (cps[i + (size_t)k] != e.cps[k])
            return false;
    return true;
}

// The root's weights for cps[i...]; returns how many code points were used.
size_t root_ces(const std::vector<uint32_t>& cps, size_t i, std::vector<Ce>& out)
{
    const int at = find_root(cps[i]);
    if (at < 0)
    {
        implicit(cps[i], out);
        return 1;
    }
    const uint32_t info = root::kInfo[at];
    if (info & (1u << 30))
    {
        // Contractions starting here, longest first.
        int lo = 0, hi = root::kContractionCount;
        while (lo < hi)
        {
            const int mid = (lo + hi) / 2;
            if (root::kContractions[mid].cps[0] < cps[i])
                lo = mid + 1;
            else
                hi = mid;
        }
        for (int k = lo; k < root::kContractionCount && root::kContractions[k].cps[0] == cps[i]; ++k)
            if (matches(root::kContractions[k], cps, i))
            {
                const Contraction& c = root::kContractions[k];
                for (int j = 0; j < c.count; ++j)
                    out.push_back(unpack(root::kCes[c.ce + j]));
                return c.len;
            }
    }
    if (info & (1u << 31))
        out.push_back(unpack(info & 0x3FFFFFFF));
    else
    {
        const uint32_t start = (info >> 8) & 0x3FFFFF, count = info & 0xFF;
        for (uint32_t j = 0; j < count; ++j)
            out.push_back(unpack(root::kCes[start + j]));
    }
    return 1;
}

size_t tailored_ces(const Tailoring& t, const std::vector<uint32_t>& cps, size_t i, std::vector<Ce>& out)
{
    int lo = 0, hi = t.count;
    while (lo < hi)
    {
        const int mid = (lo + hi) / 2;
        if (t.entries[mid].cps[0] < cps[i])
            lo = mid + 1;
        else
            hi = mid;
    }
    for (int k = lo; k < t.count && t.entries[k].cps[0] == cps[i]; ++k)
        if (matches(t.entries[k], cps, i))
        {
            const TailoredEntry& e = t.entries[k];
            for (int j = 0; j < e.count; ++j)
                out.push_back(t.ces[e.ce + j]);
            return e.len;
        }
    return 0;
}

// A decimal digit's value, or -1: ASCII, Arabic-Indic, Persian, Devanagari, full-width.
int digit(uint32_t c)
{
    static const uint32_t kZeros[] = { 0x30, 0x660, 0x6F0, 0x966, 0xFF10 };
    for (uint32_t z : kZeros)
        if (c >= z && c <= z + 9)
            return (int)(c - z);
    return -1;
}

// The primary of '0', where a numeric run's weights start: a single, inline CE
// in the root (no allocation, no function-local static -- this may run on any thread).
uint32_t zero_primary()
{
    const int at = find_root('0');
    if (at < 0 || !(root::kInfo[at] & (1u << 31)))
        return 0;
    return unpack(root::kInfo[at] & 0x3FFFFFFF).p;
}

// The weights of what starts at cps[i] -- a character, a contraction, or a
// numeric run -- added to `out`; returns where the next one starts.
size_t ces_step(const std::vector<uint32_t>& cps, size_t i, const Tailoring* t, const Options& o, std::vector<Ce>& out)
{
    if (o.numeric && digit(cps[i]) >= 0)
    {
        // A digit run by value: its length, then its digits, all weighted
        // between '0' and '1' so a number still sorts where digits do.
        const uint32_t zero = zero_primary();
        size_t j = i;
        while (j < cps.size() && digit(cps[j]) >= 0)
            ++j;
        size_t k = i;
        while (k + 1 < j && digit(cps[k]) == 0)
            ++k;   // leading zeros do not count
        const size_t len = j - k;
        out.push_back(Ce{ zero + (uint32_t)(len < 200 ? len : 200), 0x20 << 4, 0x02 << 3, 0 });
        for (size_t m = k; m < j; ++m)
            out.push_back(Ce{ zero + 200 + (uint32_t)digit(cps[m]), 0x20 << 4, 0x02 << 3, 0 });
        return j;
    }
    if (t)
        if (const size_t n = tailored_ces(*t, cps, i, out))
            return i + n;
    return i + root_ces(cps, i, out);
}

// The tertiary as compared: with [caseFirst upper] (Danish) the case bit sits
// above it, inverted, so upper case sorts first among otherwise equal letters.
uint16_t tertiary(const Ce& c, bool upper_first)
{
    if (!upper_first)
        return c.t;
    return (uint16_t)(((c.upper ? 0 : 1) << 8) | c.t);
}

int compare_levels(const std::vector<Ce>& a, const std::vector<Ce>& b, const Options& o, bool upper_first)
{
    // Level 1: primaries, skipping the ignorable.
    {
        size_t i = 0, j = 0;
        for (;;)
        {
            while (i < a.size() && a[i].p == 0)
                ++i;
            while (j < b.size() && b[j].p == 0)
                ++j;
            if (i == a.size() || j == b.size())
            {
                if (i != a.size())
                    return 1;
                if (j != b.size())
                    return -1;
                break;
            }
            if (a[i].p != b[j].p)
                return a[i].p < b[j].p ? -1 : 1;
            ++i;
            ++j;
        }
    }
    if (o.strength >= Strength::Secondary)
    {
        size_t i = 0, j = 0;
        for (;;)
        {
            while (i < a.size() && a[i].s == 0)
                ++i;
            while (j < b.size() && b[j].s == 0)
                ++j;
            if (i == a.size() || j == b.size())
            {
                if (i != a.size())
                    return 1;
                if (j != b.size())
                    return -1;
                break;
            }
            if (a[i].s != b[j].s)
                return a[i].s < b[j].s ? -1 : 1;
            ++i;
            ++j;
        }
    }
    if (o.strength >= Strength::Tertiary)
    {
        size_t i = 0, j = 0;
        for (;;)
        {
            while (i < a.size() && a[i].t == 0)
                ++i;
            while (j < b.size() && b[j].t == 0)
                ++j;
            if (i == a.size() || j == b.size())
            {
                if (i != a.size())
                    return 1;
                if (j != b.size())
                    return -1;
                break;
            }
            const uint16_t x = tertiary(a[i], upper_first), y = tertiary(b[j], upper_first);
            if (x != y)
                return x < y ? -1 : 1;
            ++i;
            ++j;
        }
    }
    return 0;
}

// A language's script order: each primary moved with its script's block.
void reorder(std::vector<Ce>& ces, const Tailoring* t, size_t from = 0)
{
    if (!t || t->reorder_count == 0)
        return;
    for (size_t k = from; k < ces.size(); ++k)
    {
        Ce& c = ces[k];
        for (int i = 0; i < t->reorder_count; ++i)
            if (c.p >= t->reorder[i].lo && c.p <= t->reorder[i].hi)
            {
                c.p = (uint32_t)((int64_t)c.p + t->reorder[i].delta);
                break;
            }
    }
}

int compare_with(std::string_view a, std::string_view b, const Tailoring* t, const Options& o)
{
    // The same text is equal at every strength, without building its weights:
    // a sorted list compares rows with equal keys often.
    if (a == b)
        return 0;
    // Each thread's own scratch: sorting a list calls this a few thousand times.
    thread_local std::vector<uint32_t> ca, cb;
    thread_local std::vector<Ce>       ea, eb;
    decode(a, ca);
    decode(b, cb);
    if (t && g_nfd)
    {
        g_nfd(ca);
        g_nfd(cb);
    }

    // The weights are made as the first level needs them, and most pairs
    // differ in a primary near the front ("Maria" and "Mario" at the fifth),
    // so most compares stop there without weighing the rest of either string.
    // Only a pair whose primaries are all equal is weighed to the end, for
    // the levels after.
    ea.clear();
    eb.clear();
    size_t ia = 0, ib = 0;   // next code point to weigh
    size_t pa = 0, pb = 0;   // next weight to compare
    auto next_primary = [&](const std::vector<uint32_t>& cps, size_t& at, std::vector<Ce>& ces, size_t& p) {
        for (;;)
        {
            while (p < ces.size() && ces[p].p == 0)
                ++p;
            if (p < ces.size() || at >= cps.size())
                return p < ces.size();
            const size_t from = ces.size();
            at = ces_step(cps, at, t, o, ces);
            reorder(ces, t, from);
        }
    };
    for (;;)
    {
        const bool ha = next_primary(ca, ia, ea, pa);
        const bool hb = next_primary(cb, ib, eb, pb);
        if (!ha || !hb)
        {
            if (ha)
                return 1;
            if (hb)
                return -1;
            break;   // both weighed to the end, and equal so far
        }
        if (ea[pa].p != eb[pb].p)
            return ea[pa].p < eb[pb].p ? -1 : 1;
        ++pa;
        ++pb;
    }
    const int c = compare_levels(ea, eb, o, t && t->upper_first);
    if (c != 0 || o.strength < Strength::Identical)
        return c;
    if (ca == cb)
        return 0;
    return std::lexicographical_compare(ca.begin(), ca.end(), cb.begin(), cb.end()) ? -1 : 1;
}

} // namespace

void register_tailoring(const Tailoring* t, void (*nfd)(std::vector<uint32_t>&))
{
    g_nfd = nfd;
    for (const Tailoring*& e : tailorings())
        if (strcmp(e->tag, t->tag) == 0)
        {
            e = t;
            return;
        }
    tailorings().push_back(t);
}

const Tailoring* find_tailoring(const char* tag)
{
    if (!tag || !*tag || tailorings().empty())
        return nullptr;
    size_t n = strlen(tag);
    // Norwegian Nynorsk sorts as Bokmal.
    if (n >= 2 && (tag[0] | 0x20) == 'n' && (tag[1] | 0x20) == 'n' && (n == 2 || tag[2] == '-' || tag[2] == '_'))
        return find_tailoring("nb");
    for (;;)
    {
        for (const Tailoring* t : tailorings())
            if (same_lang(t->tag, tag, n) && strlen(t->tag) == n)
                return t;
        while (n > 0 && tag[n - 1] != '-' && tag[n - 1] != '_')
            --n;
        if (n == 0)
            return nullptr;
        --n;
    }
}

Options parse_options(std::string_view words)
{
    Options o;
    size_t i = 0;
    while (i < words.size())
    {
        while (i < words.size() && (words[i] == ' ' || words[i] == ','))
            ++i;
        size_t j = i;
        while (j < words.size() && words[j] != ' ' && words[j] != ',')
            ++j;
        const std::string_view w = words.substr(i, j - i);
        if (w == "numeric")
            o.numeric = true;
        else if (w == "base")
            o.strength = Strength::Primary;
        else if (w == "accent")
            o.strength = Strength::Secondary;
        else if (w == "variant" || w == "case" || w == "tertiary")
            o.strength = Strength::Tertiary;
        else if (w == "identical")
            o.strength = Strength::Identical;
        i = j;
    }
    return o;
}

int compare(std::string_view a, std::string_view b, const Options& o, const char* locale)
{
    const char* tag = locale && *locale ? locale : i18n::current_language();
    return compare_with(a, b, find_tailoring(tag), o);
}

Collator::Collator(const char* locale, Options o)
    : t_(find_tailoring(locale && *locale ? locale : i18n::current_language())), o_(o)
{
}

int Collator::compare(std::string_view a, std::string_view b) const { return compare_with(a, b, t_, o_); }

} // namespace collate
} // namespace dil
