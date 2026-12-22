// Unicode case mapping and grapheme clusters. See dil_unicode.h.

#include "dil/runtime/dil_unicode.h"

#include "dil/runtime/dil_unicode_tables.h"

namespace dil {
namespace uni {
namespace {

template <size_t N>
const CaseRun* find_run(const CaseRun (&runs)[N], uint32_t c)
{
    size_t lo = 0, hi = N;
    while (lo < hi)
    {
        const size_t mid   = (lo + hi) / 2;
        const uint32_t s   = runs[mid].word & 0x1FFFFFu;
        if (s <= c)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == 0)
        return nullptr;
    const CaseRun& r      = runs[lo - 1];
    const uint32_t start  = r.word & 0x1FFFFFu;
    const uint32_t length = (r.word >> 21) & 0x3FFu;
    const uint32_t stride = (r.word >> 31) ? 2u : 1u;
    const uint32_t off    = c - start;
    if (off / stride >= length || off % stride != 0)
        return nullptr;
    return &r;
}

template <size_t N>
uint32_t map_one(const CaseRun (&runs)[N], uint32_t c)
{
    const CaseRun* r = find_run(runs, c);
    return r ? (uint32_t)((int32_t)c + r->delta) : c;
}

template <size_t N>
const CaseMany* find_many(const CaseMany (&m)[N], uint32_t c)
{
    size_t lo = 0, hi = N;
    while (lo < hi)
    {
        const size_t mid = (lo + hi) / 2;
        if (m[mid].cp < c)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < N && m[lo].cp == c ? &m[lo] : nullptr;
}

uint32_t upper_one(uint32_t c)
{
    return c < 0x80 ? (c >= 'a' && c <= 'z' ? c - 32 : c) : map_one(kUpperRuns, c);
}

uint32_t lower_one(uint32_t c)
{
    return c < 0x80 ? (c >= 'A' && c <= 'Z' ? c + 32 : c) : map_one(kLowerRuns, c);
}

// A combining mark or a zero-width joiner, which the final-sigma rule looks
// through: the grapheme table's Extend and ZWJ.
bool ignorable(uint32_t c);

enum : uint8_t
{
    Other = 0, CR = 1, LF = 2, Control = 3, Extend = 4, ZWJ = 5, RI = 6, Prepend = 7,
    SpacingMark = 8, L = 9, V = 10, T = 11, LV = 12, LVT = 13,
    Pict = 16, InCBMask = 96, InCBLinker = 32, InCBConsonant = 64, InCBExtend = 96,
};

uint8_t gprop(uint32_t c)
{
    if (c >= 0xAC00 && c <= 0xD7A3)
        return (c - 0xAC00) % 28 == 0 ? LV : LVT;
    if (c < 0x20)
        return c == '\r' ? CR : c == '\n' ? LF : Control;
    if (c < 0x7F)
        return Other;
    size_t lo = 0, hi = sizeof(kGrapheme) / sizeof(kGrapheme[0]);
    while (lo < hi)
    {
        const size_t mid = (lo + hi) / 2;
        if (kGrapheme[mid].lo <= c)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == 0)
        return Other;
    const GraphemeRange& r = kGrapheme[lo - 1];
    return c <= (r.hi_value & 0x1FFFFFu) ? (uint8_t)(r.hi_value >> 21) : Other;
}

bool ignorable(uint32_t c)
{
    const uint8_t p = gprop(c) & 15;
    return p == Extend || p == ZWJ || c == 0x27 || c == 0x2019 || c == 0xAD;
}

// Whether the grapheme boundary rules allow no break between `prev` and `next`,
// given what came before in the cluster.
struct GState
{
    uint8_t prev   = 0;
    int     ri_run = 0;   // regional indicators in a row, so far
    int     pict   = 0;   // 1: ExtPict Extend*   2: ExtPict Extend* ZWJ
    int     incb   = 0;   // 1: Consonant [Extend|Linker]*   2: ... with a Linker among them

    void start(uint8_t p)
    {
        prev   = p;
        ri_run = (p & 15) == RI ? 1 : 0;
        pict   = (p & Pict) ? 1 : 0;
        incb   = (p & InCBMask) == InCBConsonant ? 1 : 0;
    }
};

bool joins(GState& st, uint8_t next)
{
    const uint8_t a = st.prev & 15;
    const uint8_t b = next & 15;

    bool join;
    if (a == CR && b == LF)                                            join = true;    // GB3
    else if (a == CR || a == LF || a == Control)                       join = false;   // GB4
    else if (b == CR || b == LF || b == Control)                       join = false;   // GB5
    else if (a == L && (b == L || b == V || b == LV || b == LVT))      join = true;    // GB6
    else if ((a == LV || a == V) && (b == V || b == T))                join = true;    // GB7
    else if ((a == LVT || a == T) && b == T)                           join = true;    // GB8
    else if (b == Extend || b == ZWJ)                                  join = true;    // GB9
    else if (b == SpacingMark)                                         join = true;    // GB9a
    else if (a == Prepend)                                             join = true;    // GB9b
    else if (st.incb == 2 && (next & InCBMask) == InCBConsonant)       join = true;    // GB9c
    else if (st.pict == 2 && (next & Pict))                            join = true;    // GB11
    else if (a == RI && b == RI && (st.ri_run % 2) == 1)               join = true;    // GB12/13
    else                                                               join = false;   // GB999

    if (!join)
    {
        st.start(next);
        return false;
    }

    // What the next pair will need to know.
    if (next & Pict)                     st.pict = 1;
    else if (b == Extend && st.pict == 1) st.pict = 1;
    else if (b == ZWJ && st.pict == 1)    st.pict = 2;
    else                                  st.pict = 0;

    const uint8_t incb = next & InCBMask;
    if (incb == InCBConsonant)                    st.incb = 1;
    else if (incb == InCBLinker && st.incb >= 1)  st.incb = 2;
    else if (incb == InCBExtend && st.incb >= 1)  ;   // stays
    else                                          st.incb = 0;

    st.ri_run = b == RI ? st.ri_run + 1 : 0;
    st.prev   = next;
    return true;
}

} // namespace

uint32_t decode(const std::string& s, size_t& i)
{
    const unsigned char c0 = (unsigned char)s[i];
    if (c0 < 0x80)
    {
        ++i;
        return c0;
    }
    const int need = c0 >= 0xF5 ? -1 : c0 >= 0xF0 ? 3 : c0 >= 0xE0 ? 2 : c0 >= 0xC2 ? 1 : -1;
    if (need < 0 || i + (size_t)need >= s.size())
    {
        ++i;
        return 0xFFFD;
    }
    uint32_t c = c0 & (0x3Fu >> need);
    for (int k = 1; k <= need; ++k)
    {
        const unsigned char cc = (unsigned char)s[i + (size_t)k];
        if ((cc & 0xC0u) != 0x80u)
        {
            ++i;
            return 0xFFFD;
        }
        c = (c << 6) | (cc & 0x3Fu);
    }
    // What UTF-8 cannot hold, read as one bad byte each, as an ill-formed lead
    // is: a longer form of what fits shorter (E0 80 AF is '/'), a surrogate
    // (ED A0 80), or past U+10FFFF (F4 90 80 80). Each used to come back as
    // that code point.
    if ((need == 2 && c < 0x800) || (need == 3 && c < 0x10000) || (c >= 0xD800 && c <= 0xDFFF) || c > 0x10FFFF)
    {
        ++i;
        return 0xFFFD;
    }
    i += (size_t)need + 1;
    return c;
}

void encode(uint32_t c, std::string& out)
{
    if (c < 0x80)
        out += (char)c;
    else if (c < 0x800)
    {
        out += (char)(0xC0 | (c >> 6));
        out += (char)(0x80 | (c & 0x3F));
    }
    else if (c < 0x10000)
    {
        out += (char)(0xE0 | (c >> 12));
        out += (char)(0x80 | ((c >> 6) & 0x3F));
        out += (char)(0x80 | (c & 0x3F));
    }
    else
    {
        out += (char)(0xF0 | (c >> 18));
        out += (char)(0x80 | ((c >> 12) & 0x3F));
        out += (char)(0x80 | ((c >> 6) & 0x3F));
        out += (char)(0x80 | (c & 0x3F));
    }
}

bool cased(uint32_t c)
{
    return upper_one(c) != c || lower_one(c) != c || find_many(kUpperMany, c);
}

std::string upper(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();)
    {
        const uint32_t c = decode(s, i);
        if (c >= 0x80)
            if (const CaseMany* m = find_many(kUpperMany, c))
            {
                for (uint32_t t : m->to)
                    if (t)
                        encode(t, out);
                continue;
            }
        encode(upper_one(c), out);
    }
    return out;
}

std::string lower(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();)
    {
        const size_t   at = i;
        const uint32_t c  = decode(s, i);
        if (c == 0x3A3)
        {
            // Final sigma: after a cased letter and not before one, looking
            // through combining marks and apostrophes.
            bool before = false;
            for (size_t j = at; j > 0;)
            {
                size_t k = j - 1;
                while (k > 0 && ((unsigned char)s[k] & 0xC0u) == 0x80u)
                    --k;
                size_t   kk = k;
                uint32_t p  = decode(s, kk);
                j           = k;
                if (ignorable(p))
                    continue;
                before = cased(p);
                break;
            }
            bool after = false;
            for (size_t j = i; j < s.size();)
            {
                const uint32_t n = decode(s, j);
                if (ignorable(n))
                    continue;
                after = cased(n);
                break;
            }
            encode(before && !after ? 0x3C2 : 0x3C3, out);
            continue;
        }
        if (c == 0x130)
        {
            // The one unconditional full lower mapping: i and a combining dot.
            encode('i', out);
            encode(0x307, out);
            continue;
        }
        encode(lower_one(c), out);
    }
    return out;
}

uint32_t fold(uint32_t c)
{
    return c < 0x80 ? (c >= 'A' && c <= 'Z' ? c + 32 : c) : map_one(kFoldRuns, c);
}

uint32_t simple_upper(uint32_t c)
{
    return upper_one(c);
}

uint32_t simple_lower(uint32_t c)
{
    return lower_one(c);
}

bool upper_expands(uint32_t c)
{
    return c >= 0x80 && find_many(kUpperMany, c) != nullptr;
}

std::string fold(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();)
        encode(fold(decode(s, i)), out);
    return out;
}

