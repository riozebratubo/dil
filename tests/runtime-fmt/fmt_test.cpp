// dil::fmt (dil/runtime/dil_fmt.h): `{}` in order and by number, the parts
// after a ':', what a place that cannot be filled leaves, and that a plain
// `{}` writes a value as the .dil's "{value}" does.
#include "fmt_probe.dil.h"

#include "dil/runtime/dil_fmt.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cstdint>
#include <string>
#include <string_view>

using dil::fmt;
using dil::test::Screen;

namespace {
enum class Mood : int { Calm = 0, Loud = 7 };
}

DIL_TEST(Fmt, values_in_order)
{
    COMPARE(fmt("{} of {}", 3, 12), std::string("3 of 12"));
    COMPARE(fmt("no places"), std::string("no places"));
    COMPARE(fmt(""), std::string());
    COMPARE(fmt("{}{}{}", 1, 2, 3), std::string("123"));
    COMPARE(fmt("{}", true), std::string("true"));
    COMPARE(fmt("{}", false), std::string("false"));
    COMPARE(fmt("{}", 'x'), std::string("x"));
    COMPARE(fmt("{}", Mood::Loud), std::string("7"));
}

DIL_TEST(Fmt, text_of_every_kind)
{
    const std::string      s  = "string";
    const std::string_view sv = "view";
    const char*            p  = "pointer";
    const char*            none = nullptr;
    char                   arr[] = "array";
    COMPARE(fmt("{} {} {} {} {} {}|", s, sv, p, "literal", arr, none),
            std::string("string view pointer literal array |"));
}

DIL_TEST(Fmt, whole_numbers_of_every_width)
{
    COMPARE(fmt("{}", (int8_t)-5), std::string("-5"));
    COMPARE(fmt("{}", (uint8_t)200), std::string("200"));
    COMPARE(fmt("{}", (int64_t)-9223372036854775807LL - 1), std::string("-9223372036854775808"));
    COMPARE(fmt("{}", (uint64_t)18446744073709551615ULL), std::string("18446744073709551615"));
    COMPARE(fmt("{}", (size_t)42), std::string("42"));
    COMPARE(fmt("{}", 123456789L), std::string("123456789"));
}

DIL_TEST(Fmt, by_number)
{
    COMPARE(fmt("{1}, {0}", "Ada", "Lovelace"), std::string("Lovelace, Ada"));
    COMPARE(fmt("{0} {0} {1}", "a", "b"), std::string("a a b"));
    // A plain one after a numbered one goes on from where the plain ones were.
    COMPARE(fmt("{1} {} {}", "a", "b"), std::string("b a b"));
}

DIL_TEST(Fmt, reals)
{
    COMPARE(fmt("{}", 1.5), std::string("1.5"));
    COMPARE(fmt("{}", 3.0), std::string("3"));
    COMPARE(fmt("{}", 0.1 + 0.2), std::string("0.30000000000000004"));
    COMPARE(fmt("{}", 0.1f), std::string("0.1"));
    COMPARE(fmt("{:.2}", 0.1 + 0.2), std::string("0.30"));
    COMPARE(fmt("{:.0}", 2.6), std::string("3"));
    COMPARE(fmt("{:.1} MB", 12.54), std::string("12.5 MB"));
    COMPARE(fmt("{:.2e}", 1500.0), std::string("1.50e+03"));
    COMPARE(fmt("{:8.2}|", 3.14159), std::string("    3.14|"));
    // A whole number where a real is written.
    COMPARE(fmt("{:.1}", 4), std::string("4.0"));
}

DIL_TEST(Fmt, width_and_side)
{
    COMPARE(fmt("{:5}|", 42), std::string("   42|"));
    COMPARE(fmt("{:5}|", "ab"), std::string("ab   |"));
    COMPARE(fmt("{:<5}|", 42), std::string("42   |"));
    COMPARE(fmt("{:>5}|", "ab"), std::string("   ab|"));
    COMPARE(fmt("{:^6}|", "ab"), std::string("  ab  |"));
    COMPARE(fmt("{:^5}|", "ab"), std::string(" ab  |"));
    COMPARE(fmt("{:2}|", "longer"), std::string("longer|"));   // never cuts
    COMPARE(fmt("{:02}:{:02}", 3, 7), std::string("03:07"));
    COMPARE(fmt("{:05}", -42), std::string("-0042"));
    COMPARE(fmt("{:06.1}", 2.5), std::string("0002.5"));
    COMPARE(fmt("{:5}|", true), std::string("true |"));
}

