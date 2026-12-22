// NFC and NFD -- see dil_normalize.h. UAX #15: full canonical decomposition,
// canonical ordering of the combining marks, then (for NFC) canonical
// composition, Hangul by arithmetic.

#include "dil/runtime/dil_normalize.h"
#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_normalize_tables.h"
#include "dil/runtime/dil_unicode.h"

#include <algorithm>

namespace dil {
namespace uni {
namespace {

constexpr uint32_t SBase = 0xAC00, LBase = 0x1100, VBase = 0x1161, TBase = 0x11A7;
constexpr uint32_t LCount = 19, VCount = 21, TCount = 28, NCount = VCount * TCount, SCount = LCount * NCount;

uint32_t d_cp(uint64_t r) { return (uint32_t)((r >> 42) & 0x1FFFFF); }
uint32_t d_a(uint64_t r) { return (uint32_t)((r >> 21) & 0x1FFFFF); }
uint32_t d_b(uint64_t r) { return (uint32_t)(r & 0x1FFFFF); }

int find_decomp(uint32_t c)
{
    int lo = 0, hi = kDecompCount - 1;
    while (lo <= hi)
    {
        const int mid = (lo + hi) / 2;
        const uint32_t v = d_cp(kDecomp[mid]);
        if (v == c)
            return mid;
        if (v < c)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

void decompose(uint32_t c, std::vector<uint32_t>& out)
{
    if (c >= SBase && c < SBase + SCount)
    {
        const uint32_t s = c - SBase;
        out.push_back(LBase + s / NCount);
        out.push_back(VBase + (s % NCount) / TCount);
        if (s % TCount)
            out.push_back(TBase + s % TCount);
        return;
    }
    const int at = find_decomp(c);
    if (at < 0)
    {
        out.push_back(c);
        return;
    }
    decompose(d_a(kDecomp[at]), out);
    if (const uint32_t b = d_b(kDecomp[at]))
        decompose(b, out);
}

// Stable reordering of each run of non-starters by combining class.
void order(std::vector<uint32_t>& v)
{
    size_t i = 0;
    while (i < v.size())
    {
        if (combining_class(v[i]) == 0)
        {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < v.size() && combining_class(v[j]) != 0)
            ++j;
        std::stable_sort(v.begin() + (ptrdiff_t)i, v.begin() + (ptrdiff_t)j,
                         [](uint32_t a, uint32_t b) { return combining_class(a) < combining_class(b); });
        i = j;
    }
}

// The primary composite of (a, b), or 0.
uint32_t compose_pair(uint32_t a, uint32_t b)
{
    if (a >= LBase && a < LBase + LCount && b >= VBase && b < VBase + VCount)
        return SBase + ((a - LBase) * VCount + (b - VBase)) * TCount;
    if (a >= SBase && a < SBase + SCount && (a - SBase) % TCount == 0 && b > TBase && b < TBase + TCount)
        return a + (b - TBase);
    int lo = 0, hi = kComposeCount - 1;
    while (lo <= hi)
    {
        const int      mid = (lo + hi) / 2;
        const uint64_t r   = kDecomp[kCompose[mid]];
        const uint32_t x = d_a(r), y = d_b(r);
        if (x == a && y == b)
            return d_cp(r);
        if (x < a || (x == a && y < b))
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return 0;
}

void compose(std::vector<uint32_t>& v)
{
    if (v.empty())
        return;
    size_t   starter = 0;
    bool     have    = combining_class(v[0]) == 0;
    int      last_cc = have ? 0 : 256;
    size_t   out     = 1;
    for (size_t i = 1; i < v.size(); ++i)
    {
        const uint32_t c  = v[i];
        const int      cc = combining_class(c);
        if (have && (last_cc < cc || (last_cc == 0 && out == starter + 1)))
        {
            if (const uint32_t comp = compose_pair(v[starter], c))
            {
                v[starter] = comp;
                continue;   // c is gone; the last class stays what it was
            }
        }
        if (cc == 0)
        {
            starter = out;
            have    = true;
            last_cc = 0;
        }
        else
            last_cc = cc;
        v[out++] = c;
    }
    v.resize(out);
}

void to_cps(const std::string& s, std::vector<uint32_t>& out)
{
    size_t i = 0;
    while (i < s.size())
        out.push_back(decode(s, i));
}

bool is_hangul_syllable(uint32_t c) { return c >= SBase && c < SBase + SCount; }

// True when normalizing `s` would give `s` back, byte for byte; false when it
// might not, and the whole algorithm has to run. Most text is in NFC already,
// and for it this is one decode and a few table lookups per character instead
// of a decomposition, a reordering, a composition and an encoding.
//
// It answers false for anything the full path would rewrite on the way:
// bytes that are not the shortest UTF-8 for what they decode to (decode()
// makes U+FFFD of them, or an overlong form that is encoded back shorter).
// For NFD, a character with a decomposition, or a mark out of canonical order.
// For NFC -- the composition's own rules, run without composing anything:
// - a starter with a decomposition must be one that composes back to itself
//   (a primary composite: "é", not a singleton like U+212B ANGSTROM SIGN);
// - a starter must not compose with the starter right before it (an LV
//   syllable and a trailing jamo, a Tamil vowel's two halves);
// - marks must be in canonical order and have no decomposition, must not
//   follow a starter that has one (its own marks would be reordered in among
//   them), and none may compose with the starter it reaches unblocked.
bool already_normal(const std::string& s, Form f)
{
    uint32_t starter       = 0;
    bool     have_starter  = false;
    bool     starter_split = false;   // the starter has a decomposition
    int      last_cc       = 0;
    size_t   i             = 0;
    while (i < s.size())
    {
        const size_t   at = i;
        const uint32_t c  = decode(s, i);
        const size_t   n  = i - at;
        const size_t   shortest = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (n != shortest || (c == 0xFFFD && s.compare(at, 3, "\xEF\xBF\xBD") != 0))
            return false;
        if (c < 0xC0)
        {
            // Nothing below U+00C0 decomposes, combines, or composes as the
            // second of a pair.
            starter       = c;
            have_starter  = true;
            starter_split = false;
            last_cc       = 0;
            continue;
        }

        const int  cc    = combining_class(c);
        const int  at_d  = is_hangul_syllable(c) ? -2 : find_decomp(c);
        const bool split = at_d != -1;

        if (f == Form::NFD)
        {
            if (split || (cc != 0 && last_cc > cc))
                return false;
            last_cc = cc;
            continue;
        }

        if (cc == 0)
        {
            if (at_d >= 0 && compose_pair(d_a(kDecomp[at_d]), d_b(kDecomp[at_d])) != c)
                return false;
            // What meets the starter before it is the head of this one's full
            // decomposition, not this one: U+16D69 U+16D68 is U+16D63 U+16D67
            // U+16D67 U+16D67 decomposed, and the first U+16D67 joins the
            // U+16D69 again.
            uint32_t head = c;
            if (at_d == -2)
                head = LBase + (c - SBase) / NCount;
            else
                for (int k = at_d; k >= 0; k = find_decomp(head))
                    head = d_a(kDecomp[k]);
            if (have_starter && last_cc == 0 && compose_pair(starter, head) != 0)
                return false;
            starter       = c;
            have_starter  = true;
            starter_split = split;
            last_cc       = 0;
            continue;
        }

        if (split || last_cc > cc)
            return false;
        if (have_starter && (starter_split || (last_cc < cc && compose_pair(starter, c) != 0)))
            return false;
        last_cc = cc;
    }
    return true;
}

} // namespace

uint8_t combining_class(uint32_t c)
{
    if (c < 0x300)
        return 0;
    int lo = 0, hi = kCccCount - 1;
    while (lo <= hi)
    {
        const int      mid = (lo + hi) / 2;
        const uint32_t v   = kCcc[mid] >> 8;
        if (v == c)
            return (uint8_t)(kCcc[mid] & 0xFF);
        if (v < c)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return 0;
}

void nfd(std::vector<uint32_t>& cps)
{
    std::vector<uint32_t> out;
    out.reserve(cps.size() + 4);
    for (uint32_t c : cps)
        decompose(c, out);
    order(out);
    cps.swap(out);
}

bool parse_form(const std::string& name, Form& f)
{
    if (name == "NFC")
        f = Form::NFC;
    else if (name == "NFD")
        f = Form::NFD;
    else
        return false;
    return true;
}

std::string normalize(const std::string& s, Form f)
{
    // ASCII is in every normal form already.
    bool ascii = true;
    for (unsigned char c : s)
        if (c >= 0x80)
        {
            ascii = false;
            break;
        }
    if (ascii || already_normal(s, f))
        return s;
    std::vector<uint32_t> cps;
    to_cps(s, cps);
    nfd(cps);
    if (f == Form::NFC)
        compose(cps);
    std::string out;
    out.reserve(s.size());
    for (uint32_t c : cps)
        encode(c, out);
    return out;
}

} // namespace uni

std::string str_normalize(const std::string& s, const std::string& form)
{
    uni::Form f = uni::Form::NFC;
    uni::parse_form(form, f);   // dilc refuses a literal it is not; a computed one falls back to NFC
    return uni::normalize(s, f);
}

} // namespace dil
