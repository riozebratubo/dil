// dilc --subset-font -- see dil_font_subset.h.

#include "dil_font_subset.h"

#include "dil/runtime/dil_case.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>

namespace dilc {

namespace {

//-----------------------------------------------------------------------------
// The characters a source writes
//-----------------------------------------------------------------------------

int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

// Up to `max` hex digits from s[i]; how many were read comes back in `used`.
uint32_t read_hex(const std::string& s, size_t i, size_t max, size_t& used)
{
    uint32_t v = 0;
    used = 0;
    while (used < max && i + used < s.size() && hex_value(s[i + used]) >= 0)
    {
        v = v * 16 + (uint32_t)hex_value(s[i + used]);
        ++used;
    }
    return v;
}

bool is_char(uint32_t cp) { return cp <= 0x10FFFF && (cp < 0xD800 || cp > 0xDFFF); }

// A number written out: 61441, 0xf001 or 0XF001, with spaces round it.
bool number_literal(std::string a, uint32_t& v)
{
    while (!a.empty() && isspace((unsigned char)a.back()))
        a.pop_back();
    size_t i = 0;
    while (i < a.size() && isspace((unsigned char)a[i]))
        ++i;
    a = a.substr(i);
    if (a.empty())
        return false;
    const bool hex = a.size() > 2 && a[0] == '0' && (a[1] == 'x' || a[1] == 'X');
    const char* digits = a.c_str() + (hex ? 2 : 0);
    if (!(hex ? hex_value(*digits) >= 0 : (*digits >= '0' && *digits <= '9')))
        return false;
    char* end = nullptr;
    const unsigned long n = strtoul(digits, &end, hex ? 16 : 10);
    if (*end != '\0')
        return false;
    v = (uint32_t)n;
    return true;
}

//-----------------------------------------------------------------------------
// Reading and writing a font's big-endian fields
//-----------------------------------------------------------------------------

uint32_t be16(const uint8_t* p) { return (uint32_t)p[0] << 8 | p[1]; }
uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

void put8(std::vector<uint8_t>& v, uint32_t x) { v.push_back((uint8_t)x); }
void put16(std::vector<uint8_t>& v, uint32_t x)
{
    v.push_back((uint8_t)(x >> 8));
    v.push_back((uint8_t)x);
}
void put32(std::vector<uint8_t>& v, uint32_t x)
{
    put16(v, x >> 16);
    put16(v, x & 0xFFFF);
}
void set16(std::vector<uint8_t>& v, size_t at, uint32_t x)
{
    v[at] = (uint8_t)(x >> 8);
    v[at + 1] = (uint8_t)x;
}
void set32(std::vector<uint8_t>& v, size_t at, uint32_t x)
{
    set16(v, at, x >> 16);
    set16(v, at + 2, x & 0xFFFF);
}

// One table's bytes, or none.
struct Bytes
{
    const uint8_t* p = nullptr;
    size_t         n = 0;

    bool has(size_t at, size_t len) const { return p && at <= n && len <= n - at; }
};

struct Font
{
    std::map<std::string, Bytes> tables;

    Bytes get(const char* tag) const
    {
        auto it = tables.find(tag);
        return it == tables.end() ? Bytes() : it->second;
    }
};

//-----------------------------------------------------------------------------
// cmap: which glyph draws a character
//-----------------------------------------------------------------------------

// The best Unicode subtable: a full-range one (format 12) if there is one, else
// a BMP one (format 4).
bool find_cmap(const Bytes& cmap, Bytes& sub, int& format)
{
    if (!cmap.has(0, 4))
        return false;
    const uint32_t n = be16(cmap.p + 2);
    int best = 0;
    for (uint32_t i = 0; i < n; ++i)
    {
        if (!cmap.has(4 + 8 * i, 8))
            return false;
        const uint32_t platform = be16(cmap.p + 4 + 8 * i), encoding = be16(cmap.p + 6 + 8 * i);
        const uint32_t off = be32(cmap.p + 8 + 8 * i);
        if (!(platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10))) || !cmap.has(off, 2))
            continue;
        const int f = (int)be16(cmap.p + off);
        const int score = f == 12 ? 2 : f == 4 ? 1 : 0;
        if (score > best)
        {
            best = score;
            format = f;
            sub.p = cmap.p + off;
            sub.n = cmap.n - off;
        }
    }
    return best > 0;
}

// Both formats keep their ranges sorted, so a character is found by halving
// rather than by walking every range (dilc review 2026-10-28b: a CJK font has
// thousands, asked once per character the sources write).
uint32_t glyph_of(const Bytes& sub, int format, uint32_t cp)
{
    if (format == 12)
    {
        if (!sub.has(0, 16))
            return 0;
        // A table cut short: the groups that are there -- worked out, not
        // counted down one by one from what a broken count says (up to 4G).
        const size_t room   = (sub.n - 16) / 12;
        const uint32_t groups = (uint32_t)std::min<size_t>(be32(sub.p + 12), room);
        // The first group whose last character is at or past cp.
        uint32_t lo = 0, hi = groups;
        while (lo < hi)
        {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (be32(sub.p + 16 + 12 * (size_t)mid + 4) < cp)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo == groups)
            return 0;
        const uint8_t* e = sub.p + 16 + 12 * (size_t)lo;
        return cp >= be32(e) ? be32(e + 8) + (cp - be32(e)) : 0;
    }
    // Format 4.
    if (cp > 0xFFFF || !sub.has(0, 14))
        return 0;
    const uint32_t segs = be16(sub.p + 6) / 2;
    const size_t ends = 14, starts = ends + 2 * segs + 2, deltas = starts + 2 * segs, ranges = deltas + 2 * segs;
    if (!sub.has(ranges, 2 * segs))
        return 0;
    // The first segment whose end is at or past cp.
    uint32_t lo = 0, hi = segs;
    while (lo < hi)
    {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (be16(sub.p + ends + 2 * mid) < cp)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == segs)
        return 0;
    const uint32_t i     = lo;
    const uint32_t start = be16(sub.p + starts + 2 * i);
    if (cp < start)
        return 0;
    const uint32_t delta = be16(sub.p + deltas + 2 * i);
    const uint32_t range = be16(sub.p + ranges + 2 * i);
    if (range == 0)
        return (cp + delta) & 0xFFFF;
    const size_t at = ranges + 2 * i + range + 2 * (cp - start);
    if (!sub.has(at, 2))
        return 0;
    const uint32_t g = be16(sub.p + at);
    return g ? (g + delta) & 0xFFFF : 0;
}