DIL_TEST(Fmt, text_is_counted_and_cut_in_characters)
{
    // é is two bytes, one character.
    COMPARE(fmt("{:5}|", "caf\xC3\xA9"), std::string("caf\xC3\xA9 |"));
    COMPARE(fmt("{:.3}", "caf\xC3\xA9"), std::string("caf"));
    COMPARE(fmt("{:.4}", "caf\xC3\xA9s"), std::string("caf\xC3\xA9"));
    COMPARE(fmt("{:.9}", "short"), std::string("short"));
    COMPARE(fmt("{:6.2}|", "abcdef"), std::string("ab    |"));
}

DIL_TEST(Fmt, hexadecimal)
{
    COMPARE(fmt("{:x}", 255), std::string("ff"));
    COMPARE(fmt("{:X}", 255), std::string("FF"));
    COMPARE(fmt("{:08x}", 0xBEEFu), std::string("0000beef"));
    COMPARE(fmt("{:x}", -255), std::string("-ff"));
    COMPARE(fmt("{:x}", (uint64_t)0xFFFFFFFFFFFFFFFFULL), std::string("ffffffffffffffff"));
}

DIL_TEST(Fmt, braces)
{
    COMPARE(fmt("{{}}"), std::string("{}"));
    COMPARE(fmt("{{{}}}", 1), std::string("{1}"));
    COMPARE(fmt("a } b"), std::string("a } b"));
}

DIL_TEST(Fmt, a_place_that_cannot_be_filled_stays_as_written)
{
    COMPARE(fmt("{} {}", 1), std::string("1 {}"));           // no such value
    COMPARE(fmt("{3}", 1), std::string("{3}"));
    COMPARE(fmt("{:q}", 1), std::string("{:q}"));            // not a spec
    COMPARE(fmt("{:x}", "text"), std::string("{:x}"));       // not for text
    COMPARE(fmt("{:x}", 1.5), std::string("{:x}"));
    COMPARE(fmt("{:e}", 3), std::string("{:e}"));
    COMPARE(fmt("{:.}", 1.5), std::string("{:.}"));
    COMPARE(fmt("open {", 1), std::string("open {"));        // never closed
    COMPARE(fmt("{ {}", 1), std::string("{ 1"));
    COMPARE(fmt("{name}", 1), std::string("{name}"));        // a .dil's, not this
}

DIL_TEST(Fmt, appended)
{
    std::string line = "path: ";
    dil::fmt_to(line, "{} ({} bytes)", "a.txt", 12);
    dil::fmt_to(line, "\n");
    COMPARE(line, std::string("path: a.txt (12 bytes)\n"));
}

DIL_TEST(Fmt, a_plain_place_writes_what_the_dil_writes)
{
    Screen<ui::FmtProbe> s;
    struct Case
    {
        int         n;
        double      r;
        bool        b;
        const char* text;
    };
    const Case cases[] = {
        { 0, 0.0, false, "" },
        { -7, 1.5, true, "x" },
        { 2147483647, 0.1 + 0.2, true, "caf\xC3\xA9" },
        { 1234567, 1234567.0, false, "a b" },
        { 3, 1e21, true, "big" },
        { 3, 1.5e-7, true, "small" },
        { 3, -0.0, true, "zero" },
        { 3, 123456789012345680000.0, true, "wide" },
        { 3, 0.00005, false, "low" },
    };
    for (const Case& k : cases)
    {
        s->set_n(k.n);
        s->set_r(k.r);
        s->set_b(k.b);
        s->set_s(k.text);
        s.frame();
        COMPARE(fmt("{} {} {} {}", k.n, k.r, k.b, k.text), s->line());
    }
}
