// dil::text (dil/runtime/dil_text.h): whitespace, case, looking, pieces,
// numbers, bytes, code points and, on Windows, UTF-16.
#include "text_probe.dil.h"

#include "dil/runtime/dil_text.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <clocale>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace dil::text;
using dil::test::Screen;

namespace {
using Strings = std::vector<std::string>;
}

DIL_TEST(Text, whitespace_off_the_ends)
{
    COMPARE(trimmed("  a b \t\r\n"), std::string("a b"));
    COMPARE(trimmed(""), std::string());
    COMPARE(trimmed(" \t "), std::string());
    COMPARE(trimmed("x"), std::string("x"));
    // The no-break space and an em space are whitespace too.
    COMPARE(trimmed("\xC2\xA0" "caf\xC3\xA9" "\xE2\x80\x83"), std::string("caf\xC3\xA9"));
    const std::string kept = "  view  ";
    COMPARE(std::string(trim_view(kept)), std::string("view"));
    COMPARE(simplified("  a \t\n b   c "), std::string("a b c"));
    COMPARE(simplified(""), std::string());
}

DIL_TEST(Text, case_of_letters)
{
    COMPARE(lower("\xC3\x89" "COLE"), std::string("\xC3\xA9" "cole"));
    COMPARE(upper("stra\xC3\x9F" "e"), std::string("STRASSE"));
    COMPARE(lower_ascii("\xC3\x89" "COLE.JPG"), std::string("\xC3\x89" "cole.jpg"));
    VERIFY(equals_ci("Hello", "hELLO"));
    VERIFY(equals_ci("", ""));
    VERIFY(!equals_ci("Hello", "Hello!"));
    VERIFY(!equals_ci("Hello", "Hellp"));
    VERIFY(equals_ci("\xC3\x89" "cole", "\xC3\xA9" "COLE"));
    VERIFY(starts_with_ci("Content-Type: x", "content-type"));
    VERIFY(!starts_with_ci("Con", "content"));
}

DIL_TEST(Text, the_same_as_a_dil_writes)
{
    Screen<ui::TextProbe> s;
    for (const char* t : { "  Mixed Case  ", "\xC3\x89" "cole", "", "already" })
    {
        s->set_s(t);
        s.frame();
        COMPARE(trimmed(t), s->trimmed());
        COMPARE(lower(t), s->lowered());
        COMPARE(upper(t), s->uppered());
    }
}

DIL_TEST(Text, looking)
{
    VERIFY(starts_with("http://x", "http://"));
    VERIFY(!starts_with("ht", "http://"));
    VERIFY(starts_with("abc", ""));
    VERIFY(ends_with("photo.jpeg", ".jpeg"));
    VERIFY(!ends_with("g", ".jpeg"));
    VERIFY(contains("needle in hay", "in"));
    VERIFY(!contains("needle", "hay"));
    VERIFY(contains("a=b", '='));
    VERIFY(!contains("ab", '='));
}

DIL_TEST(Text, pieces)
{
    COMPARE(split("a,b,,c", ','), (Strings{ "a", "b", "", "c" }));
    COMPARE(split("a,b,,c", ',', true), (Strings{ "a", "b", "c" }));
    COMPARE(split("", ','), (Strings{ "" }));
    COMPARE(split("", ',', true), Strings{});
    COMPARE(split(",", ','), (Strings{ "", "" }));
    COMPARE(split("a::b::c", "::"), (Strings{ "a", "b", "c" }));
    COMPARE(split("abc", ""), (Strings{ "abc" }));
    const std::string kept = "k=v;x";
    const std::vector<std::string_view> views = split_views(kept, ';');
    COMPARE(views.size(), size_t(2));
    COMPARE(std::string(views[0]), std::string("k=v"));
    COMPARE(std::string(views[1]), std::string("x"));

    COMPARE(lines("one\r\ntwo\n\nfour\n"), (Strings{ "one", "two", "", "four" }));
    COMPARE(lines("no end"), (Strings{ "no end" }));
    COMPARE(lines(""), Strings{});

    COMPARE(join(Strings{ "a", "b", "c" }, ", "), std::string("a, b, c"));
    COMPARE(join(Strings{}, ", "), std::string());
    COMPARE(join(Strings{ "one" }, ", "), std::string("one"));
    COMPARE(join(views, "|"), std::string("k=v|x"));

    COMPARE(replaced("a\r\nb\r\n", "\r\n", "\n"), std::string("a\nb\n"));
    COMPARE(replaced("aaa", "a", "bb"), std::string("bbbbbb"));
    COMPARE(replaced("abc", "", "x"), std::string("abc"));
    COMPARE(replaced("abc", "z", "x"), std::string("abc"));
}

DIL_TEST(Text, whole_numbers_strictly)
{
    int64_t big = 7;
    VERIFY(to_int("42", big));
    COMPARE(big, int64_t(42));
    VERIFY(to_int("-9223372036854775808", big));
    COMPARE(big, INT64_MIN);
    VERIFY(to_int("+9223372036854775807", big));
    COMPARE(big, INT64_MAX);
    big = 7;
    VERIFY(!to_int("9223372036854775808", big));
    VERIFY(!to_int("", big));
    VERIFY(!to_int("-", big));
    VERIFY(!to_int(" 42", big));
    VERIFY(!to_int("42x", big));
    VERIFY(!to_int("4.2", big));
    COMPARE(big, int64_t(7));               // untouched

    int n = 0;
    VERIFY(to_int("-2147483648", n));
    COMPARE(n, INT32_MIN);
    VERIFY(!to_int("2147483648", n));
}