// A cmap of exactly `map` (character -> glyph, sorted): format 4 under (3,1)
// for the BMP, and format 12 under (3,10) as well when a character is past it.
std::vector<uint8_t> write_cmap(const std::vector<std::pair<uint32_t, uint32_t>>& map)
{
    // Runs of characters whose glyphs follow on.
    struct Run
    {
        uint32_t first, last, glyph;
    };
    std::vector<Run> runs;
    for (const auto& m : map)
        if (!runs.empty() && m.first == runs.back().last + 1 &&
            m.second == runs.back().glyph + (runs.back().last - runs.back().first) + 1)
            ++runs.back().last;
        else
            runs.push_back({ m.first, m.first, m.second });

    std::vector<uint8_t> f4;
    std::vector<Run>     bmp;
    for (const Run& r : runs)
        if (r.first <= 0xFFFE)
            bmp.push_back({ r.first, std::min<uint32_t>(r.last, 0xFFFE), r.glyph });
    bmp.push_back({ 0xFFFF, 0xFFFF, 0x10000 });   // the closing segment: a delta of 1, to glyph 0
    // A format 4 table's length is 16 bits: past 8190 segments (scattered
    // CJK, say) it cannot be written, and format 12 alone maps the BMP too
    // (dilc review 2026-10-28b: the length and searchRange wrapped).
    const bool f4_fits = 16 + 8 * (size_t)bmp.size() <= 0xFFFF;
    if (f4_fits)
    {
        const uint32_t segs = (uint32_t)bmp.size();
        uint32_t pow2 = 1, log2 = 0;
        while (pow2 * 2 <= segs)
        {
            pow2 *= 2;
            ++log2;
        }
        put16(f4, 4);
        put16(f4, 16 + 8 * segs);
        put16(f4, 0);   // language
        put16(f4, segs * 2);
        put16(f4, pow2 * 2);
        put16(f4, log2);
        put16(f4, segs * 2 - pow2 * 2);
        for (const Run& r : bmp)
            put16(f4, r.last);
        put16(f4, 0);   // reserved
        for (const Run& r : bmp)
            put16(f4, r.first);
        for (const Run& r : bmp)
            put16(f4, (r.glyph - r.first) & 0xFFFF);
        for (size_t i = 0; i < bmp.size(); ++i)
            put16(f4, 0);
    }
    const bool full = !f4_fits || (!map.empty() && map.back().first > 0xFFFF);
    std::vector<uint8_t> f12;
    if (full)
    {
        put16(f12, 12);
        put16(f12, 0);
        put32(f12, 16 + 12 * (uint32_t)runs.size());
        put32(f12, 0);   // language
        put32(f12, (uint32_t)runs.size());
        for (const Run& r : runs)
        {
            put32(f12, r.first);
            put32(f12, r.last);
            put32(f12, r.glyph);
        }
    }

    std::vector<uint8_t> out;
    const uint32_t records = full ? 2 : 1;
    put16(out, 0);
    put16(out, records);
    // (3,1) is the format 4 table, or the format 12 one when there is no
    // format 4: a reader that looks for (3,1) alone still finds the BMP.
    put16(out, 3);
    put16(out, 1);
    put32(out, 4 + 8 * records);
    if (full)
    {
        put16(out, 3);
        put16(out, 10);
        put32(out, 4 + 8 * records + (uint32_t)f4.size());
    }
    out.insert(out.end(), f4.begin(), f4.end());
    out.insert(out.end(), f12.begin(), f12.end());
    return out;
}

//-----------------------------------------------------------------------------
// TrueType outlines: glyf and loca
//-----------------------------------------------------------------------------

bool glyph_range(const Bytes& loca, bool long_loca, uint32_t g, uint32_t& from, uint32_t& to)
{
    if (long_loca)
    {
        if (!loca.has(4 * (size_t)g, 8))
            return false;
        from = be32(loca.p + 4 * g);
        to = be32(loca.p + 4 * g + 4);
    }
    else
    {
        if (!loca.has(2 * (size_t)g, 4))
            return false;
        from = be16(loca.p + 2 * g) * 2;
        to = be16(loca.p + 2 * g + 2) * 2;
    }
    return from <= to;
}

// The glyphs a composite glyph is built from join the set, and theirs, and so on.
bool close_composites(const Bytes& glyf, const Bytes& loca, bool long_loca, uint32_t glyphs,
                      std::vector<bool>& keep, std::string& error)
{
    std::vector<uint32_t> todo;
    for (uint32_t g = 0; g < glyphs; ++g)
        if (keep[g])
            todo.push_back(g);
    while (!todo.empty())
    {
        const uint32_t g = todo.back();
        todo.pop_back();
        uint32_t from, to;
        if (!glyph_range(loca, long_loca, g, from, to) || !glyf.has(from, to - from))
        {
            error = "a glyph outside the glyf table";
            return false;
        }
        if (to - from < 10 || (int16_t)be16(glyf.p + from) >= 0)
            continue;   // empty, or simple
        size_t at = from + 10;
        for (;;)
        {
            if (at + 4 > to)
            {
                error = "a composite glyph cut short";
                return false;
            }
            const uint32_t flags = be16(glyf.p + at), part = be16(glyf.p + at + 2);
            if (part < glyphs && !keep[part])
            {
                keep[part] = true;
                todo.push_back(part);
            }
            at += 4 + ((flags & 0x0001) ? 4 : 2);                                    // ARG_1_AND_2_ARE_WORDS
            at += (flags & 0x0008) ? 2 : (flags & 0x0040) ? 4 : (flags & 0x0080) ? 8 : 0;   // the scale
            if (!(flags & 0x0020))                                                   // MORE_COMPONENTS
                break;
        }
    }
    return true;
}

//-----------------------------------------------------------------------------
// GSUB: the glyphs shaping can put in place of the kept ones
//-----------------------------------------------------------------------------

