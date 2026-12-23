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

    // dil::FrameDivisor: every how many refreshes a frame is shown, from what
    // the frames cost (measured on the display by tools/dil-pacing; these are
    // its rules).
    {
        const double r = 1.0 / 180.0;   // a 180 Hz display: the hard case
        const auto settle = [&](dil::FrameDivisor& d, double cost, int frames) {
            int changes = 0, was = d.divisor();
            for (int i = 0; i < frames; ++i)
            {
                const int now = d.frame(cost, r);
                changes += now != was;
                was = now;
            }
            return changes;
        };
        // Frames that fit a period stay at every refresh.
        const double quick[] = { 0.05, 0.5, 0.85 };
        for (double part : quick)
        {
            dil::FrameDivisor d;
            settle(d, part * r, 600);
            snprintf(what, sizeof(what), "frames of %.2f period are shown every refresh (%d)", part, d.divisor());
            check(d.divisor() == 1, what);
        }
        // Frames that do not, at the first divisor they fit -- reached once, kept.
        const struct { double part; int want; } slow[] = { { 1.05, 2 }, { 1.5, 2 }, { 2.2, 3 }, { 3.2, 4 }, { 7.0, 4 } };
        for (const auto& c : slow)
        {
            dil::FrameDivisor d;
            const int changes = settle(d, c.part * r, 900);
            snprintf(what, sizeof(what), "frames of %.2f periods are shown every %d refreshes (%d, after %d changes)",
                     c.part, c.want, d.divisor(), changes);
            check(d.divisor() == c.want && changes == c.want - 1, what);
        }
        // An app's first frames are long: the rate is not halved for them.
        {
            dil::FrameDivisor d;
            for (int i = 0; i < 3; ++i)
                d.frame(40.0 * r, r);
            const int changes = settle(d, 0.3 * r, 300);
            check(d.divisor() == 1 && changes == 0, "long first frames, then quick ones: every refresh throughout");
        }
        // One long frame in a run of quick ones changes nothing.
        {
            dil::FrameDivisor d;
            settle(d, 0.4 * r, 200);
            d.frame(30.0 * r, r);
            const int changes = settle(d, 0.4 * r, 200);
            check(d.divisor() == 1 && changes == 0, "a stall among quick frames: every refresh throughout");
        }
        // Frames whose cost jumps about under a period on average: no change.
        {
            dil::FrameDivisor d;
            unsigned seed = 12345;
            int      changes = 0, was = 1;
            for (int i = 0; i < 20000; ++i)
            {
                seed = seed * 1664525u + 1013904223u;
                const double cost = (0.18 + 1.08 * (double)(seed >> 8) / (double)(1u << 24)) * r;   // 0.18..1.26, mean 0.72
                const int    now  = d.frame(cost, r);
                changes += now != was;
                was = now;
            }
            snprintf(what, sizeof(what), "spiky frames, 0.72 period on average: every refresh (%d changes)", changes);
            check(d.divisor() == 1 && changes == 0, what);
        }
        // Slow, then quick again: up, and back down -- once each.
        {
            dil::FrameDivisor d;
            const int up   = settle(d, 1.5 * r, 300);
            const int at   = d.divisor();
            const int down = settle(d, 0.2 * r, 300);
            snprintf(what, sizeof(what), "slow then quick: to %d (%d change), back to %d (%d change)", at, up, d.divisor(), down);
            check(at == 2 && up == 1 && d.divisor() == 1 && down == 1, what);
        }
        // Just under and just over the line it went up at: it does not flap.
        {
            dil::FrameDivisor d;
            settle(d, 1.2 * r, 300);
            int changes = 0;
            for (int i = 0; i < 40; ++i)
                changes += settle(d, (i % 2 ? 0.80 : 0.95) * r, 50);
            snprintf(what, sizeof(what), "cost wandering between 0.80 and 0.95 period once at 2: stays (%d changes)", changes);
            check(d.divisor() == 2 && changes == 0, what);
        }
        // Another display: from the start.
        {
            dil::FrameDivisor d;
            settle(d, 1.5 * r, 300);
            d.reset();
            check(d.divisor() == 1 && d.average() == 0.0, "reset() starts over");
        }
        // A host that starts each frame at a vsync (Android) says a frame fits
        // up to the whole period: 0.97 of one stays at every refresh, where
        // the default takes the next divisor; past the period it goes up.
        {
            dil::FrameDivisor d;
            for (int i = 0; i < 600; ++i)
                d.frame(0.97 * r, r, 1.0);
            check(d.divisor() == 1, "fits 1.0: 0.97 of a period stays at every refresh");
            for (int i = 0; i < 600; ++i)
                d.frame(1.1 * r, r, 1.0);
            check(d.divisor() == 2, "fits 1.0: 1.1 periods goes to every other refresh");
        }
    }

    printf("%d of %d checks passed\n", g_checks - g_fails, g_checks);
    return g_fails ? 1 : 0;
}
