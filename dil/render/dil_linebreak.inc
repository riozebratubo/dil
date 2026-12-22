// DIL - the Unicode Line Breaking Algorithm (UAX #14). See dil_linebreak.h.
// Compiled as part of dil_font.cpp, which includes this file at its end.
//
// Rule by rule, in the order UAX #14 gives them, for each place between two
// characters: the first rule that matches decides. LB9 is taken as the
// standard says -- a combining mark or ZWJ after anything but BK, CR, LF, NL,
// SP and ZW belongs to the character before it, and every later rule sees that
// character in its place -- so the rules work on "units": a character and the
// marks attached to it. A mark attached to nothing is AL (LB10).
#include "dil/render/dil_linebreak.h"

#include "dil/render/dil_linebreak_tables.h"

#include <vector>

namespace dil {
namespace linebreak {

namespace {

uint16_t props(char32_t c)
{
    using tables::kRanges;
    const uint32_t key = (uint32_t)c << 11 | 0x7FF;
    size_t lo = 0, hi = sizeof kRanges / sizeof kRanges[0];
    // The last range starting at or before c.
    while (lo + 1 < hi)
    {
        const size_t mid = (lo + hi) / 2;
        if (kRanges[mid] <= key)
            lo = mid;
        else
            hi = mid;
    }
    return (uint16_t)(kRanges[lo] & 0x7FF);
}

bool in(Class c, std::initializer_list<Class> set)
{
    for (Class s : set)
        if (c == s)
            return true;
    return false;
}

struct Text
{
    const char32_t*      cp;
    size_t               n;
    std::vector<uint8_t> cls, fl;
    std::vector<size_t>  base;   // the unit each character belongs to (LB9)

    // The unit's class as the rules after LB9 see it: a mark attached to
    // nothing is AL (LB10).
    Class eff(size_t i) const
    {
        const Class c = (Class)cls[base[i]];
        return c == CM || c == ZWJ ? AL : c;
    }
    uint8_t flags(size_t i) const { return fl[base[i]]; }
    bool    ea(size_t i) const { return (flags(i) & kEastAsian) != 0; }
    bool    dotted(size_t i) const { return cp[base[i]] == 0x25CC; }