// Each glyph an OpenType coverage table at `at` names, with its coverage index.
// False when the table is not one that can be read.
template <class F>
bool each_covered(const Bytes& t, size_t at, F f)
{
    if (!t.has(at, 4))
        return false;
    const uint32_t format = be16(t.p + at), n = be16(t.p + at + 2);
    if (format == 1)
    {
        if (!t.has(at + 4, 2 * (size_t)n))
            return false;
        for (uint32_t i = 0; i < n; ++i)
            f(be16(t.p + at + 4 + 2 * i), i);
        return true;
    }
    if (format == 2)
    {
        if (!t.has(at + 4, 6 * (size_t)n))
            return false;
        for (uint32_t i = 0; i < n; ++i)
        {
            const uint8_t* r = t.p + at + 4 + 6 * i;
            const uint32_t from = be16(r), to = be16(r + 2), first = be16(r + 4);
            for (uint32_t g = from; g <= to && g >= from; ++g)
                f(g, first + (g - from));
        }
        return true;
    }
    return false;
}

// One GSUB subtable of lookup type `type` at `s`: every glyph it can write
// where the kept glyphs are joins `keep`. True when any did.
bool gsub_subtable(const Bytes& t, size_t s, uint32_t type, uint32_t glyphs, std::vector<bool>& keep)
{
    bool added = false;
    const auto add = [&](uint32_t g) {
        if (g < glyphs && !keep[g])
        {
            keep[g] = true;
            added = true;
        }
    };
    const auto kept = [&](uint32_t g) { return g < glyphs && keep[g]; };
    if (!t.has(s, 6))
        return false;
    const uint32_t format = be16(t.p + s);
    // An extension: the real subtable, of its own type, 32 bits away.
    if (type == 7)
    {
        if (format != 1 || !t.has(s, 8))
            return false;
        const uint32_t real = be16(t.p + s + 2);
        return real != 7 && gsub_subtable(t, s + be32(t.p + s + 4), real, glyphs, keep);
    }
    const size_t cov = s + be16(t.p + s + 2);
    switch (type)
    {
    case 1:   // single: g becomes g + delta, or the i-th substitute
        if (format == 1)
        {
            const uint32_t delta = be16(t.p + s + 4);
            each_covered(t, cov, [&](uint32_t g, uint32_t) {
                if (kept(g))
                    add((g + delta) & 0xFFFF);
            });
        }
        else if (format == 2)
        {
            const uint32_t n = be16(t.p + s + 4);
            if (t.has(s + 6, 2 * (size_t)n))
                each_covered(t, cov, [&](uint32_t g, uint32_t i) {
                    if (kept(g) && i < n)
                        add(be16(t.p + s + 6 + 2 * i));
                });
        }
        break;
    case 2:   // multiple: g becomes a sequence
    case 3:   // alternate: g becomes one of a set -- the same shape
    {
        const uint32_t n = be16(t.p + s + 4);
        if (format != 1 || !t.has(s + 6, 2 * (size_t)n))
            break;
        each_covered(t, cov, [&](uint32_t g, uint32_t i) {
            if (!kept(g) || i >= n)
                return;
            const size_t seq = s + be16(t.p + s + 6 + 2 * i);
            if (!t.has(seq, 2))
                return;
            const uint32_t m = be16(t.p + seq);
            if (t.has(seq + 2, 2 * (size_t)m))
                for (uint32_t k = 0; k < m; ++k)
                    add(be16(t.p + seq + 2 + 2 * k));
        });
        break;
    }
    case 4:   // ligature: g and the components after it become one glyph
    {
        const uint32_t n = be16(t.p + s + 4);
        if (format != 1 || !t.has(s + 6, 2 * (size_t)n))
            break;
        each_covered(t, cov, [&](uint32_t g, uint32_t i) {
            if (!kept(g) || i >= n)
                return;
            const size_t set = s + be16(t.p + s + 6 + 2 * i);
            if (!t.has(set, 2))
                return;
            const uint32_t m = be16(t.p + set);
            if (!t.has(set + 2, 2 * (size_t)m))
                return;
            for (uint32_t k = 0; k < m; ++k)
            {
                const size_t lig = set + be16(t.p + set + 2 + 2 * k);
                if (!t.has(lig, 4))
                    continue;
                const uint32_t out = be16(t.p + lig), parts = be16(t.p + lig + 2);
                if (parts == 0 || !t.has(lig + 4, 2 * (size_t)(parts - 1)))
                    continue;
                bool all = true;
                for (uint32_t c = 0; c + 1 < parts && all; ++c)
                    all = kept(be16(t.p + lig + 4 + 2 * c));
                if (all)
                    add(out);
            }
        });
        break;
    }
    case 8:   // reverse chaining single: g becomes the i-th substitute
    {
        if (format != 1)
            break;
        size_t at = s + 4;
        if (!t.has(at, 2))
            break;
        at += 2 + 2 * (size_t)be16(t.p + at);   // backtrack coverages
        if (!t.has(at, 2))
            break;
        at += 2 + 2 * (size_t)be16(t.p + at);   // lookahead coverages
        if (!t.has(at, 2))
            break;
        const uint32_t n = be16(t.p + at);
        if (!t.has(at + 2, 2 * (size_t)n))
            break;
        each_covered(t, cov, [&](uint32_t g, uint32_t i) {
            if (kept(g) && i < n)
                add(be16(t.p + at + 2 + 2 * i));
        });
        break;
    }
    default:   // contextual (5, 6): what they call is a lookup of its own, read above
        break;
    }
    return added;
}

// Every glyph GSUB can produce from the kept ones -- a ligature such as
// Material Icons' "home", an alternate, a contextual form -- joins `keep`,
// and again from those, until nothing more does (dilc review 2026-10-28:
// without them, and without GSUB, an icon font drawn by ligature drew its
// letters). Contextual lookups are read as if their context always held:
// a glyph too many costs little, one too few draws nothing.
void close_gsub(const Bytes& gsub, uint32_t glyphs, std::vector<bool>& keep)
{
    if (!gsub.has(0, 10))
        return;
    const size_t list = be16(gsub.p + 8);
    if (!gsub.has(list, 2))
        return;
    const uint32_t lookups = be16(gsub.p + list);
    if (!gsub.has(list + 2, 2 * (size_t)lookups))
        return;
    for (uint32_t round = 0; round <= glyphs; ++round)
    {
        bool added = false;
        for (uint32_t l = 0; l < lookups; ++l)
        {
            const size_t lk = list + be16(gsub.p + list + 2 + 2 * l);
            if (!gsub.has(lk, 6))
                continue;
            const uint32_t type = be16(gsub.p + lk), subs = be16(gsub.p + lk + 4);
            if (!gsub.has(lk + 6, 2 * (size_t)subs))
                continue;
            for (uint32_t k = 0; k < subs; ++k)
                added = gsub_subtable(gsub, lk + be16(gsub.p + lk + 6 + 2 * k), type, glyphs, keep) || added;
        }
        if (!added)
            break;
    }
}

