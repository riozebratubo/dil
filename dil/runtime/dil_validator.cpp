// DIL device runtime: IntValidator, DoubleValidator, and the matcher behind
// RegularExpressionValidator.
//
// The number validators answer Acceptable (a number, in range), Intermediate
// (more typing or editing can still make it one) or Invalid (it cannot). ASCII
// digits, '.' for the point, no group separators.

#include "dil/runtime/dil.h"

#include <math.h>
#include <stdlib.h>

#include <algorithm>

namespace dil {
namespace {

bool digit(char32_t c)
{
    return c >= U'0' && c <= U'9';
}

// Whole digits in the written form of a bound's magnitude.
int whole_digits(double bound)
{
    int n = 1;
    for (double m = fabs(bound); m >= 10.0 && n < 400; m /= 10.0)
        ++n;
    return n;
}

// A sign no number of the range can carry.
bool sign_unusable(char32_t sign, double bottom, double top)
{
    return (sign == U'-' && bottom >= 0) || (sign == U'+' && top < 0);
}

} // namespace

Validator::State IntValidator::validate(const std::u32string& s) const
{
    if (s.empty())
        return Intermediate;
    const bool signed_ = s[0] == U'+' || s[0] == U'-';
    if (signed_ && sign_unusable(s[0], bottom, top))
        return Invalid;

    long long value = 0;
    for (size_t i = signed_ ? 1 : 0; i < s.size(); ++i)
    {
        if (!digit(s[i]))
            return Invalid;
        value = std::min(value * 10 + (long long)(s[i] - U'0'), 100000000000LL);
    }
    const int typed = (int)s.size() - (signed_ ? 1 : 0);
    if (typed == 0)
        return Intermediate;
    const bool negative = s[0] == U'-';
    if (negative)
        value = -value;
    if (value >= bottom && value <= top)
        return Acceptable;
    // More digits only take a negative further under, and nothing longer than
    // the bounds comes back down from past them. Otherwise it may still grow,
    // or be given its sign last.
    if (negative && value < bottom)
        return Invalid;
    if (value > std::max(fabs((double)bottom), fabs((double)top)) &&
        typed > std::max(whole_digits(bottom), whole_digits(top)))
        return Invalid;
    return Intermediate;
}

Validator::State DoubleValidator::validate(const std::u32string& s) const
{
    if (s.empty())
        return Intermediate;

    // [sign] digits [. digits] [e [sign] digits], any part of which may still
    // be missing.
    std::string ascii;
    size_t      i = 0;
    const auto  take = [&] { ascii += (char)s[i++]; };
    const auto  at   = [&](char32_t c) { return i < s.size() && s[i] == c; };
    const auto  run  = [&] {
        int n = 0;
        for (; i < s.size() && digit(s[i]); ++n)
            take();
        return n;
    };

    if (at(U'+') || at(U'-'))
    {
        if (sign_unusable(s[0], bottom, top))
            return Invalid;
        take();
    }
    int significant = 0;
    for (; i < s.size() && digit(s[i]); take())
        if (significant > 0 || s[i] != U'0')
            ++significant;
    const bool leading = i > 0 && digit(s[i - 1]);
    int        behind  = 0;
    if (at(U'.'))
    {
        take();
        behind = run();
        if (behind > decimals)
            return Invalid;
    }
    bool unfinished = !leading && behind == 0;   // no digit in the number itself
    if (notation == Notation::Scientific && (at(U'e') || at(U'E')))
    {
        take();
        if (at(U'+') || at(U'-'))
            take();
        if (run() == 0)
            unfinished = true;
    }
    if (i != s.size())
        return Invalid;
    if (unfinished)
        return Intermediate;

    const double value = strtod(ascii.c_str(), nullptr);
    if (value >= bottom && value <= top)
        return Acceptable;
    // Without an exponent to move the point, too many whole digits for either
    // bound stays too many.
    if (notation == Notation::Standard && significant > std::max(whole_digits(bottom), whole_digits(top)))
        return Invalid;
    return Intermediate;
}

Validator::State regex_state(const RegexProgram& p, const std::u32string& s)
{
    if (!p.insts || p.count <= 0)
        return Validator::Acceptable;

    std::vector<uint16_t> cur, next, stack;
    std::vector<uint32_t> mark((size_t)p.count, 0);
    uint32_t              gen = 1;

    // Every state reachable from `pc` without consuming anything, that does
    // consume or matches, into `set`: once each for this step.
    auto add = [&](std::vector<uint16_t>& set, uint16_t pc) {
        stack.push_back(pc);
        while (!stack.empty())
        {
            const uint16_t q = stack.back();
            stack.pop_back();
            if (q >= (uint16_t)p.count || mark[q] == gen)
                continue;
            mark[q] = gen;
            const RegexProgram::Inst& in = p.insts[q];
            if (in.op == RegexProgram::Jump)
            {
                stack.push_back(in.a);
            }
            else if (in.op == RegexProgram::Split)
            {
                stack.push_back(in.b);
                stack.push_back(in.a);
            }
            else
            {
                set.push_back(q);
            }
        }
    };

    add(cur, 0);
    for (char32_t ch : s)
    {
        ++gen;
        next.clear();
        for (uint16_t q : cur)
        {
            const RegexProgram::Inst& in = p.insts[q];
            bool                      ok = false;
            if (in.op == RegexProgram::Any)
            {
                ok = ch != '\n';
            }
            else if (in.op == RegexProgram::Class)
            {
                bool hit = false;
                for (int r = 0; r < (int)in.b && !hit; ++r)
                {
                    const char32_t lo = p.ranges[2 * ((size_t)in.a + (size_t)r)];
                    const char32_t hi = p.ranges[2 * ((size_t)in.a + (size_t)r) + 1];
                    hit = ch >= lo && ch <= hi;
                }
                ok = in.neg ? !hit : hit;
            }
            if (ok)
                add(next, (uint16_t)(q + 1));
        }
        cur.swap(next);
        if (cur.empty())
            return Validator::Invalid;
    }

    for (uint16_t q : cur)
        if (p.insts[q].op == RegexProgram::Match)
            return Validator::Acceptable;
    return Validator::Intermediate;
}

} // namespace dil
