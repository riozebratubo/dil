// Drives tests\text-strings\h5-screen.dil (part 1).
//
//   tests\text-strings\screen-test.ps1 -Name h5-screen
#include <math.h>
#include <stdio.h>

#include <string>

#include "h5-screen.dil.h"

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

void near(double got, double want, const std::string& what, double tol = 0.001)
{
    check(fabs(got - want) <= tol, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::H5Screen& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

template <class F>
void call(ui::H5Screen& s, F fn)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f);
    s.build(f.ctx);
    fn(f.ctx);
    dil::end(f);
}

} // namespace

int main()
{
    ui::H5Screen s;
    for (int i = 0; i < 2; ++i)
        frame(s);

    near(s.tLive(), 0, "an empty ListModel starts with no rows");
    near(s.tMixed(), 0, "a role only a write gives reads its default in a ListElement's row");
    near(s.tTags(), 3, "a list role");
    near(s.tBooks(), 2, "a nested model's count");
    same(s.tBook(), "Ulysses", "a nested model's get(i)");
    near(s.tPages(), 300, "a nested row read by index");
    near(s.tTyped(), 0, "rowType: Fruit");
    near(s.tItem2(), 1, "Repeater.itemAt(2) is a copy");
    check(!s.tItemNone(), "Repeater.itemAt(7) is none");

    call(s, [&](const dil::Ctx& c) { s.fn_fill(c); });
    for (int i = 0; i < 2; ++i)
        frame(s);
    near(s.tLive(), 2, "append() gave the empty model rows");
    same(s.tLiveFirst(), "z:2", "setProperty wrote a role; score is a real (3.5 elsewhere)");
    near(s.tMixed(), 1.25, "set() wrote a role the ListElements left out");
    near(s.tTyped(), 1, "a typed model took an append");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
