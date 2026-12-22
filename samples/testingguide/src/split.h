#pragma once

// Splitter's arithmetic -- the part of the app with no screen and no database,
// so the first thing docs/TESTING.md tests. Money is whole cents (int64_t)
// everywhere: a bill split in floating point drifts by a cent sooner or later.

#include <cstdint>
#include <string>
#include <vector>

namespace split {

// "12", "12.5", "12.50" and "12,50" are 1200, 1250, 1250 and 1250 cents.
// Leading and trailing spaces are allowed; anything else -- an empty string,
// a sign, three decimals, a second separator, letters -- is false.
bool parse_amount(const std::string& text, int64_t& cents);

// 1234 -> "12.34", 5 -> "0.05".
std::string format_cents(int64_t cents);

struct Bill
{
    int64_t cents       = 0;
    int     people      = 1;
    int     tip_percent = 0;
};

struct Split
{
    int64_t              tip_cents   = 0;
    int64_t              total_cents = 0;
    std::vector<int64_t> shares;   // one per person, largest first; they add up to total_cents
};

// The tip rounds half up to the cent; whatever does not divide evenly goes,
// a cent each, to the first people in `shares`. people < 1 is treated as 1.
Split compute(const Bill& b);

// What the screen shows: "6.60 each", or "3.67 for 1, 3.66 for 2" when the
// shares differ. "" when `amount` is not an amount or people < 1.
std::string share_text(const std::string& amount, int people, int tip_percent);

} // namespace split
