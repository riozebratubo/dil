// DIL animation elements: SmoothedAnimation. See dil_animation.h.
//
// A move is planned as a speed profile when it starts. Its length in time comes
// from `velocity` (distance over speed) and is capped by `duration`; the profile
// then has to start at the speed the value already has, cover the distance in
// exactly that time and end at rest. With `maximumEasingTime` shorter than the
// move, half of it eases in, half eases out, and the speed cruises between --
// a trapezoid. Otherwise it speeds up and slows down at one rate with no cruise
// -- a triangle. `maximumEasingTime: 0` is no easing: a steady speed. Each
// profile is a list of legs of steady acceleration, walked to find any time's
// place.

#include "dil/runtime/dil_animation.h"

#include <math.h>

namespace dil {

bool SmoothedAnimation::plan(Run& r, float velocity, float max_ms, float max_easing_ms)
{
    const double s = r.dist;
    double       u = r.speed0;   // along the move; negative while still heading away

    double secs;
    if (velocity > 0.0f)
    {
        secs = s / velocity;
        if (max_ms >= 0.0f && secs > max_ms / 1000.0)
            secs = max_ms / 1000.0;
    }
    else if (max_ms >= 0.0f)
    {
        secs = max_ms / 1000.0;
    }
    else
    {
        return false;
    }
    if (!(secs > 0.0))
        return false;

    r.total = (float)secs;
    r.nlegs = 0;
    auto leg = [&](double t, double a) {
        r.legs[r.nlegs].secs  = (float)t;
        r.legs[r.nlegs].accel = (float)a;
        ++r.nlegs;
    };

    if (max_easing_ms == 0.0f)
    {
        r.speed0 = (float)(s / secs);
        leg(secs, 0.0);
        return true;
    }

    const double ease = max_easing_ms / 1000.0;
    if (max_easing_ms > 0.0f && secs > ease)
    {
        // Trapezoid: ramps of ease/2 each way around a cruise at `top`. The area
        // under the speed is u*h/2 + top*(secs - h) for ramps h long, so `top`
        // follows from the distance. Arriving faster than the ramp can absorb
        // would need a negative cruise; start no faster than that instead.
        const double h = 0.5 * ease;
        if (u > 2.0 * s / h)
            u = 2.0 * s / h;
        const double top = (s - 0.5 * u * h) / (secs - h);
        r.speed0 = (float)u;
        leg(h, (top - u) / h);
        leg(secs - 2.0 * h, 0.0);
        leg(h, -top / h);
        return true;
    }

    // Triangle: up from u to `top` at rate a, then down to rest at the same rate,
    // in `secs` all told. Then a = (2 top - u) / secs, and the distance gives
    // 2 secs top^2 - 4 s top + u (2 s - u secs) = 0, whose larger root is `top`.
    // A start faster than 2 s / secs cannot be slowed onto the target at one
    // rate; it starts at that speed instead, slowing all the way.
    if (u > 2.0 * s / secs)
        u = 2.0 * s / secs;
    const double top = (s + sqrt(s * s - s * u * secs + 0.5 * u * u * secs * secs)) / secs;
    const double a   = (2.0 * top - u) / secs;
    r.speed0 = (float)u;
    leg((top - u) / a, a);
    leg(top / a, -a);
    return true;
}

float SmoothedAnimation::along(Run& r, float t)
{
    if (t >= r.total)
    {
        r.vel  = 0.0f;
        r.live = false;
        return r.dist;
    }
    double x = 0.0, v = r.speed0, left = t;
    for (int i = 0; i < r.nlegs && left > 0.0; ++i)
    {
        const double h = left < r.legs[i].secs ? left : r.legs[i].secs;
        const double a = r.legs[i].accel;
        x += v * h + 0.5 * a * h * h;
        v += a * h;
        left -= h;
    }
    r.vel = (float)(v * r.sign);
    return (float)x;
}

void SmoothedAnimation::begin(bool backward)
{
    const bool had_from = has_from;
    if (moving_)
        has_from = false;
    PropertyAnimation::begin(backward);
    has_from = had_from;

    const size_t n = from_.size();
    if (!moving_ || runs_.size() != n)
        runs_.assign(n, Run());
    time_ = 0.0f;

    for (size_t k = 0; k < n; ++k)
    {
        Run&        r    = runs_[k];
        const float here = from_[k];
        const float dest = to_[k];
        auto at_end = [&] {
            r.live  = false;
            r.vel   = 0.0f;
            r.start = dest;
            r.dist  = 0.0f;
            r.sign  = 1.0f;
        };
        if (velocity == 0.0f || dest == here)
        {
            at_end();   // nothing to move, or no speed to move at
            continue;
        }

        r.sign = dest < here ? -1.0f : 1.0f;
        float u = r.vel * r.sign;   // what it carries, measured along the new way
        if (u < 0.0f)
        {
            // Still heading away from the new target: turned round.
            if (reversing == Reversing::Sync)
            {
                at_end();
                continue;
            }
            if (reversing == Reversing::Immediate)
                u = 0.0f;
            // Eased keeps the speed and slows through the turn.
        }
        r.start  = here;
        r.dist   = (dest - here) * r.sign;
        r.speed0 = u;
        r.live   = plan(r, velocity, max_ms, max_easing_ms);
        if (!r.live)
            at_end();
    }
}

float SmoothedAnimation::advance(float d)
{
    moving_ = true;
    time_ += d / 1000.0f;

    float longest = 0.0f;
    bool  done    = true;
    for (size_t k = 0; k < runs_.size(); ++k)
    {
        Run& r = runs_[k];
        if (!r.live)
        {
            from_[k] = r.start + r.sign * r.dist;
            continue;
        }
        from_[k] = r.start + r.sign * along(r, time_);
        if (r.live)
            done = false;
        else if (r.total > longest)
            longest = r.total;
    }

    float v4[4];
    for (int i = 0; i < count_; ++i)
    {
        for (int c = 0; c < chan(i); ++c)
            v4[c] = done ? to_[(size_t)(at(i) + c)] : from_[(size_t)(at(i) + c)];
        write(i, v4);
    }
    if (!done)
        return -1.0f;
    moving_ = false;
    const float left = time_ * 1000.0f - longest * 1000.0f;
    return left > 0.0f ? left : 0.0f;
}

void SmoothedAnimation::finish()
{
    for (Run& r : runs_)
    {
        r.vel  = 0.0f;
        r.live = false;
    }
    moving_ = false;
    for (int i = 0; i < count_; ++i)
        write(i, &to_[(size_t)at(i)]);
}

} // namespace dil