bool write_glyf(const Bytes& glyf, const Bytes& loca, bool long_loca, uint32_t glyphs, const std::vector<bool>& keep,
                std::vector<uint8_t>& new_glyf, std::vector<uint8_t>& new_loca, bool& new_long, std::string& error)
{
    std::vector<uint32_t> offsets;
    for (uint32_t g = 0; g < glyphs; ++g)
    {
        offsets.push_back((uint32_t)new_glyf.size());
        if (!keep[g])
            continue;
        uint32_t from, to;
        if (!glyph_range(loca, long_loca, g, from, to) || !glyf.has(from, to - from))
        {
            error = "a glyph outside the glyf table";
            return false;
        }
        new_glyf.insert(new_glyf.end(), glyf.p + from, glyf.p + to);
        while (new_glyf.size() % 4)
            new_glyf.push_back(0);
    }
    offsets.push_back((uint32_t)new_glyf.size());
    new_long = long_loca || new_glyf.size() / 2 > 0xFFFF;
    for (uint32_t o : offsets)
        if (new_long)
            put32(new_loca, o);
        else
            put16(new_loca, o / 2);
    return true;
}

// A kern table with only the pairs whose glyphs are both kept. Done for the one
// stb_truetype reads -- version 0, a single format 0 subtable -- whose length
// field a large table overflows, which is why there must be just the one;
// anything else is kept as it was.
std::vector<uint8_t> write_kern(const Bytes& kern, const std::vector<bool>& keep)
{
    std::vector<uint8_t> same(kern.p, kern.p + kern.n);
    if (!kern.has(0, 18) || be16(kern.p) != 0 || be16(kern.p + 2) != 1 || (be16(kern.p + 8) >> 8) != 0)
        return same;
    const uint32_t pairs = be16(kern.p + 10);
    if (!kern.has(18, 6 * (size_t)pairs))
        return same;
    std::vector<uint8_t> kept;
    uint32_t n = 0;
    for (uint32_t i = 0; i < pairs; ++i)
    {
        const uint8_t* p = kern.p + 18 + 6 * (size_t)i;
        const uint32_t left = be16(p), right = be16(p + 2);
        if (left < keep.size() && right < keep.size() && keep[left] && keep[right])
        {
            kept.insert(kept.end(), p, p + 6);
            ++n;
        }
    }
    uint32_t pow2 = 1, log2 = 0;
    while (pow2 * 2 <= n)
    {
        pow2 *= 2;
        ++log2;
    }
    std::vector<uint8_t> out;
    put16(out, 0);
    put16(out, 1);
    put16(out, 0);                          // the subtable's version
    put16(out, (14 + 6 * n) & 0xFFFF);
    put16(out, be16(kern.p + 8));           // coverage
    put16(out, n);
    put16(out, n ? pow2 * 6 : 0);
    put16(out, n ? log2 : 0);
    put16(out, n ? (n - pow2) * 6 : 0);
    out.insert(out.end(), kept.begin(), kept.end());
    return out;
}

//-----------------------------------------------------------------------------
// CFF outlines
//-----------------------------------------------------------------------------

// An INDEX: where each item's bytes are, and where the INDEX ends.
struct Index
{
    std::vector<std::pair<size_t, size_t>> items;   // [from, to) in the table
    size_t                                 begin = 0, end = 0;
};

bool read_index(const Bytes& t, size_t at, Index& ix)
{
    ix = Index();
    ix.begin = at;
    if (!t.has(at, 2))
        return false;
    const uint32_t count = be16(t.p + at);
    if (count == 0)
    {
        ix.end = at + 2;
        return true;
    }
    if (!t.has(at + 2, 1))
        return false;
    const uint32_t size = t.p[at + 2];
    if (size < 1 || size > 4 || !t.has(at + 3, (size_t)(count + 1) * size))
        return false;
    const size_t base = at + 3 + (size_t)(count + 1) * size - 1;
    auto offset = [&](uint32_t i) {
        uint32_t v = 0;
        for (uint32_t k = 0; k < size; ++k)
            v = v << 8 | t.p[at + 3 + (size_t)i * size + k];
        return (size_t)v;
    };
    for (uint32_t i = 0; i < count; ++i)
    {
        const size_t a = base + offset(i), b = base + offset(i + 1);
        if (b < a || !t.has(a, b - a))
            return false;
        ix.items.push_back({ a, b });
    }
    ix.end = base + offset(count);
    return t.has(ix.end, 0);
}

void write_index(std::vector<uint8_t>& out, const std::vector<std::vector<uint8_t>>& items)
{
    put16(out, (uint32_t)items.size());
    if (items.empty())
        return;
    size_t total = 1;
    for (const auto& it : items)
        total += it.size();
    const uint32_t size = total <= 0xFF ? 1 : total <= 0xFFFF ? 2 : total <= 0xFFFFFF ? 3 : 4;
    put8(out, size);
    size_t at = 1;
    auto offset = [&](size_t v) {
        for (uint32_t k = size; k-- > 0;)
            out.push_back((uint8_t)(v >> (8 * k)));
    };
    offset(at);
    for (const auto& it : items)
        offset(at += it.size());
    for (const auto& it : items)
        out.insert(out.end(), it.begin(), it.end());
}

// One DICT entry: its operator (12 x is 1200 + x), its operands as written,
// and their values where they are whole numbers.
struct Entry
{
    int                  op = 0;
    std::vector<uint8_t> raw;
    std::vector<int32_t> ints;
};