DIL_TEST(Text, numbers_leniently)
{
    bool ok = false;
    COMPARE(to_int("  42\n", &ok), 42);
    VERIFY(ok);
    COMPARE(to_int("forty", &ok), 0);
    VERIFY(!ok);
    COMPARE(to_int("99999999999", &ok), 0);
    VERIFY(!ok);
    COMPARE(to_long("99999999999"), int64_t(99999999999));
    COMPARE(to_uint("4294967295", &ok), 4294967295u);
    VERIFY(ok);
    COMPARE(to_uint("-1", &ok), 0u);
    VERIFY(!ok);
    COMPARE(to_ulong("18446744073709551615", &ok), UINT64_MAX);
    VERIFY(ok);
    COMPARE(to_ulong("18446744073709551616", &ok), uint64_t(0));
    VERIFY(!ok);

    COMPARE(to_double(" 1.5 ", &ok), 1.5);
    VERIFY(ok);
    COMPARE(to_double("-2e3", &ok), -2000.0);
    VERIFY(ok);
    for (const char* bad : { "", "1.5x", "inf", "nan", "0x10", "1,5" })
    {
        COMPARE(to_double(bad, &ok), 0.0);
        VERIFY(!ok);
    }
}

DIL_TEST(Text, numbers_as_text)
{
    COMPARE(number(0.5), std::string("0.5"));
    COMPARE(number(42), std::string("42"));
    COMPARE(number(-7LL), std::string("-7"));
    COMPARE(number(18446744073709551615ULL), std::string("18446744073709551615"));
    COMPARE(number(1e10), std::string("1e+10"));
    COMPARE(fixed(3.14159, 2), std::string("3.14"));
    COMPARE(fixed(2.0, 0), std::string("2"));
    COMPARE(fixed(-0.125, 3), std::string("-0.125"));
    COMPARE(fixed(1e70, 1).size(), size_t(73));          // longer than the buffer it starts with
}

// A process whose locale writes a decimal comma still reads and writes '.'.
DIL_TEST(Text, the_decimal_point_is_a_point_under_any_locale)
{
    const char* was = setlocale(LC_NUMERIC, nullptr);
    const std::string keep = was ? was : "C";
    bool set = false;
    for (const char* name : { "de-DE", "de_DE.UTF-8", "German_Germany.1252", "pt_BR.UTF-8", "fr_FR.UTF-8" })
        if (setlocale(LC_NUMERIC, name))
        {
            set = true;
            break;
        }
    if (set)
    {
        bool ok = false;
        COMPARE(to_double("1.5", &ok), 1.5);
        VERIFY(ok);
        COMPARE(number(0.5), std::string("0.5"));
        COMPARE(fixed(3.14159, 2), std::string("3.14"));
    }
    setlocale(LC_NUMERIC, keep.c_str());
}

DIL_TEST(Text, bytes_and_escapes)
{
    COMPARE(to_hex(std::string_view("\x00\x0a\xff", 3)), std::string("000aff"));
    COMPARE(to_hex(""), std::string());
    std::string bytes = "kept";
    VERIFY(from_hex("000AfF", bytes));
    COMPARE(bytes, std::string("\x00\x0a\xff", 3));
    bytes = "kept";
    VERIFY(!from_hex("abc", bytes));
    VERIFY(!from_hex("zz", bytes));
    COMPARE(bytes, std::string("kept"));
    COMPARE(html_escaped("<a href=\"x\">R&D</a>"),
            std::string("&lt;a href=&quot;x&quot;&gt;R&amp;D&lt;/a&gt;"));
}

DIL_TEST(Text, code_points)
{
    const std::string s = "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80";   // a, e-acute, euro, an emoji
    COMPARE(length_cp(s), size_t(4));
    size_t i = 0;
    COMPARE(next_cp(s, i), uint32_t('a'));
    COMPARE(next_cp(s, i), uint32_t(0xE9));
    COMPARE(next_cp(s, i), uint32_t(0x20AC));
    COMPARE(next_cp(s, i), uint32_t(0x1F600));
    COMPARE(i, s.size());
    // A byte that starts nothing, and a sequence cut short: U+FFFD, one byte on.
    const std::string bad = "\xFF" "a\xE2\x82";
    i = 0;
    COMPARE(next_cp(bad, i), uint32_t(0xFFFD));
    COMPARE(next_cp(bad, i), uint32_t('a'));
    COMPARE(next_cp(bad, i), uint32_t(0xFFFD));
    std::string out;
    for (const uint32_t cp : { 0x61u, 0xE9u, 0x20ACu, 0x1F600u })
        append_cp(out, cp);
    COMPARE(out, s);
    VERIFY(is_space(' ') && is_space(0xA0) && is_space(0x3000) && !is_space('a'));
    VERIFY(is_letter('a') && is_letter(0xE9) && is_letter(0x4E2D) && !is_letter('1') && !is_letter(' '));
}

#if defined(_WIN32)
DIL_TEST(Text, utf16_and_back)
{
    const std::string s = "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80";
    const std::wstring w = wide(s);
    COMPARE(w.size(), size_t(5));                        // the emoji is a surrogate pair
    VERIFY(w[0] == L'a' && w[1] == 0xE9 && w[2] == 0x20AC && w[3] == 0xD83D && w[4] == 0xDE00);
    COMPARE(utf8(w), s);
    VERIFY(wide("").empty());
    VERIFY(utf8(L"").empty());
    // A piece of a longer text, with no terminator of its own.
    COMPARE(utf8(std::wstring_view(L"abcdef").substr(1, 3)), std::string("bcd"));
}
#endif