    // The unit before the one holding i: the start of it, or n for none (sot).
    size_t before(size_t i) const
    {
        const size_t b = base[i];
        return b == 0 ? n : base[b - 1];
    }
    // The first unit after the one starting at i, or n (eot).
    size_t after(size_t i) const
    {
        size_t j = i + 1;
        while (j < n && base[j] == base[i])
            ++j;
        return j;
    }
    // Walking back over SP units from the unit holding i: the first that is not one.
    size_t skip_sp_back(size_t i) const
    {
        size_t j = base[i];
        while (j != n && eff(j) == SP)
            j = before(j);
        return j;
    }
};

// Whether a line may break between t.cp[i - 1] and t.cp[i] (0 < i < n).
uint8_t decide(const Text& t, size_t i)
{
    const size_t n       = t.n;
    const Class  prev_raw = (Class)t.cls[i - 1];
    const Class  cur_raw  = (Class)t.cls[i];

    // LB4, LB5: after a hard line break, a must.
    if (prev_raw == BK)
        return kMandatory;
    if (prev_raw == CR && cur_raw == LF)
        return kNone;
    if (prev_raw == CR || prev_raw == LF || prev_raw == NL)
        return kMandatory;
    // LB6: not before one.
    if (in(cur_raw, { BK, CR, LF, NL }))
        return kNone;
    // LB7: not before spaces or ZW.
    if (cur_raw == SP || cur_raw == ZW)
        return kNone;
    // LB8: after ZW, and the spaces after it.
    {
        size_t j = i - 1;
        while (j > 0 && t.cls[j] == SP)
            --j;
        if (t.cls[j] == ZW)
            return kAllowed;
    }
    // LB8a: not after ZWJ.
    if (prev_raw == ZWJ)
        return kNone;
    // LB9: a mark belongs to what it follows.
    if (t.base[i] != i)
        return kNone;

    const size_t pu = t.base[i - 1];   // the unit before
    const Class  A  = t.eff(pu);
    const Class  B  = t.eff(i);

    // LB11, LB12, LB12a: word joiners and glue.
    if (A == WJ || B == WJ)
        return kNone;
    if (A == GL)
        return kNone;
    if (B == GL && !in(A, { SP, BA, HY, HH }))
        return kNone;
    // LB13.
    if (in(B, { CL, CP, EX, SY }))
        return kNone;
    // LB14: OP SP* x
    const size_t x = t.skip_sp_back(pu);   // the first unit before that is no space
    const Class  X = x == n ? SP : t.eff(x);
    if (x != n && X == OP)
        return kNone;
    // LB15a: an opening quotation mark at the start of something, then spaces.
    if (x != n && X == QU && (t.flags(x) & kPi))
    {
        const size_t w = t.before(x);
        if (w == n || in(t.eff(w), { BK, CR, LF, NL, OP, QU, GL, SP, ZW }))
            return kNone;
    }
    // LB15b: a closing quotation mark before the end of something.
    if (B == QU && (t.flags(i) & kPf))
    {
        const size_t nx = t.after(i);
        if (nx == n || in(t.eff(nx), { SP, GL, WJ, CL, QU, CP, EX, IS, SY, BK, CR, LF, NL, ZW }))
            return kNone;
    }
    // LB15c, LB15d: a space before IS NU breaks; otherwise not before IS.
    if (A == SP && B == IS)
    {
        const size_t nx = t.after(i);
        if (nx != n && t.eff(nx) == NU)
            return kAllowed;
    }
    if (B == IS)
        return kNone;
    // LB16, LB17.
    if (x != n && (X == CL || X == CP) && B == NS)
        return kNone;
    if (x != n && X == B2 && B == B2)
        return kNone;
    // LB18: after spaces.
    if (A == SP)
        return kAllowed;
    // LB19: not around quotation marks that are not opening (before) or
    // closing (after) ones.
    if (B == QU && !(t.flags(i) & kPi))
        return kNone;
    if (A == QU && !(t.flags(pu) & kPf))
        return kNone;
    // LB19a: nor round any quotation mark outside East Asian text.
    if (B == QU)
    {
        if (!t.ea(pu))
            return kNone;
        const size_t nx = t.after(i);
        if (nx == n || !t.ea(nx))
            return kNone;
    }
    if (A == QU)
    {
        if (!t.ea(i))
            return kNone;
        const size_t w = t.before(pu);
        if (w == n || !t.ea(w))
            return kNone;
    }
    // LB20: round contingent breaks.
    if (A == CB || B == CB)
        return kAllowed;
    // LB20a: not after a hyphen that starts a word.
    if ((A == HY || A == HH) && (B == AL || B == HL))
    {
        const size_t w = t.before(pu);
        if (w == n || in(t.eff(w), { BK, CR, LF, NL, SP, ZW, CB, GL }))
            return kNone;
    }
    // LB21.
    if (in(B, { BA, HH, HY, NS }) || A == BB)
        return kNone;
    // LB21a: not after a Hebrew letter and a hyphen.
    if ((A == HY || A == HH) && B != HL)
    {
        const size_t w = t.before(pu);
        if (w != n && t.eff(w) == HL)
            return kNone;
    }
    // LB21b.
    if (A == SY && B == HL)
        return kNone;
    // LB22.
    if (B == IN)
        return kNone;
    // LB23, LB23a, LB24: letters, numbers, prefixes and postfixes.
    if ((in(A, { AL, HL }) && B == NU) || (A == NU && in(B, { AL, HL })))
        return kNone;
    if ((A == PR && in(B, { ID, EB, EM })) || (in(A, { ID, EB, EM }) && B == PO))
        return kNone;
    if ((in(A, { PR, PO }) && in(B, { AL, HL })) || (in(A, { AL, HL }) && in(B, { PR, PO })))
        return kNone;
    // LB25: numbers.
    if (in(A, { PR, PO }))
    {
        if (B == NU)
            return kNone;
        if (B == OP || B == HY)
        {
            const size_t nx = t.after(i);
            if (nx != n && t.eff(nx) == NU)
                return kNone;
        }
    }
    if ((A == OP || A == HY || A == IS) && B == NU)
        return kNone;
    {
        // Whether the units from w back are NU (NU | SY | IS)*: a run of those
        // three with a number in it.
        auto number_before = [&](size_t w) {
            for (; w != n && in(t.eff(w), { NU, SY, IS }); w = t.before(w))
                if (t.eff(w) == NU)
                    return true;
            return false;
        };
        // NU (NU | SY | IS)* x (NU | SY | IS | CL | CP)
        if (in(B, { NU, SY, IS, CL, CP }) && number_before(pu))
            return kNone;
        // NU (NU | SY | IS)* (CL | CP)? x (PO | PR)
        if (in(B, { PO, PR }))
        {
            size_t w = pu;
            if (in(t.eff(w), { CL, CP }))
                w = t.before(w);
            if (number_before(w))
                return kNone;
        }
    }
    // LB26, LB27: Korean syllable blocks.
    if ((A == JL && in(B, { JL, JV, H2, H3 })) || (in(A, { JV, H2 }) && in(B, { JV, JT })) ||
        (in(A, { JT, H3 }) && B == JT))
        return kNone;
    if ((in(A, { JL, JV, JT, H2, H3 }) && B == PO) || (A == PR && in(B, { JL, JV, JT, H2, H3 })))
        return kNone;
    // LB28.
    if (in(A, { AL, HL }) && in(B, { AL, HL }))
        return kNone;
    // LB28a: Brahmic orthographic syllables.
    {
        const bool a_base = in(A, { AK, AS }) || t.dotted(pu);
        const bool b_base = in(B, { AK, AS }) || t.dotted(i);
        if (A == AP && b_base)
            return kNone;
        if (a_base && in(B, { VF, VI }))
            return kNone;
        if (A == VI && (B == AK || t.dotted(i)))
        {
            const size_t w = t.before(pu);
            if (w != n && (in(t.eff(w), { AK, AS }) || t.dotted(w)))
                return kNone;
        }
        if (a_base && b_base)
        {
            const size_t nx = t.after(i);
            if (nx != n && t.eff(nx) == VF)
                return kNone;
        }
    }
    // LB29.
    if (A == IS && in(B, { AL, HL }))
        return kNone;
    // LB30: not between a letter or number and an opening or closing
    // parenthesis that is not East Asian.
    if (in(A, { AL, HL, NU }) && B == OP && !t.ea(i))
        return kNone;
    if (A == CP && !t.ea(pu) && in(B, { AL, HL, NU }))
        return kNone;
    // LB30a: regional indicators in pairs.
    if (A == RI && B == RI)
    {
        size_t count = 0;
        for (size_t w = pu; w != n && t.eff(w) == RI; w = t.before(w))
            ++count;
        if (count % 2 == 1)
            return kNone;
    }
    // LB30b: emoji modifiers.
    if (B == EM && (A == EB || (t.flags(pu) & kPictUnassigned)))
        return kNone;
    // LB31.
    return kAllowed;
}

} // namespace

Class   class_of(char32_t c) { return (Class)(props(c) & 0x3F); }
uint8_t flags_of(char32_t c) { return (uint8_t)(props(c) >> 6); }

void breaks(const char32_t* cp, size_t n, uint8_t* out)
{
    if (n == 0)
    {
        out[0] = kMandatory;
        return;
    }
    Text t;
    t.cp = cp;
    t.n  = n;
    t.cls.resize(n);
    t.fl.resize(n);
    t.base.resize(n);
    for (size_t i = 0; i < n; ++i)
    {
        const uint16_t p = props(cp[i]);
        t.cls[i]         = (uint8_t)(p & 0x3F);
        t.fl[i]          = (uint8_t)(p >> 6);
        t.base[i]        = i;
        // LB9: a mark or ZWJ after anything but these joins what is before it.
        if (i > 0 && (t.cls[i] == CM || t.cls[i] == ZWJ))
        {
            const Class b = (Class)t.cls[t.base[i - 1]];
            if (!in(b, { BK, CR, LF, NL, SP, ZW }))
                t.base[i] = t.base[i - 1];
        }
    }
    out[0] = kNone;
    for (size_t i = 1; i < n; ++i)
        out[i] = decide(t, i);
    out[n] = kMandatory;
}

} // namespace linebreak
} // namespace dil