bool read_dict(const Bytes& t, size_t from, size_t to, std::vector<Entry>& out)
{
    out.clear();
    Entry e;
    size_t i = from;
    while (i < to)
    {
        const uint8_t b = t.p[i];
        if (b <= 21)
        {
            if (b == 12)
            {
                if (i + 1 >= to)
                    return false;
                e.op = 1200 + t.p[i + 1];
                i += 2;
            }
            else
            {
                e.op = b;
                ++i;
            }
            out.push_back(e);
            e = Entry();
            continue;
        }
        const size_t start = i;
        if (b == 28 || b == 29)
        {
            const size_t n = b == 28 ? 2 : 4;
            if (i + n >= to)
                return false;
            e.ints.push_back(b == 28 ? (int32_t)(int16_t)be16(t.p + i + 1) : (int32_t)be32(t.p + i + 1));
            i += 1 + n;
        }
        else if (b == 30)
        {
            ++i;   // a real, nibble by nibble, to an 0xf nibble
            while (i < to && (t.p[i] & 0x0F) != 0x0F && (t.p[i] & 0xF0) != 0xF0)
                ++i;
            if (i >= to)
                return false;
            ++i;
            e.ints.push_back(0);
        }
        else if (b >= 32 && b <= 246)
        {
            e.ints.push_back((int32_t)b - 139);
            ++i;
        }
        else if (b >= 247 && b <= 254)
        {
            if (i + 1 >= to)
                return false;
            const int32_t w = (int32_t)(b - (b <= 250 ? 247 : 251)) * 256 + t.p[i + 1] + 108;
            e.ints.push_back(b <= 250 ? w : -w);
            i += 2;
        }
        else
        {
            return false;
        }
        e.raw.insert(e.raw.end(), t.p + start, t.p + i);
    }
    return e.raw.empty();
}

const Entry* find_op(const std::vector<Entry>& d, int op)
{
    for (const Entry& e : d)
        if (e.op == op)
            return &e;
    return nullptr;
}

// A DICT written again with the operators in `values` given those whole
// numbers, each as five bytes, so its size does not depend on them.
std::vector<uint8_t> write_dict(const std::vector<Entry>& d, const std::map<int, std::vector<int32_t>>& values)
{
    std::vector<uint8_t> out;
    for (const Entry& e : d)
    {
        auto it = values.find(e.op);
        if (it == values.end())
        {
            out.insert(out.end(), e.raw.begin(), e.raw.end());
        }
        else
        {
            for (int32_t v : it->second)
            {
                put8(out, 29);
                put32(out, (uint32_t)v);
            }
        }
        if (e.op >= 1200)
        {
            put8(out, 12);
            put8(out, (uint32_t)(e.op - 1200));
        }
        else
        {
            put8(out, (uint32_t)e.op);
        }
    }
    return out;
}

// How long a charset is: one SID a glyph after .notdef, in one of three forms.
bool charset_length(const Bytes& t, size_t at, uint32_t glyphs, size_t& len)
{
    if (!t.has(at, 1))
        return false;
    const uint32_t format = t.p[at];
    if (format == 0)
    {
        len = 1 + 2 * (size_t)(glyphs - 1);
        return t.has(at, len);
    }
    if (format != 1 && format != 2)
        return false;
    size_t i = at + 1;
    for (uint32_t covered = 1; covered < glyphs;)
    {
        const size_t n = format == 1 ? 3 : 4;
        if (!t.has(i, n))
            return false;
        covered += 1 + (format == 1 ? t.p[i + 2] : be16(t.p + i + 2));
        i += n;
    }
    len = i - at;
    return true;
}

bool encoding_length(const Bytes& t, size_t at, size_t& len)
{
    if (!t.has(at, 2))
        return false;
    const uint32_t format = t.p[at] & 0x7F;
    if (format > 1)
        return false;
    size_t i = at + 2 + (size_t)t.p[at + 1] * (format == 0 ? 1 : 2);
    if (t.p[at] & 0x80)
    {
        if (!t.has(i, 1))
            return false;
        i += 1 + 3 * (size_t)t.p[i];
    }
    len = i - at;
    return t.has(at, len);
}

bool fdselect_length(const Bytes& t, size_t at, uint32_t glyphs, size_t& len)
{
    if (!t.has(at, 1))
        return false;
    if (t.p[at] == 0)
        len = 1 + (size_t)glyphs;
    else if (t.p[at] == 3 && t.has(at, 3))
        len = 1 + 2 + 3 * (size_t)be16(t.p + at + 1) + 2;
    else
        return false;
    return t.has(at, len);
}

// A Private DICT and its local subroutines, to be put down again.
struct Private
{
    std::vector<Entry> dict;
    Bytes              subrs;   // the whole INDEX, as it was
};

bool read_private(const Bytes& t, const Entry* e, Private& p)
{
    if (!e || e->ints.size() != 2 || e->ints[0] < 0 || e->ints[1] < 0 ||
        !t.has((size_t)e->ints[1], (size_t)e->ints[0]))
        return false;
    const size_t at = (size_t)e->ints[1];
    if (!read_dict(t, at, at + (size_t)e->ints[0], p.dict))
        return false;
    if (const Entry* s = find_op(p.dict, 19))
    {
        Index ix;
        if (s->ints.size() != 1 || s->ints[0] < 0 || !read_index(t, at + (size_t)s->ints[0], ix))
            return false;
        p.subrs.p = t.p + ix.begin;
        p.subrs.n = ix.end - ix.begin;
    }
    return true;
}

// Writes the Private DICT at `out`'s end, its Subrs straight after it, and
// says where the DICT starts and how long it is.
void write_private(std::vector<uint8_t>& out, const Private& p, int32_t& at, int32_t& size)
{
    std::map<int, std::vector<int32_t>> v;
    if (p.subrs.p)
        v[19] = { 0 };
    std::vector<uint8_t> d = write_dict(p.dict, v);
    if (p.subrs.p)
    {
        v[19] = { (int32_t)d.size() };   // the Subrs follow the DICT
        d = write_dict(p.dict, v);
    }
    at = (int32_t)out.size();
    size = (int32_t)d.size();
    out.insert(out.end(), d.begin(), d.end());
    if (p.subrs.p)
        out.insert(out.end(), p.subrs.p, p.subrs.p + p.subrs.n);
}

