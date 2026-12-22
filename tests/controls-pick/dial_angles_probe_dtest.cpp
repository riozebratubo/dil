// Dial's startAngle and endAngle (the reference). DIL's dial turned through a fixed
// 270 degrees (-135..135) and took neither; the turns from startAngle to
// endAngle, -140..140 by default, and points by circularPositionAt: moved round
// the circle into the travel, to the turn nearest the needle without `wrap`,
// to the nearer border with it, bounded to the ends; a jump of more than half
// the range is ignored only when the travel is 180 degrees or more.
//
// The numbers are the recorded run on the plain Dial, 200 x
// 200, each drag pressed at the needle (80 px out), moved to the halfway
// point, then to the target angle and let go; test events land on whole
// pixels, so the points here are rounded the same way.
//
//   .\tests\controls-pick\dial-angles-dtest.ps1
#include "dial-angles-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1100.0f;
    o.height = 220.0f;
    o.scale  = 1.0f;
    return o;
}

struct Pt
{
    float x, y;
};

Pt at(float ox, float deg)
{
    const double r = deg * 3.14159265358979323846 / 180.0;
    return Pt{ (float)floor(ox + 100.0 + 80.0 * sin(r) + 0.5), (float)floor(100.0 - 80.0 * cos(r) + 0.5) };
}

// One of the drags: from where the needle is to `deg`.
void turn(Screen<ui::DialAnglesProbe>& s, float ox, float needle, float deg)
{
    const Pt a = at(ox, needle), b = at(ox, deg);
    s.press(1, a.x, a.y);
    s.move(1, floorf((a.x + b.x) * 0.5f), floorf((a.y + b.y) * 0.5f));
    s.move(1, b.x, b.y);
    s.release(1, b.x, b.y);
    s.frames(1);
}

bool near_to(double got, double want, const char* what)
{
    const bool ok = fabs(got - want) < 0.002;
    if (!ok)
        printf("  %s: got %.4f, want %.4f\n", what, got, want);
    return ok;
}

} // namespace

DIL_TEST(DialAngles, defaults_are_minus_140_to_140)
{
    Screen<ui::DialAnglesProbe> s(opts());
    s.frames(2);
    COMPARE(s->a0(), 0.0f);   // 0.5 is the top
    const float  to[]   = { 0, 90, 137, 150, 170, -170, -150, -137, -90 };
    const double want[] = { 0.5, 0.8214, 0.9893, 1, 1, 1, 1, 1, 1 };
    bool         ok     = true;
    for (int i = 0; i < 9; ++i)
    {
        turn(s, 0, s->a0(), to[i]);
        char what[32];
        snprintf(what, sizeof what, "to %g", to[i]);
        ok = near_to(s->v0(), want[i], what) && ok;
    }
    VERIFY(ok);
}

DIL_TEST(DialAngles, wrap_goes_to_the_nearer_border)
{
    Screen<ui::DialAnglesProbe> s(opts());
    s.frames(2);
    const float  to[]   = { 120, 150, 170, -170, -150, -120 };
    const double want[] = { 0.9289, 1, 1, 0, 0, 0.0711 };
    bool         ok     = true;
    for (int i = 0; i < 6; ++i)
    {
        turn(s, 220, s->a1(), to[i]);
        char what[32];
        snprintf(what, sizeof what, "to %g", to[i]);
        ok = near_to(s->v1(), want[i], what) && ok;
    }
    VERIFY(ok);
    COMPARE(s->wraps(), 1);   // 170 -> -170 crossed the gap
}

DIL_TEST(DialAngles, other_travels)
{
    Screen<ui::DialAnglesProbe> s(opts());
    s.frames(2);
    bool ok = true;
    {
        // A whole turn from the top: no gap, and without wrap 359 -> 10 stays at the end.
        const float  to[]   = { 90, 200, 300, 359, 10 };
        const double want[] = { 0.25, 0.5550, 0.8336, 0.9980, 1 };
        for (int i = 0; i < 5; ++i)
        {
            turn(s, 440, s->a2(), to[i]);
            ok = near_to(s->v2(), want[i], "full turn") && ok;
        }
    }
    {
        const float  to[]   = { 45, 100, 180, -100, -45 };
        const double want[] = { 0.75, 1, 1, 1, 0.25 };
        for (int i = 0; i < 5; ++i)
        {
            turn(s, 660, s->a3(), to[i]);
            ok = near_to(s->v3(), want[i], "half turn") && ok;
        }
    }
    {
        // DIL's old travel, set by hand.
        const float  to[]   = { 0, 130, 140 };
        const double want[] = { 0.5, 0.9811, 1 };
        for (int i = 0; i < 3; ++i)
        {
            turn(s, 880, s->a4(), to[i]);
            ok = near_to(s->v4(), want[i], "-135..135") && ok;
        }
    }
    VERIFY(ok);
}
