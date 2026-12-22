// Checks dil::FramePacer (dil/runtime/dil_pacing.h): over any run of frames,
// the dts it hands out add up to the time that passed, whatever order vsync
// callbacks and frames come in.
//
//   tests\runtime-pacing\pacer-test.ps1
//
// Found 2026-10-16 on <serial>: the Android loop can draw a frame before the
// choreographer has said the next vsync's time, so the frame arrives with the
// last vsync again. The pacer gave that frame a period and then counted the same
// interval once more at the next vsync, so animations ran about 1.3x fast (a
// 1000 ms NumberAnimation looped in 713-833 ms; tools/calc-phone/clock_check.py).
#include "dil/runtime/dil_pacing.h"

#include <math.h>
#include <stdio.h>

static int g_checks = 0, g_fails = 0;

static void check(bool ok, const char* what)
{
    ++g_checks;
    if (!ok)
    {
        ++g_fails;
        printf("FAIL %s\n", what);
    }
}

int main()
{
    const double p = 1.0 / 60.0;
    char what[200];

    // One frame a vsync, each knowing its vsync: dt is the period every time.
    {
        dil::FramePacer pc;
        double sum = 0, worst = 0;
        for (int i = 1; i <= 600; ++i)
        {
            const double v = 100.0 + i * p;
            const float  dt = pc.step(v + 0.002, v);
            if (i > 1)
            {
                sum += dt;
                worst = fmax(worst, fabs(dt - p));
            }
        }
        snprintf(what, sizeof(what), "a frame a vsync: every dt is the period (worst %.2e s)", worst);
        check(worst < 1e-6, what);
        snprintf(what, sizeof(what), "and 599 of them add up to 599 periods (%.4f s)", sum);
        check(fabs(sum - 599 * p) < 1e-6, what);
    }

    // The callback late every other frame: that frame arrives with the vsync
    // before. The dts still add up to the time that passed, and none is zero.
    for (int pattern = 2; pattern <= 4; ++pattern)
    {
        dil::FramePacer pc;
        double sum = 0, smallest = 1, start_v = 0, end_v = 0;
        double heard = 0;
        for (int i = 1; i <= 600; ++i)
        {
            const double v = 100.0 + i * p;
            if (i % pattern != 0)
                heard = v;   // the callback came in time; otherwise `heard` is the last one
            const float dt = pc.step(v + 0.002, heard);
            if (i == 1)
            {
                start_v = heard;
                continue;
            }
            sum += dt;
            smallest = fmin(smallest, dt);
            end_v = v;
        }
        snprintf(what, sizeof(what), "one callback in %d late: the dts add up to the time that passed "
                                     "(%.4f s for %.4f s)", pattern, sum, end_v - start_v);
        check(fabs(sum - (end_v - start_v)) <= p + 1e-6, what);
        snprintf(what, sizeof(what), "one callback in %d late: no frame is given no time (smallest %.4f s)",
                 pattern, smallest);
        check(smallest > 0.0, what);
    }

    // Three frames drawn for one vsync, then the next vsync: ahead by a period
    // at most, and the clock is back with the vsyncs a frame later.
    {
        dil::FramePacer pc;
        const double v0 = 100.0;
        pc.step(v0 + 0.001, v0);
        const float a = pc.step(v0 + 0.004, v0);
        const float b = pc.step(v0 + 0.008, v0);
        const float c = pc.step(v0 + p + 0.001, v0 + p);
        const float d = pc.step(v0 + 2 * p + 0.001, v0 + 2 * p);
        snprintf(what, sizeof(what), "three frames for one vsync: %.4f, %.4f, then %.4f, %.4f -- "
                                     "two periods by the vsync after next, a period ahead at most", a, b, c, d);
        check(fabs((a + b + c + d) - 2 * p) <= p + 2e-4 && a > 0 && b > 0 && c > 0 && d > 0, what);
    }

    // The wall clock with 2 ms of wobble: snapped to periods.
    {
        dil::FramePacer pc;
        pc.set_period(p);
        double worst = 0;
        double now = 100.0;
        pc.step(now);
        for (int i = 1; i <= 120; ++i)
        {
            now += p + (i % 2 ? 0.002 : -0.002);
            worst = fmax(worst, fabs(pc.step(now) - p));
        }
        snprintf(what, sizeof(what), "a wobbling wall clock is snapped to the period (worst %.2e s)", worst);
        check(worst < 1e-6, what);
    }

    printf("%d of %d checks passed\n", g_checks - g_fails, g_checks);
    return g_fails ? 1 : 0;
}
