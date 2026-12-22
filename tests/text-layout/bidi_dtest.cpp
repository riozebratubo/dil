// Complex-text stage B: dil/render/dil_bidi.cpp against Unicode's BidiCharacterTest.txt
// (every line: code points, paragraph direction, resolved paragraph level, the levels
// after L1, and the visual order). The file is read from $DIL_UCD_DIR (the script
// sets it to tests/text-layout/ucd).
//
//   .\tests\text-layout\bidi-dtest.ps1
#include "dil/render/dil_bidi.h"

#include <stdio.h>
#include <stdlib.h>

#include <sstream>
#include <string>
#include <vector>

#include "dil/test/dil_test.h"

using namespace dil::bidi;

namespace {

std::vector<std::string> split(const std::string& s, char sep)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s)
    {
        if (c == sep)
        {
            out.push_back(cur);
            cur.clear();
        }
        else
            cur += c;
    }
    out.push_back(cur);
    return out;
}

std::vector<std::string> words(const std::string& s)
{
    std::vector<std::string> out;
    std::istringstream in(s);
    std::string w;
    while (in >> w)
        out.push_back(w);
    return out;
}

} // namespace

DIL_TEST(Bidi, character_test)
{
    const char* dir = getenv("DIL_UCD_DIR");
    EXPECT2(dir != nullptr, "DIL_UCD_DIR is not set");
    if (!dir)
        return;
    const std::string path = std::string(dir) + "/BidiCharacterTest.txt";
    FILE* f = fopen(path.c_str(), "rb");
    EXPECT2(f != nullptr, "cannot open " + path);
    if (!f)
        return;

    int total = 0, failed = 0;
    char buf[65536];
    int  lineno = 0;
    while (fgets(buf, sizeof(buf), f))
    {
        ++lineno;
        std::string line = buf;
        if (line.empty() || line[0] == '#' || line[0] == '\n' || line[0] == '\r')
            continue;
        const auto fields = split(line, ';');
        if (fields.size() < 5)
            continue;

        std::vector<char32_t> text;
        for (const std::string& w : words(fields[0]))
            text.push_back((char32_t)strtoul(w.c_str(), nullptr, 16));
        const int dirv     = atoi(fields[1].c_str());
        const int want_par = atoi(fields[2].c_str());
        const auto want_lv = words(fields[3]);
        const auto want_ord = words(fields[4]);
        const size_t n = text.size();

        std::vector<uint8_t> levels(n), line_lv(n);
        const uint8_t para = resolve(text.data(), n, dirv == 2 ? kAuto : dirv, false, levels.data());
        line_levels(text.data(), n, levels.data(), 0, n, para, line_lv.data());

        bool ok = para == want_par && want_lv.size() == n;
        std::vector<char> removed(n, 0);
        for (size_t i = 0; ok && i < n; ++i)
        {
            if (want_lv[i] == "x")
            {
                removed[i] = 1;
                continue;
            }
            if (line_lv[i] != atoi(want_lv[i].c_str()))
                ok = false;
        }
        if (ok)
        {
            std::vector<uint32_t> vis(n);
            reorder(line_lv.data(), n, vis.data());
            std::vector<uint32_t> got;
            for (uint32_t v : vis)
                if (!removed[v])
                    got.push_back(v);
            if (got.size() != want_ord.size())
                ok = false;
            for (size_t i = 0; ok && i < got.size(); ++i)
                if ((int)got[i] != atoi(want_ord[i].c_str()))
                    ok = false;
        }

        ++total;
        if (!ok)
        {
            ++failed;
            if (failed <= 12)
            {
                std::string cps;
                for (char32_t c : text)
                {
                    char t[16];
                    snprintf(t, sizeof(t), "%04X ", (unsigned)c);
                    cps += t;
                }
                std::string lv;
                for (size_t i = 0; i < n; ++i)
                    lv += (removed[i] ? std::string("x") : std::to_string((int)line_lv[i])) + " ";
                EXPECT2(false, "line " + std::to_string(lineno) + ": " + cps + " dir " + std::to_string(dirv) +
                                   " want para " + std::to_string(want_par) + " levels [" + fields[3] +
                                   "] order [" + fields[4] + "]; got para " + std::to_string(para) +
                                   " levels [" + lv + "]");
            }
        }
    }
    fclose(f);
    printf("BidiCharacterTest: %d lines, %d failed\n", total, failed);
    EXPECT2(total > 90000, "the whole file was read");
    EXPECT2(failed == 0, std::to_string(failed) + " lines failed");
}

DIL_TEST(Bidi, classes_and_mirroring)
{
    EXPECT2(class_of('a') == L, "latin is L");
    EXPECT2(class_of(0x05D0) == R, "alef is R");
    EXPECT2(class_of(0x0627) == AL, "arabic alef is AL");
    EXPECT2(class_of(0x0661) == AN, "arabic-indic digit is AN");
    EXPECT2(class_of('1') == EN, "digit is EN");
    EXPECT2(class_of(0x2067) == RLI, "RLI");
    EXPECT2(class_of(0x20000) == L, "CJK extension B is L");
    EXPECT2(mirror('(') == ')', "( mirrors to )");
    EXPECT2(mirror('a') == 0, "a does not mirror");
}

DIL_TEST(Bidi, simple_paragraphs)
{
    // "abc" LTR: nothing moves. "אבג" auto: one RTL run reversed.
    const char32_t heb[] = { 0x05D0, 0x05D1, 0x05D2 };
    uint8_t lv[3];
    const uint8_t para = resolve(heb, 3, kAuto, false, lv);
    EXPECT2(para == 1 && lv[0] == 1 && lv[1] == 1 && lv[2] == 1, "hebrew paragraph is RTL");
    uint32_t vis[3];
    reorder(lv, 3, vis);
    EXPECT2(vis[0] == 2 && vis[1] == 1 && vis[2] == 0, "and reversed");
    EXPECT2(first_strong(heb, 3) == 1, "first strong is RTL");
    const char32_t lat[] = { 'a', 'b' };
    EXPECT2(first_strong(lat, 2) == 0, "first strong is LTR");
    const char32_t none[] = { '1', '2' };
    EXPECT2(first_strong(none, 2) == -1, "digits have none");
}
