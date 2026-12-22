// Drives tests\text-strings\regex-screen.dil: a regexp built while running
// from the screen's own properties, remade when they change, and a pattern
// that is not one.
//
//   tests\text-strings\screen-test.ps1 -Name regex-screen -Regex
#include <stdio.h>

#include <string>

#include "regex-screen.dil.h"

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

double g_now = 0.0;

void frame(ui::RegexScreen& s)
{
    g_now += 0.016;
    dil::set_frame_time(0.016f, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 100.0f, 100.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

} // namespace

int main()
{
    ui::RegexScreen s;
    frame(s);
    check(s.tValid(), "b+ is valid");
    same(s.tReplaced(), "a_cBBd", "replace with g");
    check(s.tCount() == 1, "one match");
    check(s.tTest(), "test");

    s.set_flags("gi");
    frame(s);
    same(s.tReplaced(), "a_c_d", "the regexp is remade when its flags change");
    check(s.tCount() == 2, "two matches ignoring case");

    s.set_pattern("(");
    frame(s);
    check(!s.tValid(), "( is not a pattern");
    check(!s.tError().empty(), "and says why: " + s.tError());
    same(s.tReplaced(), "abbcBBd", "an invalid regexp replaces nothing");
    check(!s.tTest(), "and matches nothing");

    s.set_pattern("[bc]{2}");
    s.set_flags("");
    frame(s);
    same(s.tReplaced(), "a_cBBd", "first match only without g, case kept");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
