// Drives tests\text-strings\ops-screen.dil: the bitwise
// operators read back through the generated getters, and a tap whose handler
// runs the compound assignments.
//
//   tests\text-strings\screen-test.ps1 -Name ops-screen
#include <stdio.h>

#include <string>

#include "ops-screen.dil.h"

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

void frame(ui::OpsScreen& s)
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
    ui::OpsScreen s;
    frame(s);

    same(s.tXor(), 0x0FF0, "a ^ b");
    same(s.tNot(), -3856, "~a");
    same(s.tShl(), 30840, "a << n");
    same(s.tShl32(), 30840, "a << (n + 32): the count modulo 32");
    same(s.tShlSign(), -2147483647LL - 1, "1 << 31");
    same(s.tSar(), -4, "-16 >> 2 keeps the sign");
    same(s.tShrInt(), 15, "-16 >>> 28, an int");
    check(s.tShrReal() == (float)4294967280.0, "-16 >>> 0 is a real past an int's range");
    check(s.tShrVar() == (float)4294967280.0, "-16 >>> (n - 3), a count not known");
    same(s.tPrec(), 7, "1 | 6 ^ 3 & 5: & before ^ before |");
    same(s.tPrec2(), 24, "1 + 2 << 3: + before <<");
    check(s.tPrec3(), "1 << 2 == 4: << before ==");
    same(s.tConstXor(), 15, "0xF0 ^ 0xFF folded");
    same(s.tConstNot(), -1, "~0 folded");
    same(s.tConstShr(), 255, "-1 >>> 24 folded");
    same(s.tTight(), 481, "a>>n written tight");
    same(s.tGrid(), 2, "list<list<int>> still closes with >>");
    same(s.tInterp(), "4080/-1", "operators in a string's holes");

    s.set_n(4);
    frame(s);
    same(s.tShl(), 61680, "a << n after n changed");
    s.set_n(3);
    frame(s);

    dil::input::press(1, 50.0f, 50.0f, g_now);
    frame(s);
    dil::input::release(1, 50.0f, 50.0f, g_now);
    frame(s);
    frame(s);
    same(s.tapped(), 1, "the tap ran");
    same(s.acc(), 24, "<<= |= ^= &= >>= >>>= +=");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
