// Checks DIL's string runtime: dil::uni (case mapping against Python's Unicode
// 16.0, grapheme clusters against GraphemeBreakTest.txt) and every string
// function in dil_builtins.h. Built and run by strings-test.ps1.

#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_unicode.h"

#include <stdio.h>
#include <stdlib.h>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static int g_fail = 0;
static int g_pass = 0;

static void check(bool ok, const char* what, int line)
{
    if (ok)
        ++g_pass;
    else
    {
        ++g_fail;
        printf("FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

static void check_eq(const std::string& got, const std::string& want, const char* what, int line)
{
    if (got == want)
        ++g_pass;
    else
    {
        ++g_fail;
        printf("FAIL line %d: %s\n    got  \"%s\"\n    want \"%s\"\n", line, what, got.c_str(),
               want.c_str());
    }
}
#define EQ(a, b) check_eq((a), (b), #a, __LINE__)

static std::string utf8_of(const std::vector<uint32_t>& cps)
{
    std::string s;
    for (uint32_t c : cps)
        dil::uni::encode(c, s);
    return s;
}

static std::vector<uint32_t> hex_list(const std::string& s)
{
    std::vector<uint32_t> out;
    std::istringstream    in(s);
    std::string           w;
    while (in >> w)
        out.push_back((uint32_t)strtoul(w.c_str(), nullptr, 16));
    return out;
}

static void case_file(const char* path)
{
    std::ifstream f(path);
    if (!f)
    {
        printf("FAIL: cannot open %s\n", path);
        ++g_fail;
        return;
    }
    std::string line;
    int         bad = 0, n = 0;
    while (std::getline(f, line))
    {
        const size_t a = line.find(';');
        const size_t b = line.find(';', a + 1);
        const uint32_t cp = (uint32_t)strtoul(line.substr(0, a).c_str(), nullptr, 16);
        const std::string src  = utf8_of({ cp });
        const std::string up   = utf8_of(hex_list(line.substr(a + 1, b - a - 1)));
        const std::string lo   = utf8_of(hex_list(line.substr(b + 1)));
        ++n;
        if (dil::uni::upper(src) != up || dil::uni::lower(src) != lo)
        {
            if (++bad <= 20)
                printf("FAIL case U+%04X\n", cp);
        }
    }
    printf("case: %d code points, %d wrong\n", n, bad);
    if (bad)
        ++g_fail;
    else
        ++g_pass;
}

// GraphemeBreakTest.txt: "÷ 0020 × 0308 ÷ 0020 ÷" -- the number of clusters is
// the number of ÷ marks, less one.
static void grapheme_file(const char* path)
{
    std::ifstream f(path);
    if (!f)
    {
        printf("FAIL: cannot open %s\n", path);
        ++g_fail;
        return;
    }
    std::string line;
    int         bad = 0, n = 0;
    while (std::getline(f, line))
    {
        const size_t hash = line.find('#');
        if (hash != std::string::npos)
            line = line.substr(0, hash);
        if (line.find_first_not_of(" \t") == std::string::npos)
            continue;
        std::vector<uint32_t> cps;
        std::vector<size_t>   ends;   // code point counts at each ÷ after the first
        std::istringstream    in(line);
        std::string           w;
        bool                  first = true;
        while (in >> w)
        {
            if (w == "\xC3\xB7")   // ÷
            {
                if (!first)
                    ends.push_back(cps.size());
                first = false;
            }
            else if (w != "\xC3\x97")   // ×
                cps.push_back((uint32_t)strtoul(w.c_str(), nullptr, 16));
        }
        const std::string s = utf8_of(cps);
        // Where our clusters end, in code points.
        std::vector<size_t> got;
        for (size_t i = 0; i < s.size();)
        {
            i = dil::uni::grapheme_end(s, i);
            size_t cp = 0;
            for (size_t k = 0; k < i; ++k)
                if (((unsigned char)s[k] & 0xC0u) != 0x80u)
                    ++cp;
            got.push_back(cp);
        }
        ++n;
        if (got != ends || dil::uni::grapheme_count(s) != (int)ends.size())
        {
            if (++bad <= 20)
                printf("FAIL grapheme: %s\n", line.c_str());
        }
    }
    printf("graphemes: %d lines, %d wrong\n", n, bad);
    if (bad)
        ++g_fail;
    else
        ++g_pass;
}

int main(int argc, char** argv)
{
    using namespace dil;
    const std::string dir = argc > 1 ? argv[1] : ".";
    case_file((dir + "/case_expected.txt").c_str());
    grapheme_file((dir + "/ucd/GraphemeBreakTest.txt").c_str());

    // Case, whole strings.
    EQ(str_upper("Straße"), "STRASSE");
    EQ(str_upper("tschüß"), "TSCHÜSS");
    EQ(str_lower("ὈΔΥΣΣΕΎΣ"), "ὀδυσσεύς");
    EQ(str_lower("ΣΑΣ Σ"), "σας σ");
    EQ(str_upper("农历新年"), "农历新年");
    EQ(str_lower("İ"), "i\xCC\x87");
    EQ(str_upper("ﬁ"), "FI");

    // Counting.
    CHECK(str_length("😊𩸽") == 2);
    CHECK(str_character_count("") == 0);
    CHECK(str_character_count("hello") == 5);
    CHECK(str_character_count("あいうえお") == 5);
    CHECK(str_character_count("😊𩸽") == 2);
    CHECK(str_character_count("👍🏿") == 1);
    CHECK(str_character_count("パ") == 1);
    CHECK(str_character_count("👨‍👩‍👧‍👦") == 1);
    CHECK(str_character_count("🇦🇿🇿🇦") == 2);
    CHECK(str_character_count("🏴󠁧󠁢󠁥󠁮󠁧󠁿") == 1);
    CHECK(str_character_count("\r\n") == 1);
    CHECK(str_character_count("क्षि") == 1);

    // Trim.
    EQ(str_trim("  a b \t\n"), "a b");
    EQ(str_trim("\xC2\xA0x\xE3\x80\x80"), "x");
    EQ(str_trim_start("  ab  "), "ab  ");
    EQ(str_trim_end("  ab  "), "  ab");
    EQ(str_trim("   "), "");
    EQ(str_trim_end(""), "");

    // Cutting.
    EQ(str_substring("héllo", 1, 3), "él");
    EQ(str_substring("héllo", 3, 1), "él");
    EQ(str_substring("héllo", -2, 2), "hé");
    EQ(str_substring("héllo", 2), "llo");
    EQ(str_char_at("héllo", 1), "é");
    EQ(str_char_at("héllo", 9), "");
    EQ(str_at("héllo", -1), "o");
    CHECK(str_code_point_at("a😊", 1) == 0x1F60A);
    CHECK(str_code_point_at("a", 3) == -1);
    EQ(str_from_code_points({ 0x48, 0x1F60A, -5 }), "H😊\xEF\xBF\xBD");

    // Searching.
    CHECK(str_index_of("héllo héllo", "llo") == 2);
    CHECK(str_index_of("héllo héllo", "llo", 3) == 8);
    CHECK(str_index_of("abc", "z") == -1);
    CHECK(str_index_of("abc", "") == 0);
    CHECK(str_index_of("abc", "", 9) == 3);   // JavaScript clamps `from` to the length
    CHECK(str_last_index_of("héllo héllo", "llo") == 8);
    CHECK(str_last_index_of("héllo héllo", "llo", 7) == 2);
    CHECK(str_last_index_of("abc", "z") == -1);

    // Splitting and joining.
    {
        const std::vector<std::string> a = str_split("a,b,,c", ",");
        CHECK(a.size() == 4 && a[2].empty() && a[3] == "c");
        CHECK(str_split("", ",").size() == 1);
        CHECK(str_split("aé", "").size() == 2);
        CHECK(str_split("a,b,c", ",", 2).size() == 2);
        CHECK(str_split("a,b,c", ",", 0).empty());
        EQ(str_join(a, "|"), "a|b||c");
        EQ(str_join({}, "|"), "");
    }

    // Replacing.
    EQ(str_replace("a-b-c", "-", "+"), "a+b-c");
    EQ(str_replace_all("a-b-c", "-", "+"), "a+b+c");
    EQ(str_replace("aXb", "X", "[$&$&]"), "a[XX]b");
    EQ(str_replace("aXb", "X", "$`$'"), "aabb");
    EQ(str_replace("aXb", "X", "$$"), "a$b");
    EQ(str_replace_all("ab", "", "-"), "-a-b-");
    EQ(str_replace("abc", "z", "y"), "abc");

    // Padding and repeating.
    EQ(str_pad_start("5", 3, "0"), "005");
    EQ(str_pad_start("abc", 10, "123"), "1231231abc");
    EQ(str_pad_end("é", 3), "é  ");
    EQ(str_pad_end("long", 2), "long");
    EQ(str_repeat("ab", 3), "ababab");
    EQ(str_repeat("ab", -1), "");
    // Review 2026-11-05: padding as bounded as repeat() -- padStart(2147483647)
    // grew a 2 GB string (out of memory ends the app, exceptions being off) --
    // and a fill of stray continuation bytes, no characters, pads nothing
    // (it looped for ever).
    {
        const std::string big = str_pad_start("x", 64 << 20, "ab");
        CHECK(!big.empty() && big.size() <= ((size_t)16 << 20) + 1);
        CHECK(big.back() == 'x');
        EQ(str_pad_end("x", 5, "\x80"), "x");
        EQ(str_pad_start("x", 4, "ab"), "abax");
    }

    // Numbers.
    CHECK(str_to_float("3.5", '.') == 3.5f);
    CHECK(str_to_float(" -2.5e2 ", '.') == -250.0f);
    CHECK(str_to_float("3,5", ',') == 3.5f);
    CHECK(!str_is_float("3,5", '.'));
    // '.' reads in every language: toFixed() writes it (dilc review 2026-10-21).
    CHECK(str_is_float("3.5", ','));
    CHECK(str_to_float("3.5", ',') == 3.5f);
    CHECK(!str_is_float("3.5,2", ','));
    CHECK(!str_is_float("3,5.2", ','));
    CHECK(str_to_float("hello", '.') == 0.0f);
    CHECK(!str_is_float("hello", '.'));
    CHECK(str_is_float("0", '.'));
    CHECK(!str_is_float("", '.'));
    CHECK(!str_is_float("1e", '.'));
    CHECK(str_is_float(".5", '.'));
    CHECK(str_to_int(" 42 ") == 42);
    CHECK(str_to_int("-2147483648") == -2147483647 - 1);
    CHECK(!str_is_int("2147483648"));
    CHECK(!str_is_int("3.7"));
    CHECK(!str_is_int("-"));
    CHECK(str_is_int("+7"));
    EQ(int_to_string(255, 16), "ff");
    EQ(int_to_string(-5, 2), "-101");
    EQ(int_to_string(7, 99), "7");
    EQ(int_to_string(-2147483647 - 1, 10), "-2147483648");

    // Case-insensitive.
    CHECK(str_equals_ignore_case("Straße", "STRAßE"));
    CHECK(str_equals_ignore_case("ΣΑΣ", "σας"));
    CHECK(!str_equals_ignore_case("a", "ab"));
    CHECK(str_compare_ignore_case("apple", "Banana") < 0);
    CHECK(str_locale_compare("a", "B") < 0);
    CHECK(str_locale_compare("B", "b") > 0);
    CHECK(str_locale_compare("b", "B") < 0);
    CHECK(str_locale_compare("x", "x") == 0);

    // URLs and base64.
    EQ(url_encode("a b&c/é~"), "a%20b%26c%2F%C3%A9~");
    EQ(url_decode("a%20b%26c%2F%C3%A9~"), "a b&c/é~");
    EQ(url_decode("100%"), "100%");
    EQ(url_decode("%zz"), "%zz");
    EQ(base64_encode(""), "");
    EQ(base64_encode("f"), "Zg==");
    EQ(base64_encode("fo"), "Zm8=");
    EQ(base64_encode("foo"), "Zm9v");
    EQ(base64_encode("é"), "w6k=");
    EQ(base64_decode("Zm9vYmFy"), "foobar");
    EQ(base64_decode("Zg=="), "f");
    EQ(base64_decode("Zm8="), "fo");
    EQ(base64_decode("Zm9v!"), "");
    EQ(base64_decode("Z"), "");

    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