bool write_cff(const Bytes& t, uint32_t glyphs, const std::vector<bool>& keep, std::vector<uint8_t>& out,
               std::string& error)
{
    error = "a CFF table DIL cannot read";
    if (!t.has(0, 4))
        return false;
    const size_t header = t.p[2];
    Index names, tops, strings, gsubrs;
    if (!read_index(t, header, names) || !read_index(t, names.end, tops) || tops.items.size() != 1 ||
        !read_index(t, tops.end, strings) || !read_index(t, strings.end, gsubrs))
        return false;
    std::vector<Entry> top;
    if (!read_dict(t, tops.items[0].first, tops.items[0].second, top))
        return false;
    if (const Entry* type = find_op(top, 1206))
        if (type->ints.size() != 1 || type->ints[0] != 2)
            return false;

    // The outlines, every one not kept a bare endchar.
    const Entry* cs = find_op(top, 17);
    Index chars;
    if (!cs || cs->ints.size() != 1 || !read_index(t, (size_t)cs->ints[0], chars) || chars.items.size() != glyphs)
        return false;
    std::vector<std::vector<uint8_t>> outlines(glyphs);
    for (uint32_t g = 0; g < glyphs; ++g)
        if (keep[g])
            outlines[g].assign(t.p + chars.items[g].first, t.p + chars.items[g].second);
        else
            outlines[g] = { 14 };
    std::vector<uint8_t> new_chars;
    write_index(new_chars, outlines);

    // What the top DICT points at, put down again after it.
    Bytes charset, encoding, fdselect;
    const Entry* e = find_op(top, 15);
    if (e && (e->ints.size() != 1 || e->ints[0] < 0))
        return false;
    if (e && e->ints[0] > 2)
    {
        charset.p = t.p + e->ints[0];
        if (!charset_length(t, (size_t)e->ints[0], glyphs, charset.n))
            return false;
    }
    e = find_op(top, 16);
    if (e && (e->ints.size() != 1 || e->ints[0] < 0))
        return false;
    if (e && e->ints[0] > 1)
    {
        encoding.p = t.p + e->ints[0];
        if (!encoding_length(t, (size_t)e->ints[0], encoding.n))
            return false;
    }
    const bool cid = find_op(top, 1230) != nullptr;
    std::vector<std::vector<Entry>> fds;
    std::vector<Private> privates;
    if (cid)
    {
        e = find_op(top, 1237);
        if (!e || e->ints.size() != 1 || e->ints[0] < 0)
            return false;
        fdselect.p = t.p + e->ints[0];
        if (!fdselect_length(t, (size_t)e->ints[0], glyphs, fdselect.n))
            return false;
        e = find_op(top, 1236);
        Index fdarray;
        if (!e || e->ints.size() != 1 || e->ints[0] < 0 || !read_index(t, (size_t)e->ints[0], fdarray))
            return false;
        for (const auto& item : fdarray.items)
        {
            fds.emplace_back();
            Private p;
            if (!read_dict(t, item.first, item.second, fds.back()) || !read_private(t, find_op(fds.back(), 18), p))
                return false;
            privates.push_back(p);
        }
    }
    else
    {
        Private p;
        if (!read_private(t, find_op(top, 18), p))
            return false;
        privates.push_back(p);
    }

    // The top DICT's size does not depend on the offsets it is given, so it is
    // written once to measure and once more with them.
    std::map<int, std::vector<int32_t>> v;
    for (int op : { 15, 16, 17, 1236, 1237 })
        if (const Entry* x = find_op(top, op))
            v[op] = std::vector<int32_t>(x->ints.size(), 0);
    if (!cid)
        v[18] = { 0, 0 };
    if (charset.p == nullptr && v.count(15))
        v.erase(15);   // a predefined charset keeps its number
    if (encoding.p == nullptr && v.count(16))
        v.erase(16);
    const size_t top_size = write_dict(top, v).size();

    std::vector<uint8_t> head(t.p, t.p + header);
    head.insert(head.end(), t.p + names.begin, t.p + names.end);
    const size_t after_top = head.size() + 2 + 1 + 2 * 4 + top_size;   // a one-item INDEX, offsets of 4
    std::vector<uint8_t> body;   // everything after the top DICT INDEX, from `after_top`
    body.insert(body.end(), t.p + strings.begin, t.p + strings.end);
    body.insert(body.end(), t.p + gsubrs.begin, t.p + gsubrs.end);
    auto place = [&](const Bytes& b) {
        const int32_t at = (int32_t)(after_top + body.size());
        body.insert(body.end(), b.p, b.p + b.n);
        return at;
    };
    if (charset.p)
        v[15] = { place(charset) };
    if (encoding.p)
        v[16] = { place(encoding) };
    if (fdselect.p)
        v[1237] = { place(fdselect) };
    v[17] = { (int32_t)(after_top + body.size()) };
    body.insert(body.end(), new_chars.begin(), new_chars.end());

    // The Private DICTs (and their Subrs), then for a CID font the FDArray
    // that points at them.
    std::vector<std::pair<int32_t, int32_t>> placed;
    for (const Private& p : privates)
    {
        std::vector<uint8_t> blob;
        int32_t at, size;
        write_private(blob, p, at, size);
        placed.push_back({ (int32_t)(after_top + body.size()) + at, size });
        body.insert(body.end(), blob.begin(), blob.end());
    }
    if (cid)
    {
        std::vector<std::vector<uint8_t>> dicts;
        for (size_t i = 0; i < fds.size(); ++i)
            dicts.push_back(write_dict(fds[i], { { 18, { placed[i].second, placed[i].first } } }));
        v[1236] = { (int32_t)(after_top + body.size()) };
        std::vector<uint8_t> fdarray;
        write_index(fdarray, dicts);
        body.insert(body.end(), fdarray.begin(), fdarray.end());
    }
    else
    {
        v[18] = { placed[0].second, placed[0].first };
    }

    const std::vector<uint8_t> top_dict = write_dict(top, v);
    if (top_dict.size() != top_size)
        return false;
    out = head;
    put16(out, 1);
    put8(out, 4);
    put32(out, 1);
    put32(out, 1 + (uint32_t)top_dict.size());
    out.insert(out.end(), top_dict.begin(), top_dict.end());
    if (out.size() != after_top)
        return false;
    out.insert(out.end(), body.begin(), body.end());
    error.clear();
    return true;
}

//-----------------------------------------------------------------------------
// The font file
//-----------------------------------------------------------------------------

uint32_t checksum(const std::vector<uint8_t>& v, size_t at, size_t len)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < len; i += 4)
    {
        uint32_t w = 0;
        for (size_t k = 0; k < 4; ++k)
            w = w << 8 | (i + k < len ? v[at + i + k] : 0);
        sum += w;
    }
    return sum;
}

