// DIL animation elements: SpringAnimation. See dil_animation.h.
//
// Each float is a damped oscillator around its target: its offset e from `to`
// obeys e'' = -k e - c e', with k the stiffness and c the damping, both already
// divided by the mass. The equation is solved in closed form, so a frame moves
// the state on by exactly its own time and the motion does not depend on how
// often it is sampled. A `velocity` cap is the one thing the closed form cannot
// say: the speed is clamped where it would pass the cap, and the value then
// moves at the cap for as long as the spring pulls harder than that.

#include "dil/runtime/dil_animation.h"

#include <math.h>

namespace dil {

namespace {

constexpr double kTick = 0.016;   // seconds: what the numbers are stated over

struct Oscillator
{
    double k = 0.0;   // stiffness over mass, 1/s^2
    double c = 0.0;   // damping over mass, 1/s
};

// A spring is stated per 16 ms tick: over a tick the speed keeps 1 - damping/mass
// of itself and gains spring/mass times the distance to go, then the value moves
// on at that speed. That is a linear map of (offset, speed) whose determinant is
// 1 - damping/mass, and whose two growth factors z (the roots of z^2 - tr z + det)
// say how fast the motion decays and turns each tick. The continuous spring with
// roots log(z) / tick decays and turns at the same rates, so it rings, peaks and
// settles as its numbers mean it to.
Oscillator per_second(double spring, double damping, double mass)
{
    const double keep = 1.0 - damping / mass;
    const double det  = keep > 1e-4 ? keep : 1e-4;   // all speed lost: as near as a log allows
    const double tr   = 1.0 - kTick * spring / mass + det;
    const double disc = 0.25 * tr * tr - det;
    Oscillator   o;
    if (disc < 0.0)
    {
        // Factors r e^(+-i th): rings.
        const double r  = sqrt(det);
        double       ct = tr / (2.0 * r);
        ct              = ct < -1.0 ? -1.0 : ct > 1.0 ? 1.0 : ct;
        const double th = acos(ct) / kTick;
        const double lr = log(r) / kTick;
        o.k = lr * lr + th * th;
        o.c = -2.0 * lr;
        return o;
    }
    const double root = sqrt(disc);
    const double z1 = 0.5 * tr + root, z2 = 0.5 * tr - root;
    if (z2 > 0.0)
    {
        // Two real factors: creeps in.
        const double s1 = log(z1) / kTick, s2 = log(z2) / kTick;
        o.k = s1 * s2;
        o.c = -(s1 + s2);
        return o;
    }
    // A tick so stiff that a factor turns negative has no smooth twin; take the
    // numbers as rates a tick.
    o.k = spring / (mass * kTick);
    o.c = damping / (mass * kTick);
    return o;
}

// The offset from `to` the short way round when values wrap at `mod`.
double offset_of(double x, double to, double mod)
{
    double e = x - to;
    if (mod > 0.0)
    {
        e = fmod(e, mod);
        if (e > 0.5 * mod)
            e -= mod;
        else if (e < -0.5 * mod)
            e += mod;
    }
    return e;
}

double wrapped(double x, double mod)
{
    if (mod > 0.0)
    {
        x = fmod(x, mod);
        if (x < 0.0)
            x += mod;
    }
    return x;
}

// Moves (e, v) on by t seconds of free motion.
void evolve(const Oscillator& o, double& e, double& v, double t)
{
    const double half = 0.5 * o.c;
    const double disc = o.k - half * half;   // > 0 rings, < 0 creeps, 0 critical
    const double tol  = 1e-9 * o.k;
    if (disc > tol)
    {
        const double w   = sqrt(disc);
        const double env = exp(-half * t);
        const double cw = cos(w * t), sw = sin(w * t);
        const double e1 = env * (e * cw + (v + half * e) / w * sw);
        const double v1 = env * (v * cw - (o.k * e + half * v) / w * sw);
        e = e1;
        v = v1;
    }
    else if (disc < -tol)
    {
        const double q  = sqrt(-disc);
        const double r1 = -half + q, r2 = -half - q;   // both negative
        const double c1 = (v - r2 * e) / (r1 - r2);
        const double c2 = e - c1;
        const double x1 = exp(r1 * t), x2 = exp(r2 * t);
        e = c1 * x1 + c2 * x2;
        v = r1 * c1 * x1 + r2 * c2 * x2;
    }
    else
    {
        const double env  = exp(-half * t);
        const double lean = v + half * e;
        const double e1   = env * (e + lean * t);
        v = env * (v - half * lean * t);
        e = e1;
    }
}

// One float over t seconds, honouring a speed cap when `cap` > 0.
void move(const Oscillator& o, double cap, double& e, double& v, uint8_t& held, double t)
{
    if (cap > 0.0 && fabs(v) > cap)
        v = v < 0.0 ? -cap : cap;

    for (int round = 0; t > 0.0 && round < 8; ++round)
    {
        if (held)
        {
            // At the cap the value moves in a straight line, and the spring's
            // pull along the motion shrinks as it nears the target; it lets go
            // where that pull would start to slow it down.
            const double release = -(e + o.c * v / o.k) / v;
            if (release <= 0.0)
            {
                held = 0;
                continue;
            }
            const double h = release < t ? release : t;
            e += v * h;
            t -= h;
            if (release <= h)
                held = 0;
            continue;
        }

        if (cap <= 0.0)
        {
            evolve(o, e, v, t);
            return;
        }

        // Free motion, watched at eight points for the speed passing the cap
        // by more than rounding, so a speed just let go at the cap is not caught again.
        const int    kLooks = 8;
        const double over   = cap * (1.0 + 1e-7);
        double       lo = 0.0, hi = -1.0;
        for (int i = 1; i <= kLooks; ++i)
        {
            const double at = t * i / kLooks;
            double       ee = e, vv = v;
            evolve(o, ee, vv, at);
            if (fabs(vv) > over)
            {
                hi = at;
                break;
            }
            lo = at;
        }
        if (hi < 0.0)
        {
            evolve(o, e, v, t);
            return;
        }
        // Where between the last look under the cap and the first over it.
        for (int i = 0; i < 30; ++i)
        {
            const double mid = 0.5 * (lo + hi);
            double       ee = e, vv = v;
            evolve(o, ee, vv, mid);
            (fabs(vv) > over ? hi : lo) = mid;
        }
        evolve(o, e, v, lo);
        v    = v < 0.0 ? -cap : cap;
        held = 1;
        t -= lo;
    }

    if (t > 0.0)   // only after many turns in one frame: finish it free
    {
        evolve(o, e, v, t);
        if (cap > 0.0 && fabs(v) > cap)
            v = v < 0.0 ? -cap : cap;
    }
}

} // namespace

void SpringAnimation::begin(bool backward)
{
    // From where the value is, unless `from` was written and it is not already
    // on its way: retargeted mid-move, a spring carries on from where it is.
    const bool had_from = has_from;
    if (moving_)
        has_from = false;
    PropertyAnimation::begin(backward);
    has_from = had_from;

    const size_t n = from_.size();
    if (!moving_ || vel_.size() != n)
    {
        vel_.assign(n, 0.0f);
        held_.assign(n, 0);
        // The tick speeds a value up before it moves it, which puts a spring
        // that starts from rest half a tick ahead of the smooth motion. A spring
        // already moving carries its own speed and gets no lead.
        lead_ = 0.5f * (float)kTick;
    }
}

float SpringAnimation::advance(float d)
{
    // No spring and no speed: tracking mode, which is a jump.
    if (spring <= 0.0f && max_velocity <= 0.0f)
    {
        finish();
        return d;
    }
    moving_ = true;

    const size_t n    = from_.size();
    const double secs = d / 1000.0 + (spring > 0.0f ? lead_ : 0.0f);
    const double mod  = modulus > 0.0f ? modulus : 0.0;
    lead_             = 0.0f;
    bool         rest = true;
    float        left = d;   // velocity mode: ms since the last float arrived

    if (spring > 0.0f)
    {
        const double     m    = mass > 0.0f ? mass : 1.0;
        const double     damp = damping < 0.0f ? 0.0 : damping > 1.0f ? 1.0 : damping;
        const Oscillator o    = per_second(spring, damp, m);
        const double     cap  = max_velocity > 0.0f ? max_velocity : 0.0;

        for (size_t k = 0; k < n; ++k)
        {
            double e = offset_of(from_[k], to_[k], mod);
            double v = vel_[k];
            move(o, cap, e, v, held_[k], secs);
            if (fabs(v) < epsilon && fabs(e) < epsilon)
            {
                e        = 0.0;
                v        = 0.0;
                held_[k] = 0;
            }
            else
            {
                rest = false;
            }
            from_[k] = e == 0.0 ? (mod > 0.0 ? (float)wrapped(to_[k], mod) : to_[k])
                                : (float)wrapped(to_[k] + e, mod);
            vel_[k]  = (float)v;
        }
        left = 0.0f;
    }
    else
    {
        // At a set speed, straight to the target.
        const double reach = max_velocity * secs;
        for (size_t k = 0; k < n; ++k)
        {
            const double e = offset_of(from_[k], to_[k], mod);
            if (e == 0.0)
                continue;
            if (fabs(e) <= reach)
            {
                from_[k] = mod > 0.0 ? (float)wrapped(to_[k], mod) : to_[k];
                const float after = d - (float)(fabs(e) / max_velocity * 1000.0);
                left = after < left ? after : left;
            }
            else
            {
                from_[k] = (float)wrapped(to_[k] + (e > 0.0 ? e - reach : e + reach), mod);
                rest     = false;
            }
        }
    }

    float v[4];
    for (int i = 0; i < count_; ++i)
    {
        for (int c = 0; c < chan(i); ++c)
            v[c] = from_[(size_t)(at(i) + c)];
        write(i, v);
    }
    if (!rest)
        return -1.0f;
    moving_ = false;
    return left > 0.0f ? left : 0.0f;
}

void SpringAnimation::finish()
{
    for (size_t k = 0; k < from_.size(); ++k)
    {
        from_[k] = to_[k];
        if (k < vel_.size())
        {
            vel_[k]  = 0.0f;
            held_[k] = 0;
        }
    }
    moving_ = false;
    for (int i = 0; i < count_; ++i)
        write(i, &to_[(size_t)at(i)]);
}

} // namespace dil
