// Drives tests\text-strings\regex2-screen.dil: exec, matchAll,
// lastIndex, named groups, a match read as an array, lookbehind and \p{...} in
// literals, and \p refused in a pattern made while running without REGEX_UNICODE.
//
//   tests\text-strings\screen-test.ps1 -Name regex2-screen -Regex
#include <stdio.h>

#include <string>

#include "regex2-screen.dil.h"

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

void same(long long got, long long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::Regex2Screen& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

} // namespace

int main()
{
    ui::Regex2Screen s;
    frame(s);

    same(s.tYear(), "2026", "exec(s).groups.year");
    same(s.tMonthByName(), "10", "exec(s).group(\"month\")");
    same(s.tIndex(), 3, "exec(s).index");
    same(s.tFirst(), "2026", "exec(s)[1]");
    same(s.tLength(), 4, "exec(s).length");
    check(s.tNoMatch(), "exec(s) == null when nothing matches");
    same(s.tAll(), 2, "matchAll(re).length");
    same(s.tBehind(), "cost $N and $N", "lookbehind in a literal");
    same(s.tProp(), "_n\xc3\xaf" "code _____", "\\p{Lu} in a literal");
    same(s.tSwap(), "Lovelace, Ada", "$<name> in a replacement");
    check(!s.tRuntimeValid(), "\\p in a pattern made while running, without REGEX_UNICODE, is no pattern");
    check(s.tRuntimeError().find("REGEX_UNICODE") != std::string::npos,
          "...and its error names the word (got '" + s.tRuntimeError() + "')");
    check(s.tRuntimeNamed(), "a named group in a pattern made while running");

    dil::input::press(1, 50.0f, 50.0f, g_now);
    frame(s);
    dil::input::release(1, 50.0f, 50.0f, g_now);
    frame(s);
    frame(s);
    same(s.log(), "2026@3;10@8;17@11;1999@18;01@23;02@26;from5:26|2026|1999|ab2",
         "exec walking lastIndex, lastIndex assigned, matchAll's groups, a run-time pattern's group()");
    same(s.lastSeen(), 0, "lastIndex back at 0 once exec finds nothing");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