std::vector<uint8_t> write_font(uint32_t version, const std::map<std::string, std::vector<uint8_t>>& tables)
{
    const uint32_t n = (uint32_t)tables.size();
    uint32_t pow2 = 1, log2 = 0;
    while (pow2 * 2 <= n)
    {
        pow2 *= 2;
        ++log2;
    }
    std::vector<uint8_t> out;
    put32(out, version);
    put16(out, n);
    put16(out, pow2 * 16);
    put16(out, log2);
    put16(out, n * 16 - pow2 * 16);
    size_t at = 12 + 16 * (size_t)n;
    size_t head_at = 0;
    std::vector<uint8_t> data;
    for (const auto& t : tables)   // a std::map: sorted by tag, as the directory must be
    {
        out.insert(out.end(), t.first.begin(), t.first.end());
        std::vector<uint8_t> body = t.second;
        if (t.first == "head")
        {
            set32(body, 8, 0);   // checkSumAdjustment, worked out below
            head_at = at;
        }
        put32(out, checksum(body, 0, body.size()));
        put32(out, (uint32_t)at);
        put32(out, (uint32_t)body.size());
        data.insert(data.end(), body.begin(), body.end());
        while (data.size() % 4)
            data.push_back(0);
        at = 12 + 16 * (size_t)n + data.size();
    }
    out.insert(out.end(), data.begin(), data.end());
    if (head_at)
        set32(out, head_at + 8, 0xB1B0AFBAu - checksum(out, 0, out.size()));
    return out;
}

bool read_file(const std::string& path, std::vector<uint8_t>& out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

} // namespace

void glyphs_written(const std::string& s, std::set<uint32_t>& out, std::vector<std::string>* unknown)
{
    int line = 1;
    for (size_t i = 0; i < s.size(); ++i)
    {
        const unsigned char c = (unsigned char)s[i];
        if (c == '\n')
        {
            ++line;
            continue;
        }
        if (c >= 0x80)
        {
            // UTF-8; a byte that starts no sequence is passed over.
            const int n = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : -1;
            if (n < 0 || i + (size_t)n >= s.size())
                continue;
            uint32_t cp = c & (0x3F >> n);
            for (int k = 1; k <= n; ++k)
                cp = cp << 6 | ((unsigned char)s[i + (size_t)k] & 0x3F);
            if (is_char(cp))
                out.insert(cp);
            i += (size_t)n;
            continue;
        }
        if (c == '\\' && i + 1 < s.size() && (s[i + 1] == 'u' || s[i + 1] == 'U'))
        {
            size_t used = 0;
            uint32_t cp;
            if (s[i + 1] == 'u' && i + 2 < s.size() && s[i + 2] == '{')
                cp = read_hex(s, i + 3, 8, used);
            else
                cp = read_hex(s, i + 2, s[i + 1] == 'u' ? 4 : 8, used);
            // A surrogate pair, written as two escapes.
            if (cp >= 0xD800 && cp <= 0xDBFF && used == 4 && s.compare(i + 6, 2, "\\u") == 0)
            {
                size_t used2 = 0;
                const uint32_t lo = read_hex(s, i + 8, 4, used2);
                if (used2 == 4 && lo >= 0xDC00 && lo <= 0xDFFF)
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            }
            if (used && is_char(cp))
                out.insert(cp);
            continue;
        }
        if (c == '&' && i + 2 < s.size() && s[i + 1] == '#')
        {
            const bool hex = s[i + 2] == 'x' || s[i + 2] == 'X';
            const size_t from = i + (hex ? 3 : 2);
            size_t to = from;
            while (to < s.size() && (hex ? hex_value(s[to]) >= 0 : (s[to] >= '0' && s[to] <= '9')))
                ++to;
            if (to > from && to < s.size() && s[to] == ';' && to - from <= 8)
            {
                const uint32_t cp = (uint32_t)strtoul(s.substr(from, to - from).c_str(), nullptr, hex ? 16 : 10);
                if (is_char(cp))
                    out.insert(cp);
            }
            continue;
        }
        for (const char* name : { "fromCharCode(", "fromCodePoint(" })
        {
            const size_t n = strlen(name);
            if (s.compare(i, n, name) != 0)
                continue;
            size_t close = i + n;
            int depth = 1;
            while (close < s.size() && depth > 0)
            {
                if (s[close] == '(')
                    ++depth;
                else if (s[close] == ')')
                    --depth;
                if (depth > 0)
                    ++close;
            }
            std::stringstream args(s.substr(i + n, close - (i + n)));
            std::string a;
            bool all = true;
            while (std::getline(args, a, ','))
            {
                uint32_t cp;
                if (number_literal(a, cp) && is_char(cp))
                    out.insert(cp);
                else
                    all = false;
            }
            if (!all && unknown)
                unknown->push_back("line " + std::to_string(line));
        }
    }
}

void glyphs_always_kept(std::set<uint32_t>& out)
{
    for (uint32_t cp = 0x20; cp <= 0x7E; ++cp)
        out.insert(cp);
    out.insert(0xA0);
}

