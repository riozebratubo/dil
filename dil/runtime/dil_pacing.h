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

// Frames that cannot keep up with the display.
//
// A frame that takes longer to make than a refresh period cannot be shown at
// every refresh, whatever the swap chain is told: some frames stay up for one
// refresh and some for two, in no order, and an animation looks rough -- far
// rougher than the same animation shown evenly at half the rate (measured on
// a 180 Hz display, tools/dil-pacing/win_vsync_probe.cpp: 15-25% of frames a
// period off once a frame costs more than the period).
//
// So the host shows each frame for `divisor()` refreshes -- a present with
// that sync interval -- and steps its animations by as many periods, where 1
// is every refresh and 2 is every other one. This picks the divisor from what
// the frames cost: up when their average no longer fits, down again when it
// would fit the smaller one with room to spare, each only after a run of
// frames that say so (a page that takes long to appear once is not a reason
// to halve the rate, and a divisor that flapped would itself be a bump).
//
// `cost` is the time the frame took this thread to build and draw, without
// any wait for the display.
class FrameDivisor
{
public:
    static constexpr int kMax = 4;   // (the most refreshes DXGI holds a frame for)

    int divisor() const { return k_; }
    // What the frames have cost lately, in seconds (0 before the first).
    double average() const { return avg_; }

    // The frame just made cost `cost` seconds, on a display of `period`.
    // Answers the divisor for the frames from here on.
    // `fits`: the most a frame may cost, as a part of the k periods it is
    // shown for, before the next divisor is taken. A host whose frames go
    // through a compositor that wants them early (Windows: DWM) keeps the
    // default; one that starts each frame at a vsync and hands it straight to
    // the display (Android) still shows a frame that took all but the whole
    // period at the next vsync, and says 1.
    int frame(double cost, double period, double fits_part = kFits)
    {
        if (!(period > 0.0) || !(cost >= 0.0))
            return k_;
        // One long frame counts for no more than what would move the divisor
        // two up, and the average starts from nothing: an app's first frames
        // (its fonts, its first page) are not what its frames cost.
        const double most = (double)(k_ + 2) * period;
        const double c    = cost < most ? cost : most;
        avg_ += kBlend * (c - avg_);
        const double fits = fits_part * (double)k_ * period;            // more than this: too slow for k
        // (Less than this: k - 1 would do. The same margin under `fits` whatever that is.)
        const double room = (kRoom + fits_part - kFits) * (double)(k_ - 1) * period;
        if (k_ < kMax && avg_ > fits)
        {
            under_ = 0;
            if (++over_ >= kUpAfter)
            {
                ++k_;
                over_ = 0;
            }
        }
        else if (k_ > 1 && avg_ < room)
        {
            over_ = 0;
            if (++under_ >= kDownAfter)
            {
                --k_;
                under_ = 0;
            }
        }
        else
            over_ = under_ = 0;
        return k_;
    }

    // The display changed (another monitor, another rate): from the start.
    void reset()
    {
        k_    = 1;
        avg_  = 0.0;
        over_ = under_ = 0;
    }

private:
    static constexpr double kBlend     = 0.06;   // how much of the average each frame is
    static constexpr double kFits      = 0.92;   // of k periods: the most a frame may cost
    static constexpr double kRoom      = 0.72;   // of k - 1 periods: little enough to go back
    static constexpr int    kUpAfter   = 8;      // frames in a row before going up
    static constexpr int    kDownAfter = 40;     // ...and before coming back down

    int    k_     = 1;
    double avg_   = 0.0;
    int    over_  = 0;
    int    under_ = 0;
};

} // namespace dil
