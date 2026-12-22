// dil/render/dil_linebreak.cpp -- UAX #14, every rule -- against Unicode's
// LineBreakTest.txt (tests/text-strings/ucd/, the same Unicode version as the
// generated table: tests/text-layout/gen_linebreak.py), and the cases a
// reader sees (review 2026-11-05f: DIL had "the simple part" of UAX #14 in the
// complex path and breaks at blanks only in the plain one).
//
//   .\tests\text-layout\linebreak-dtest.ps1
#include "dil/render/dil_linebreak.h"
#include "dil/render/dil_linebreak_tables.h"
// The implementation, which the runtime compiles inside dil_font.cpp.
#include "dil/render/dil_linebreak.inc"

#include "dil/test/dil_test.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

using namespace dil;

namespace {

// Where the breaks of `s` (code points) fall: "a b|c" style, '|' an allowed
// break, '!' a mandatory one, before the character that follows.
std::string marks(const std::u32string& s)
{
    std::vector<uint8_t> out(s.size() + 1);
    linebreak::breaks(s.data(), s.size(), out.data());
    std::string r;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (i > 0 && out[i] == linebreak::kAllowed)
            r += '|';
        else if (i > 0 && out[i] == linebreak::kMandatory)
            r += '!';
        const char32_t c = s[i];
        if (c < 0x80)
            r += (char)c;
        else
        {
            char b[16];
            snprintf(b, sizeof b, "<%X>", (unsigned)c);
            r += b;
        }
    }
    return r;
}

} // namespace

DIL_TEST(LineBreak, unicode_line_break_test)
{
    const char* dir = getenv("DIL_LINEBREAK_TEST");
    std::string path = dir ? dir : "";
    FILE*       f    = path.empty() ? nullptr : fopen(path.c_str(), "rb");
    EXPECT2(f != nullptr, "cannot open LineBreakTest.txt (DIL_LINEBREAK_TEST=" + path + ")");
    if (!f)
        return;
    char header[256] = {};
    fgets(header, sizeof header, f);
    // The table and the test are of one Unicode version.
    EXPECT2(strstr(header, linebreak::tables::kVersion) != nullptr,
            std::string("LineBreakTest.txt is not Unicode ") + linebreak::tables::kVersion + ": " + header);

    int total = 0, failed = 0;
    // Whole lines, however long: a few of the test's run past 8 KB.
    std::string line;
    for (int ch; ;)
    {
        line.clear();
        while ((ch = fgetc(f)) != EOF && ch != '\n')
            line += (char)ch;
        if (ch == EOF && line.empty())
            break;
        const size_t hash = line.find('#');
        const std::string body = line.substr(0, hash);
        if (body.find_first_not_of(" \t\r\n") == std::string::npos)
            continue;
        // "× 0041 ÷ 0020 × 0042 ÷": a mark, then a code point, ...
        std::u32string       cps;
        std::vector<uint8_t> want;   // before each code point and at the end
        const char*          p = body.c_str();
        while (*p)
        {
            if ((unsigned char)p[0] == 0xC3 && (unsigned char)p[1] == 0xB7)        // ÷
            {
                want.push_back(1);
                p += 2;
            }
            else if ((unsigned char)p[0] == 0xC3 && (unsigned char)p[1] == 0x97)   // ×
            {
                want.push_back(0);
                p += 2;
            }
            else if (isxdigit((unsigned char)*p))
            {
                cps.push_back((char32_t)strtoul(p, (char**)&p, 16));
            }
            else
                ++p;
        }
        ++total;
        std::vector<uint8_t> got(cps.size() + 1);
        linebreak::breaks(cps.data(), cps.size(), got.data());
        bool ok = want.size() == cps.size() + 1;
        for (size_t i = 1; ok && i < cps.size(); ++i)
            ok = (got[i] != linebreak::kNone) == (want[i] != 0);
        if (!ok)
        {
            if (failed < 25)
            {
                std::string g;
                for (size_t i = 0; i <= cps.size(); ++i)
                {
                    if (i < got.size())
                        g += got[i] ? (i == 0 || i == cps.size() ? "" : "÷ ") : (i == 0 ? "" : "× ");
                    if (i < cps.size())
                    {
                        char b[16];
                        snprintf(b, sizeof b, "%04X ", (unsigned)cps[i]);
                        g += b;
                    }
                }
                printf("  want %s\n   got %s\n", line.c_str(), g.c_str());
            }
            ++failed;
        }
    }
    fclose(f);
    printf("LineBreakTest: %d lines, %d failed\n", total, failed);
    VERIFY(total > 10000);
    COMPARE(failed, 0);
}

// What a reader of the text sees.
DIL_TEST(LineBreak, words_numbers_and_scripts)
{
    COMPARE(marks(U"hello world"), std::string("hello |world"));
    COMPARE(marks(U"e-mail me"), std::string("e-|mail |me"));
    COMPARE(marks(U"-5 apples"), std::string("-5 |apples"));          // a minus stays on its number
    COMPARE(marks(U"$(12.35) off"), std::string("$(12.35) |off"));     // LB25
    COMPARE(marks(U"end.Next"), std::string("end.Next"));              // IS x AL
    COMPARE(marks(U"( word )"), std::string("( word )"));              // OP SP* x, x CL
    COMPARE(marks(U"a b"), std::string("a<A0>b"));                // no-break space
    COMPARE(marks(U"日本語"), std::string("<65E5>|<672C>|<8A9E>"));   // between ideographs
    COMPARE(marks(U"日。本"), std::string("<65E5><3002>|<672C>"));    // not before 。
    COMPARE(marks(U"a b"), std::string("a<2028>!b"));             // LINE SEPARATOR is a must
    COMPARE(marks(U"\U0001F1E9\U0001F1EA\U0001F1EB\U0001F1F7"),
            std::string("<1F1E9><1F1EA>|<1F1EB><1F1F7>"));              // flags in pairs
    COMPARE(marks(U"a​b"), std::string("a<200B>|b"));             // ZERO WIDTH SPACE
}