bool subset_font(const std::vector<uint8_t>& data, const std::set<uint32_t>& chars, std::vector<uint8_t>& out,
                 int& kept, int& total, std::string& error, bool ligatures)
{
    kept = total = 0;
    if (data.size() < 12)
    {
        error = "not a font";
        return false;
    }
    const uint32_t version = be32(data.data());
    if (version == 0x74746366)   // 'ttcf'
    {
        error = "a font collection (.ttc) cannot be cut down; name one of its fonts as its own file";
        return false;
    }
    if (version != 0x00010000 && version != 0x4F54544F && version != 0x74727565)   // 1.0, 'OTTO', 'true'
    {
        error = "not a TrueType or OpenType font";
        return false;
    }
    Font f;
    const uint32_t n = be16(data.data() + 4);
    if (data.size() < 12 + 16 * (size_t)n)
    {
        error = "a font whose table directory is cut short";
        return false;
    }
    for (uint32_t i = 0; i < n; ++i)
    {
        const uint8_t* r = data.data() + 12 + 16 * i;
        const uint32_t off = be32(r + 8), len = be32(r + 12);
        if (off > data.size() || len > data.size() - off)
        {
            error = "a font table outside the file";
            return false;
        }
        f.tables[std::string((const char*)r, 4)] = Bytes{ data.data() + off, len };
    }
    if (f.get("CFF2").p)
    {
        error = "a variable CFF2 font cannot be cut down";
        return false;
    }
    const Bytes maxp = f.get("maxp"), head = f.get("head"), cmap = f.get("cmap");
    if (!maxp.has(4, 2) || !head.has(50, 2))
    {
        error = "a font without its head or maxp";
        return false;
    }
    const uint32_t glyphs = be16(maxp.p + 4);
    Bytes sub;
    int format = 0;
    if (!find_cmap(cmap, sub, format))
    {
        error = "a font with no Unicode cmap DIL can read (format 4 or 12)";
        return false;
    }

    // The glyphs to keep: .notdef, and one for each character the font has.
    std::vector<bool> keep(glyphs, false);
    if (glyphs)
        keep[0] = true;
    // ...and each one's other case: a label shown in capitals (a Label's
    // font.capitalization, toUpperCase()) draws "AÇÃO" from the "ação" the
    // source wrote (dilc review 2026-10-28b). dil_case.h is the runtime's own
    // mapping, so what is kept is what the app can ask for.
    std::set<uint32_t> cased = chars;
    for (uint32_t cp : chars)
    {
        cased.insert(dil::ucase::to_upper(cp));
        cased.insert(dil::ucase::to_lower(cp));
    }
    std::vector<std::pair<uint32_t, uint32_t>> map;
    for (uint32_t cp : cased)
    {
        const uint32_t g = glyph_of(sub, format, cp);
        if (g > 0 && g < glyphs)
        {
            keep[g] = true;
            map.push_back({ cp, g });
        }
    }
    // ...and, for a font drawn by ligature, what shaping can put in their
    // place (close_gsub()). Only when asked: Font Awesome names every icon by
    // a ligature of ASCII letters, which every cut keeps, so the closure kept
    // all 1399 of its icons (65 KB -> 975 KB, 2026-10-28).
    if (ligatures)
        close_gsub(f.get("GSUB"), glyphs, keep);

    std::map<std::string, std::vector<uint8_t>> tables;
    // What DIL reads, stb_truetype and HarfBuzz included; the rest (hinting,
    // DSIG, vertical metrics...) is left behind, and GSUB and GDEF with it
    // unless the cut keeps ligatures.
    for (const char* tag : { "head", "hhea", "hmtx", "maxp", "name", "OS/2", "kern", "GPOS", "GSUB", "GDEF", "meta" })
    {
        if (!ligatures && (std::string(tag) == "GSUB" || std::string(tag) == "GDEF"))
            continue;
        const Bytes b = f.get(tag);
        if (b.p)
            tables[tag].assign(b.p, b.p + b.n);
    }
    tables["cmap"] = write_cmap(map);
    const Bytes post = f.get("post");
    if (post.has(0, 32))
    {
        // Format 3: the metrics without a name for every glyph.
        tables["post"].assign(post.p, post.p + 32);
        set32(tables["post"], 0, 0x00030000);
    }

    const Bytes cff = f.get("CFF ");
    if (cff.p)
    {
        if (!write_cff(cff, glyphs, keep, tables["CFF "], error))
            return false;
    }
    else
    {
        const Bytes glyf = f.get("glyf"), loca = f.get("loca");
        const bool long_loca = be16(head.p + 50) != 0;
        if (!glyf.p || !loca.p)
        {
            error = "a font with neither CFF nor glyf outlines";
            return false;
        }
        if (!close_composites(glyf, loca, long_loca, glyphs, keep, error))
            return false;
        bool new_long = false;
        if (!write_glyf(glyf, loca, long_loca, glyphs, keep, tables["glyf"], tables["loca"], new_long, error))
            return false;
        set16(tables["head"], 50, new_long ? 1 : 0);
    }
    if (tables.count("kern"))
        tables["kern"] = write_kern(f.get("kern"), keep);

    for (uint32_t g = 0; g < glyphs; ++g)
        kept += keep[g] ? 1 : 0;
    total = (int)glyphs;
    out = write_font(version, tables);
    return true;
}

int subset_font_main(const std::string& in, const std::string& out_path, const std::string& list, bool ligatures)
{
    std::vector<uint8_t> font;
    if (!read_file(in, font))
    {
        std::cerr << "dilc: --subset-font: cannot read " << in << "\n";
        return 1;
    }
    std::ifstream l(list);
    if (!l)
    {
        std::cerr << "dilc: --subset-font: cannot read " << list << "\n";
        return 1;
    }
    std::set<uint32_t> chars;
    glyphs_always_kept(chars);
    std::string path;
    while (std::getline(l, path))
    {
        if (!path.empty() && path.back() == '\r')
            path.pop_back();
        if (path.empty())
            continue;
        std::vector<uint8_t> text;
        if (!read_file(path, text))
        {
            std::cerr << "dilc: --subset-font: cannot read " << path << "\n";
            return 1;
        }
        std::vector<std::string> unknown;
        glyphs_written(std::string(text.begin(), text.end()), chars, &unknown);
        for (const std::string& where : unknown)
            std::cerr << path << ": " << where << ": warning: String.fromCharCode() of a value that is not "
                      << "written out; a GLYPHS font keeps only the characters the sources write, so write "
                      << "this one somewhere too\n";
    }

    std::vector<uint8_t> cut;
    std::string error;
    int kept = 0, total = 0;
    if (!subset_font(font, chars, cut, kept, total, error, ligatures))
    {
        std::cerr << "dilc: --subset-font: " << in << ": " << error << "\n";
        return 1;
    }
    // Written only when it changes, so what packs it does not run again.
    std::vector<uint8_t> old;
    if (!read_file(out_path, old) || old != cut)
    {
        std::ofstream o(out_path, std::ios::binary | std::ios::trunc);
        o.write((const char*)cut.data(), (std::streamsize)cut.size());
        if (!o)
        {
            std::cerr << "dilc: --subset-font: cannot write " << out_path << "\n";
            return 1;
        }
    }
    std::cout << "dilc: " << in << ": " << kept << " of " << total << " glyphs, " << font.size() / 1024
              << " KB -> " << cut.size() / 1024 << " KB\n";
    return 0;
}

} // namespace dilc
