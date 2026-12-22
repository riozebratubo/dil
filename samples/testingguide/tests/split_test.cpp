// Step 1 and 2 of docs/TESTING.md: the business layer on its own. No screen, no
// database, no DIL runtime -- this executable links split.cpp, dil_test and
// dil_test_base, and starts in a few milliseconds.

#include "dil/test/dil_test.h"

#include "split.h"

// ---- step 1: one test ---------------------------------------------------------

DIL_TEST(Split, even_split)
{
    const split::Split s = split::compute({ 1200, 2, 10 });   // 12.00, two people, 10 %
    COMPARE(s.tip_cents, 120);
    COMPARE(s.total_cents, 1320);
    COMPARE(s.shares.size(), 2u);
    COMPARE(s.shares[0], 660);
    COMPARE(s.shares[1], 660);
}

// ---- step 2: more checks, rows, a helper --------------------------------------

DIL_TEST(Split, uneven_split_hands_out_the_odd_cents)
{
    const split::Split s = split::compute({ 1000, 3, 10 });   // 11.00 between three
    COMPARE(s.total_cents, 1100);
    // A vector compares element by element, and prints whole when it fails.
    COMPARE(s.shares, (std::vector<int64_t>{ 367, 367, 366 }));
}

DIL_TEST(Split, shares_always_add_up)
{
    for (int people = 1; people <= 12; ++people)
        for (int tip = 0; tip <= 30; tip += 5)
        {
            const split::Split s = split::compute({ 9999, people, tip });
            int64_t sum = 0;
            for (int64_t share : s.shares)
                sum += share;
            // EXPECT_ carries on, so one run reports every combination that is off.
            EXPECT_COMPARE(sum, s.total_cents);
            EXPECT_LE(s.shares.front() - s.shares.back(), 1);
        }
}

DIL_TEST(Split, zero_people_counts_as_one)
{
    const split::Split s = split::compute({ 500, 0, 0 });
    COMPARE(s.shares.size(), 1u);
    COMPARE(s.shares[0], 500);
}

struct ParseRow
{
    const char* tag;
    const char* text;
    bool        ok;
    int64_t     cents;
};

DIL_TEST_ROWS(Split, parse_amount, ParseRow,
              { "whole", "12", true, 1200 },
              { "one decimal", "12.5", true, 1250 },
              { "two decimals", "12.50", true, 1250 },
              { "comma", "12,50", true, 1250 },
              { "spaces", "  7.05 ", true, 705 },
              { "cents only", ".99", true, 99 },
              { "empty", "", false, 0 },
              { "blank", "   ", false, 0 },
              { "three decimals", "1.234", false, 0 },
              { "two separators", "1.2.3", false, 0 },
              { "negative", "-5", false, 0 },
              { "letters", "12abc", false, 0 },
              { "separator only", ".", false, 0 })
{
    int64_t cents = -1;
    COMPARE(split::parse_amount(row.text, cents), row.ok);
    if (row.ok)
        COMPARE(cents, row.cents);
}

struct FormatRow
{
    const char* tag;
    int64_t     cents;
    const char* want;
};

DIL_TEST_ROWS(Split, format_cents, FormatRow,
              { "zero", 0, "0.00" },
              { "cents", 5, "0.05" },
              { "dimes", 50, "0.50" },
              { "whole", 1200, "12.00" },
              { "negative", -705, "-7.05" })
{
    COMPARE(split::format_cents(row.cents), row.want);
}

DIL_TEST(Split, share_text)
{
    COMPARE(split::share_text("12", 2, 10), "6.60 each");
    COMPARE(split::share_text("10", 3, 10), "3.67 for 2, 3.66 for 1");
    COMPARE(split::share_text("abc", 2, 10), "");
    COMPARE(split::share_text("12", 0, 10), "");
}

// ---- printing a type of the app's own -------------------------------------------

// show() -- what a failing COMPARE prints -- finds this by argument-dependent
// lookup, so it lives in the type's own namespace.
namespace split {
std::string dil_show(const Split& s)
{
    return "Split{tip " + format_cents(s.tip_cents) + ", total " + format_cents(s.total_cents) + ", shares " +
           dil::test::show(s.shares) + "}";
}
} // namespace split

DIL_TEST(Split, a_message_that_says_what_it_was)
{
    const split::Split s = split::compute({ 999, 2, 0 });
    VERIFY2(s.shares.front() - s.shares.back() <= 1, "uneven: " + dil::test::show(s));
    COMPARE(dil::test::show(s), "Split{tip 0.00, total 9.99, shares [500, 499]}");
}

// ---- a fixture ----------------------------------------------------------------

// A fixture is for state that every test of a group starts from; init() runs
// before each test and cleanup() after it, even after a failure.
struct BigBill : dil::test::Fixture
{
    split::Bill bill;
    void init() override { bill = { 123456, 7, 15 }; }
};

DIL_TEST_F(BigBill, tip_rounds_half_up)
{
    // 1234.56 * 15 % = 185.184 -> 185.18
    COMPARE(split::compute(bill).tip_cents, 18518);
}

DIL_TEST_F(BigBill, every_share_is_within_a_cent)
{
    const split::Split s = split::compute(bill);
    COMPARE_LE(s.shares.front() - s.shares.back(), 1);
    COMPARE_GE(s.shares.back(), s.total_cents / 7);
}

// ---- a benchmark --------------------------------------------------------------

DIL_BENCH(Split, compute_many)
{
    int64_t sink = 0;
    DIL_BENCH_LOOP
    {
        for (int i = 1; i <= 100; ++i)
            sink += split::compute({ 1000 + i, i % 9 + 1, 10 }).total_cents;
    }
    VERIFY(sink > 0);
}
