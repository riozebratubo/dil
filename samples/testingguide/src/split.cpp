#include "split.h"

namespace split {

bool parse_amount(const std::string& text, int64_t& cents)
{
    size_t b = 0, e = text.size();
    while (b < e && text[b] == ' ')
        ++b;
    while (e > b && text[e - 1] == ' ')
        --e;
    if (b == e)
        return false;

    int64_t whole = 0, frac = 0;
    int     frac_digits = -1;   // -1: no separator seen yet
    bool    any_digit = false;
    for (size_t i = b; i < e; ++i)
    {
        const char ch = text[i];
        if (ch == '.' || ch == ',')
        {
            if (frac_digits >= 0)
                return false;   // a second separator
            frac_digits = 0;
        }
        else if (ch >= '0' && ch <= '9')
        {
            any_digit = true;
            if (frac_digits < 0)
            {
                if (whole > 1000000000000LL)
                    return false;   // more money than anyone splits
                whole = whole * 10 + (ch - '0');
            }
            else
            {
                if (++frac_digits > 2)
                    return false;
                frac = frac * 10 + (ch - '0');
            }
        }
        else
            return false;
    }
    if (!any_digit)
        return false;
    if (frac_digits == 1)
        frac *= 10;   // "12.5" is 12.50
    cents = whole * 100 + frac;
    return true;
}

std::string format_cents(int64_t cents)
{
    const bool neg = cents < 0;
    if (neg)
        cents = -cents;
    std::string out = std::to_string(cents / 100) + ".";
    const int64_t c = cents % 100;
    if (c < 10)
        out += '0';
    out += std::to_string(c);
    return neg ? "-" + out : out;
}

Split compute(const Bill& b)
{
    Split s;
    const int people = b.people < 1 ? 1 : b.people;
    s.tip_cents   = (b.cents * b.tip_percent + 50) / 100;   // half up
    s.total_cents = b.cents + s.tip_cents;
    const int64_t base = s.total_cents / people;
    const int64_t rest = s.total_cents % people;
    s.shares.assign((size_t)people, base);
    for (int64_t i = 0; i < rest; ++i)
        s.shares[(size_t)i] += 1;
    return s;
}

std::string share_text(const std::string& amount, int people, int tip_percent)
{
    int64_t cents = 0;
    if (people < 1 || !parse_amount(amount, cents))
        return std::string();
    const Split s = compute(Bill{ cents, people, tip_percent });
    if (s.shares.front() == s.shares.back())
        return format_cents(s.shares.front()) + " each";
    int more = 0;
    while (more < people && s.shares[(size_t)more] == s.shares.front())
        ++more;
    return format_cents(s.shares.front()) + " for " + std::to_string(more) + ", " +
           format_cents(s.shares.back()) + " for " + std::to_string(people - more);
}

} // namespace split
