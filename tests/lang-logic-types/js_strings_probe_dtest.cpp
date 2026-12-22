// String and list methods as JavaScript answers them (review 2026-11-05f):
// each of js-strings-probe.dil's properties against what the reference run logs for
// the same expression -- negative and crossed indices, a search from past the
// end, split with a limit, a string replace that takes the first match only,
// pads that repeat, case mapping past ASCII, and regex split/replace/search.
//
//   .\tests\lang-logic-types\js-strings-dtest.ps1
#include "js-strings-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using Probe = ui::JsStringsProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 10.0f;
    o.height = 10.0f;
    o.scale  = 1.0f;
    return o;
}

void same(const std::string& got, const char* want, const char* what)
{
    EXPECT2(got == want, std::string(what) + ": got '" + got + "', JavaScript gives '" + want + "'");
}

void same(int got, int want, const char* what)
{
    EXPECT2(got == want, std::string(what) + ": got " + std::to_string(got) + ", JavaScript gives " +
                             std::to_string(want));
}

} // namespace

DIL_TEST(JsStrings, substring_and_slice)
{
    Screen<Probe> s(opts());
    s.settle();
    same(s->r01(), "World", "s.substring(7)");
    same(s->r02(), "Hello", "s.substring(-3, 5)");
    same(s->r03(), "llo, W", "s.substring(8, 2)");
    same(s->r04(), "rld", "s.slice(-3)");
    same(s->r05(), "llo, Wo", "s.slice(2, -3)");
    same(s->r06(), "", "s.slice(8, 2)");
    same(s->r22(), "[]", "s.charAt(100)");
}

DIL_TEST(JsStrings, searching)
{
    Screen<Probe> s(opts());
    s.settle();
    same(s->r07(), 8, "s.indexOf(\"o\", 5)");
    same(s->r08(), 4, "s.lastIndexOf(\"o\", 7)");
    same(s->r09(), 0, "s.indexOf(\"\")");
    same(s->r10(), -1, "s.indexOf(\"o\", 100)");
    EXPECT2(s->r26(), "s.includes(\"lo, W\")");
    same(s->r40(), "2", "\"abc\".search(/c/)");
}

DIL_TEST(JsStrings, split_replace_and_pads)
{
    Screen<Probe> s(opts());
    s.settle();
    same(s->r11(), "5", "\"a,b,,c,\".split(\",\").length");
    same(s->r12(), "a|b", "\"a,b,,c,\".split(\",\", 2).join(\"|\")");
    same(s->r13(), "a-bXc", "\"aXbXc\".replace(\"X\", \"-\")");
    same(s->r15(), "[pad me]", "trim()");
    same(s->r18(), "007", "\"7\".padStart(3, \"0\")");
    same(s->r19(), "12121abc", "\"abc\".padStart(8, \"12\")");
    same(s->r20(), "abc   ", "\"abc\".padEnd(6)");
    same(s->r21(), "ababab", "\"ab\".repeat(3)");
    same(s->r29(), "12", "s.split(\"\").length");
    same(s->r30(), "a+b+c", "\"a-b_c\".split(/[-_]/).join(\"+\")");
    same(s->r31(), "05/01/2024", "replace with $3/$2/$1");
    same(s->r32(), "bbb", "\"aaa\".replace(/a/g, \"b\")");
}

DIL_TEST(JsStrings, case_and_lists)
{
    Screen<Probe> s(opts());
    s.settle();
    same(s->r27(), "\xC3\x87\xC3\x89SS", "\"\xC3\xA7\xC3\x89\xC3\x9F\".toUpperCase()");
    same(s->r28(), "\xC3\xA7\xC3\xA9\xC3\x9F", "\"\xC3\xA7\xC3\x89\xC3\x9F\".toLowerCase()");
    same(s->r36(), "3,1,2", "[3, 1, 2].join()");
    same(s->r37(), "1", "[1, 2, 3].indexOf(2)");
}
