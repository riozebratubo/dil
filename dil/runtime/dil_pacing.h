// DIL - frame pacing: what a host hands set_frame_time() as a frame's dt.
//
// A host used to take dt from the wall clock at the top of its loop, which
// carries every wobble of the loop itself -- a frame that started 2 ms late
// and the next 2 ms early read as 18 ms and 14 ms on a 16.7 ms display, and an
// animation stepped by those jerks visibly. The display does not wobble: a
// frame shows at a vsync, and the time between two shown frames is a whole
// number of refresh periods.
//
// So: where the host knows the vsync a frame is for (AChoreographer on
// Android), dt runs from vsync to vsync. Elsewhere (Windows too: DWM's vblank
// time goes stale when DWM is not composing, so only its period is used), and
// as the fallback, the wall-clock dt is snapped to the nearest
// whole number of periods when it is within a fifth of one -- the period the
// host was told, or one learned from the frames themselves. Anything else (the
// first frame after an idle spell, a long stall) is passed through as it was.
//
// Header-only and free of platform code: each host feeds it what it has.
#pragma once

#include <math.h>

namespace dil {

class FramePacer
{
public:
    // The display's refresh period in seconds, when the host knows it.
    void set_period(double seconds)
    {
        if (seconds > 0.002 && seconds < 0.1)
            period_ = seconds;
    }
    double period() const { return period_ > 0.0 ? period_ : learned(); }

    // This frame's dt. `now` is the wall clock (seconds); `vsync`, when not 0,
    // is the time of the vsync this frame is drawn for, on the same clock.
    float step(double now, double vsync = 0.0)
    {
        // A vsync time is used when it is a plausible one for this frame.
        const bool   have_v = vsync > 0.0 && fabs(vsync - now) < 0.1;
        const double t      = have_v ? vsync : now;
        double       dt     = last_ > 0.0 ? t - last_ : 1.0 / 60.0;
        const bool   from_v = have_v && last_was_vsync_;
        last_was_vsync_     = have_v;
        if (dt > 0.0)
        {
            last_ = t;
        }
        else if (from_v)
        {
            // A second frame for a vsync already counted: the host drew again
            // before the next vsync's time came. It shows a period after the
            // last frame, so it is given that period -- and the period is kept
            // in last_, so the next vsync's step does not count it again. The
            // clock runs ahead of the vsyncs by a period at most; a third frame
            // for the same vsync takes next to no time rather than running on.
            const double p = period() > 0.0 ? period() : 1.0 / 60.0;
            dt = last_ - t < 0.5 * p ? p : 1e-4;
            last_ += dt;
        }
        else
        {
            dt    = 1.0 / 240.0;   // two wall-clock frames at one instant
            last_ = t;
        }

        // Learn the period from plausible single steps.
        if (dt > 0.004 && dt < 0.05)
        {
            samples_[n_ % kSamples] = dt;
            ++n_;
        }

        // Vsync to vsync is already whole periods (to the clock's jitter);
        // a wall-clock step is snapped when close to some.
        const double p = period();
        if (p > 0.0 && dt < 4.5 * p)
        {
            const double k = floor(dt / p + 0.5);
            if (k >= 1.0 && fabs(dt - k * p) < 0.2 * p)
                dt = k * p;
        }
        return (float)dt;
    }

private:
    static constexpr int kSamples = 15;

    // The median of the recent plausible steps, once there are enough.
    double learned() const
    {
        const int n = n_ < kSamples ? n_ : kSamples;
        if (n < 8)
            return 0.0;
        double v[kSamples];
        for (int i = 0; i < n; ++i)
            v[i] = samples_[i];
        for (int i = 1; i < n; ++i)
            for (int j = i; j > 0 && v[j - 1] > v[j]; --j)
            {
                const double s = v[j];
                v[j]     = v[j - 1];
                v[j - 1] = s;
            }
        return v[n / 2];
    }

    double period_ = 0.0;
    double last_   = 0.0;
    bool   last_was_vsync_ = false;
    double samples_[kSamples] = {};
    int    n_ = 0;
};

} // namespace dil