size_t grapheme_end(const std::string& s, size_t i)
{
    if (i >= s.size())
        return s.size();
    GState st;
    st.start(gprop(decode(s, i)));
    while (i < s.size())
    {
        size_t j = i;
        const uint8_t p = gprop(decode(s, j));
        if (!joins(st, p))
            break;
        i = j;
    }
    return i;
}

size_t grapheme_end(const char32_t* s, size_t n, size_t i)
{
    if (i >= n)
        return n;
    GState st;
    st.start(gprop((uint32_t)s[i]));
    for (++i; i < n && joins(st, gprop((uint32_t)s[i])); ++i)
        ;
    return i;
}

size_t grapheme_start_before(const char32_t* s, size_t n, size_t i)
{
    if (i > n)
        i = n;
    if (i == 0)
        return 0;
    // There is always a break after a line feed (GB4): the walk starts from
    // the last one before i rather than from the start of the text.
    size_t at = i - 1;
    while (at > 0 && s[at - 1] != U'\n')
        --at;
    for (;;)
    {
        const size_t end = grapheme_end(s, n, at);
        if (end >= i)
            return at;
        at = end;
    }
}

int grapheme_count(const std::string& s)
{
    int n = 0;
    for (size_t i = 0; i < s.size(); i = grapheme_end(s, i))
        ++n;
    return n;
}

} // namespace uni
} // namespace dil
