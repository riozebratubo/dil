// Checks dil::ease() and dil::Anim.
//
//   tests\runtime-anim\anim-test.ps1
//
// The curves are compared with a reference that shares nothing with the code
// under test but the control points: plain bisection in double precision,
// where dil_anim.cpp uses Newton's method in float.
#include "dil/runtime/dil_anim.h"

#include <math.h>
#include <stdio.h>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const char* what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what);
    }
}

double ref_bezier(double x1, double y1, double x2, double y2, double u)
{
    auto bx = [&](double t) { return 3 * x1 * t * (1 - t) * (1 - t) + 3 * x2 * t * t * (1 - t) + t * t * t; };
    auto by = [&](double t) { return 3 * y1 * t * (1 - t) * (1 - t) + 3 * y2 * t * t * (1 - t) + t * t * t; };
    double lo = 0.0, hi = 1.0;
    for (int i = 0; i < 80; ++i)
    {
        const double mid = (lo + hi) * 0.5;
        if (bx(mid) < u) lo = mid; else hi = mid;
    }
    return by((lo + hi) * 0.5);
}

void curves()
{
    struct Curve { dil::Easing e; const char* name; double x1, y1, x2, y2; };
    const Curve kCurves[] = {
        { dil::Easing::Linear,    "linear",      0.0,  0.0, 1.0,  1.0 },
        { dil::Easing::EaseIn,    "ease-in",     0.42, 0.0, 1.0,  1.0 },
        { dil::Easing::EaseOut,   "ease-out",    0.0,  0.0, 0.58, 1.0 },
        { dil::Easing::EaseInOut, "ease-in-out", 0.42, 0.0, 0.58, 1.0 },
    };

    for (const Curve& c : kCurves)
    {
        double worst = 0.0;
        float  prev  = -1.0f;
        bool   monotonic = true;
        for (int i = 0; i <= 1000; ++i)
        {
            const float  t   = (float)i / 1000.0f;
            const float  got = dil::ease(c.e, t);
            const double ref = ref_bezier(c.x1, c.y1, c.x2, c.y2, (double)t);
            const double err = fabs((double)got - ref);
            if (err > worst) worst = err;
            if (got < prev - 1e-6f) monotonic = false;
            prev = got;
        }
        char what[128];
        snprintf(what, sizeof(what), "%s stays within 1e-4 of the reference (worst %.2e)", c.name, worst);
        check(worst < 1e-4, what);
        snprintf(what, sizeof(what), "%s never goes backwards", c.name);
        check(monotonic, what);
        snprintf(what, sizeof(what), "%s starts at 0 and ends at 1", c.name);
        check(dil::ease(c.e, 0.0f) == 0.0f && dil::ease(c.e, 1.0f) == 1.0f, what);
        printf("ok   %-12s worst error %.2e\n", c.name, worst);
    }

    check(fabs(dil::ease(dil::Easing::EaseInOut, 0.5f) - 0.5f) < 1e-4f, "ease-in-out is 0.5 halfway");
    check(dil::ease(dil::Easing::EaseIn, 0.5f) < 0.5f, "ease-in is behind halfway");
    check(dil::ease(dil::Easing::EaseOut, 0.5f) > 0.5f, "ease-out is ahead halfway");
    check(dil::ease(dil::Easing::EaseIn, -1.0f) == 0.0f && dil::ease(dil::Easing::EaseIn, 2.0f) == 1.0f,
          "progress outside 0..1 is clamped");
}

void anims()
{
    const dil::AnimSpec k200{ 200.0f, dil::Easing::Linear };

    // The first target is a jump: nothing animates into the first frame.
    dil::AnimReal a;
    a.to(10.0f, k200);
    check(a.value() == 10.0f && !a.running(), "the first target is a jump");

    // A new target animates, linearly, from where it is.
    a.to(20.0f, k200);
    check(a.value() == 10.0f && a.running(), "a new target starts from the current value");
    check(a.step(0.05f) && fabs(a.value() - 12.5f) < 1e-4f, "50 ms of 200 ms is a quarter of the way");

    // The same target again restarts nothing.
    a.to(20.0f, k200);
    a.step(0.05f);
    check(fabs(a.value() - 15.0f) < 1e-4f, "the same target again keeps its progress");

    // A different target starts over from where it is, with the whole duration.
    a.to(0.0f, k200);
    check(fabs(a.value() - 15.0f) < 1e-4f, "retargeting does not jump");
    a.step(0.1f);
    check(fabs(a.value() - 7.5f) < 1e-4f, "retargeting takes the full duration again");

    // The end is exact, and after it nothing moves.
    check(a.step(0.5f) && a.value() == 0.0f && !a.running(), "it lands exactly on the target");
    check(!a.step(0.016f), "an animation that has arrived reports no movement");

    // No duration jumps, even with a value already set.
    a.to(5.0f, dil::AnimSpec{});
    check(a.value() == 5.0f && !a.running(), "a zero duration is a jump");

    // set() seeds without animating, so the next change does animate.
    dil::AnimReal b;
    b.set(1.0f);
    b.to(3.0f, k200);
    check(b.running() && b.value() == 1.0f, "after set(), the next target animates");

    // A width's fraction and offset move together.
    dil::AnimSize s;
    s.set(0.5f, 0.0f);
    s.to(1.0f, -40.0f, k200);
    s.step(0.1f);
    check(fabs(s.frac() - 0.75f) < 1e-4f && fabs(s.off() + 20.0f) < 1e-4f,
          "a size moves its fraction and offset together");

    // Colours interpolate premultiplied: halfway from transparent to red is a
    // half-transparent red, not a half-transparent dark red.
    dil::AnimColor c;
    c.set(dil::Color::rgba(0, 0, 0, 0));
    c.to(dil::Color::rgba(255, 0, 0, 255), k200);
    c.step(0.1f);
    const dil::Color mid = c.value();
    const unsigned r = mid.v & 0xFFu, al = (mid.v >> 24) & 0xFFu;
    check(r == 255 && (al == 127 || al == 128), "halfway into red from transparent stays pure red");

    // Opaque to opaque is the plain average.
    dil::AnimColor d;
    d.set(dil::Color::rgba(0, 0, 0, 255));
    d.to(dil::Color::rgba(200, 100, 50, 255), k200);
    d.step(0.1f);
    const dil::Color dm = d.value();
    check((dm.v & 0xFFu) == 100 && ((dm.v >> 8) & 0xFFu) == 50 && ((dm.v >> 16) & 0xFFu) == 25,
          "opaque colours meet halfway");

    // Eased: at half the time, ease-in is behind.
    dil::AnimReal e;
    e.set(0.0f);
    e.to(100.0f, dil::AnimSpec{ 200.0f, dil::Easing::EaseIn });
    e.step(0.1f);
    check(e.value() > 0.0f && e.value() < 50.0f, "an eased animation follows its curve");

    printf("ok   anim behaviour\n");
}

} // namespace

// v8 stage 5: the animation runtime asks dil.cpp for frames, which this test
// does not link; nothing here looks at what is asked.
namespace dil {
void want_next_frame() {}
void want_frame_at(double) {}
void want_frame_in(double) {}
// No frame clock: a delay counts the dt it is stepped by (Anim::step).
uint64_t frame_serial() { return 0; }
double   frame_time() { return 0.0; }
} // namespace dil

int main()
{
    curves();
    anims();
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
