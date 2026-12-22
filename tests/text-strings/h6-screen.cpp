// Drives tests\text-strings\h6-screen.dil.
//
//   tests\text-strings\screen-test.ps1 -Name h6-screen
#include <stdio.h>

#include <string>

#include "h6-screen.dil.h"
#include "dil/runtime/dil_nav.h"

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

void same(long long got, long long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::H6Screen& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 260.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

template <class F>
void call(ui::H6Screen& s, F fn)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 260.0f }, 1.0f);
    s.build(f.ctx);
    fn(f.ctx);
    dil::end(f);
}

void settle(ui::H6Screen& s)
{
    for (int i = 0; i < 40; ++i)   // past any slide
        frame(s);
}

} // namespace

int main()
{
    ui::H6Screen s;
    settle(s);
    dil::PageStack& stack = dil::stack_for(&s.stack());

    same(s.tDepth(), 1, "the stack starts with its first page");
    call(s, [&](const dil::Ctx& c) { s.fn_openSettings(c); });
    settle(s);
    same(s.tDepth(), 2, "push(SettingsPage, { tab: 2 })");
    call(s, [&](const dil::Ctx& c) { s.fn_openFile(c); });
    settle(s);
    same(s.tDepth(), 3, "push(\"SettingsPage.dil\", { tab: 5 })");
    call(s, [&](const dil::Ctx& c) { s.fn_openDetail(c); });
    settle(s);
    same(s.tDepth(), 4, "push(detail, { n: 3 }), an inline Component");
    same((long long)stack.made.size(), 3, "the stack holds the three pages it made");

    for (int k = 0; k < 3; ++k)
    {
        call(s, [&](const dil::Ctx& c) { s.fn_back(c); });
        settle(s);
    }
    same(s.tDepth(), 1, "popped back to the first page");
    same((long long)stack.made.size(), 0, "the pages it made are destroyed once popped and slid out");

    call(s, [&](const dil::Ctx& c) { s.fn_makeChip(c); });
    call(s, [&](const dil::Ctx& c) { s.fn_makeCard(c); });
    settle(s);
    same(s.tChips(), 2, "createObject: an inline Component's and a component's, into the Flow");
    same(s.log(), "pushed:2;detail:3;chip:a;", "push hands back the page; createObject the instance");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
