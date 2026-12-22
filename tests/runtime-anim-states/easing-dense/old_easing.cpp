// DIL easing curves. See dil_easing.h.
//
// The Penner curves follow the variants of them -- its elastic and bounce take
// an amplitude, its expo curves are nudged to meet 0 and 1 -- so that the same
// numbers written in the reference and in DIL move a value along the same line. Float
// rather than double: the difference is far below a pixel.

#include "dil/runtime/dil_easing.h"

#include <math.h>

namespace dil_old {
using dil::Easing;
namespace {

const float kPi     = 3.14159265358979323846f;
const float kHalfPi = kPi * 0.5f;

// One cubic Bezier segment from p0 to p3. Progress is x; what comes out is y.
struct Segment
{
    float ax, bx, cx, dx;   // x(u) = ((ax u + bx) u + cx) u + dx
    float ay, by, cy, dy;

    Segment(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3)
    {
        dx = x0;
        cx = 3.0f * (x1 - x0);
        bx = 3.0f * (x2 - x1) - cx;
        ax = x3 - x0 - cx - bx;
        dy = y0;
        cy = 3.0f * (y1 - y0);
        by = 3.0f * (y2 - y1) - cy;
        ay = y3 - y0 - cy - by;
    }

    float x(float u)  const { return ((ax * u + bx) * u + cx) * u + dx; }
    float y(float u)  const { return ((ay * u + by) * u + cy) * u + dy; }
    float sx(float u) const { return (3.0f * ax * u + 2.0f * bx) * u + cx; }

    // Newton's method converges in a few steps for any sensible curve; the
    // bisection behind it is for a flat spot where the slope gives no help.
    // x(u) rises from x0 to x3 for every curve CSS and DIL accept.
    float at(float px, float x0, float x3) const
    {
        const float span = x3 - x0;
        float u = span > 0.0f ? (px - x0) / span : 0.0f;
        for (int i = 0; i < 8; ++i)
        {
            const float err = x(u) - px;
            if (err > -1e-5f && err < 1e-5f)
                return y(u);
            const float d = sx(u);
            if (d > -1e-6f && d < 1e-6f)
                break;
            u -= err / d;
            if (u < 0.0f || u > 1.0f)
                break;
        }

        float lo = 0.0f, hi = 1.0f;
        u = 0.5f;
        for (int i = 0; i < 40; ++i)
        {
            const float xv = x(u);
            if (xv > px - 1e-6f && xv < px + 1e-6f)
                break;
            if (xv < px)
                lo = u;
            else
                hi = u;
            u = (lo + hi) * 0.5f;
        }
        return y(u);
    }
};

float cubic_bezier(float x1, float y1, float x2, float y2, float t)
{
    return Segment(0.0f, 0.0f, x1, y1, x2, y2, 1.0f, 1.0f).at(t, 0.0f, 1.0f);
}

// bezierCurve: the segment whose end is the first at or past t.
float bezier_spline(const float* p, int n, float t)
{
    const int segments = n / 6;
    if (segments <= 0)
        return t;
    float x0 = 0.0f, y0 = 0.0f;
    for (int s = 0; s < segments; ++s)
    {
        const float* q = p + s * 6;
        if (t <= q[4] || s == segments - 1)
            return Segment(x0, y0, q[0], q[1], q[2], q[3], q[4], q[5]).at(t, x0, q[4]);
        x0 = q[4];
        y0 = q[5];
    }
    return t;
}

// ---- Penner's curves, as the reference has them --------------------------------------

float in_quad(float t)  { return t * t; }
float out_quad(float t) { return -t * (t - 2.0f); }
float in_out_quad(float t)
{
    t *= 2.0f;
    if (t < 1.0f)
        return t * t * 0.5f;
    t -= 1.0f;
    return -0.5f * (t * (t - 2.0f) - 1.0f);
}

float in_cubic(float t)  { return t * t * t; }
float out_cubic(float t) { t -= 1.0f; return t * t * t + 1.0f; }
float in_out_cubic(float t)
{
    t *= 2.0f;
    if (t < 1.0f)
        return 0.5f * t * t * t;
    t -= 2.0f;
    return 0.5f * (t * t * t + 2.0f);
}

float in_quart(float t)  { return t * t * t * t; }
float out_quart(float t) { t -= 1.0f; return -(t * t * t * t - 1.0f); }
float in_out_quart(float t)
{
    t *= 2.0f;
    if (t < 1.0f)
        return 0.5f * t * t * t * t;
    t -= 2.0f;
    return -0.5f * (t * t * t * t - 2.0f);
}

float in_quint(float t)  { return t * t * t * t * t; }
float out_quint(float t) { t -= 1.0f; return t * t * t * t * t + 1.0f; }
float in_out_quint(float t)
{
    t *= 2.0f;
    if (t < 1.0f)
        return 0.5f * t * t * t * t * t;
    t -= 2.0f;
    return 0.5f * (t * t * t * t * t + 2.0f);
}

float in_sine(float t)     { return t == 1.0f ? 1.0f : 1.0f - cosf(t * kHalfPi); }
float out_sine(float t)    { return sinf(t * kHalfPi); }
float in_out_sine(float t) { return -0.5f * (cosf(kPi * t) - 1.0f); }

float in_expo(float t)
{
    return (t == 0.0f || t == 1.0f) ? t : powf(2.0f, 10.0f * (t - 1.0f)) - 0.001f;
}
float out_expo(float t)
{
    return t == 1.0f ? 1.0f : 1.001f * (1.0f - powf(2.0f, -10.0f * t));
}
float in_out_expo(float t)
{
    if (t == 0.0f)
        return 0.0f;
    if (t == 1.0f)
        return 1.0f;
    t *= 2.0f;
    if (t < 1.0f)
        return 0.5f * powf(2.0f, 10.0f * (t - 1.0f)) - 0.0005f;
    return 0.5f * 1.0005f * (2.0f - powf(2.0f, -10.0f * (t - 1.0f)));
}

float in_circ(float t)  { return -(sqrtf(1.0f - t * t) - 1.0f); }
float out_circ(float t) { t -= 1.0f; return sqrtf(1.0f - t * t); }
float in_out_circ(float t)
{
    t *= 2.0f;
    if (t < 1.0f)
        return -0.5f * (sqrtf(1.0f - t * t) - 1.0f);
    t -= 2.0f;
    return 0.5f * (sqrtf(1.0f - t * t) + 1.0f);
}

// Elastic: from b by c, over a duration of 1.
float in_elastic(float t, float b, float c, float a, float p)
{
    if (t == 0.0f)
        return b;
    if (t == 1.0f)
        return b + c;
    float s;
    if (a < fabsf(c))
    {
        a = c;
        s = p / 4.0f;
    }
    else
    {
        s = p / (2.0f * kPi) * asinf(c / a);
    }
    t -= 1.0f;
    return -(a * powf(2.0f, 10.0f * t) * sinf((t - s) * (2.0f * kPi) / p)) + b;
}

float out_elastic(float t, float b, float c, float a, float p)
{
    if (t == 0.0f)
        return 0.0f;   // the helper returns 0 here, not b
    if (t == 1.0f)
        return c;
    float s;
    if (a < c)
    {
        a = c;
        s = p / 4.0f;
    }
    else
    {
        s = p / (2.0f * kPi) * asinf(c / a);
    }
    (void)b;
    return a * powf(2.0f, -10.0f * t) * sinf((t - s) * (2.0f * kPi) / p) + c;
}

float in_out_elastic(float t, float a, float p)
{
    if (t == 0.0f)
        return 0.0f;
    t *= 2.0f;
    if (t == 2.0f)
        return 1.0f;
    float s;
    if (a < 1.0f)
    {
        a = 1.0f;
        s = p / 4.0f;
    }
    else
    {
        s = p / (2.0f * kPi) * asinf(1.0f / a);
    }
    if (t < 1.0f)
        return -0.5f * (a * powf(2.0f, 10.0f * (t - 1.0f)) *
                        sinf((t - 1.0f - s) * (2.0f * kPi) / p));
    return a * powf(2.0f, -10.0f * (t - 1.0f)) * sinf((t - 1.0f - s) * (2.0f * kPi) / p) * 0.5f +
           1.0f;
}

float out_in_elastic(float t, float a, float p)
{
    if (t < 0.5f)
        return out_elastic(t * 2.0f, 0.0f, 0.5f, a, p);
    return in_elastic(2.0f * t - 1.0f, 0.5f, 0.5f, a, p);
}

float in_back(float t, float s)  { return t * t * ((s + 1.0f) * t - s); }
float out_back(float t, float s) { t -= 1.0f; return t * t * ((s + 1.0f) * t + s) + 1.0f; }
float in_out_back(float t, float s)
{
    t *= 2.0f;
    s *= 1.525f;
    if (t < 1.0f)
        return 0.5f * (t * t * ((s + 1.0f) * t - s));
    t -= 2.0f;
    return 0.5f * (t * t * ((s + 1.0f) * t + s) + 2.0f);
}

// Bounce, landing on c, with the amplitude on every bounce after the first.
float out_bounce_by(float t, float c, float a)
{
    if (t == 1.0f)
        return c;
    if (t < 4.0f / 11.0f)
        return c * (7.5625f * t * t);
    if (t < 8.0f / 11.0f)
    {
        t -= 6.0f / 11.0f;
        return -a * (1.0f - (7.5625f * t * t + 0.75f)) + c;
    }
    if (t < 10.0f / 11.0f)
    {
        t -= 9.0f / 11.0f;
        return -a * (1.0f - (7.5625f * t * t + 0.9375f)) + c;
    }
    t -= 21.0f / 22.0f;
    return -a * (1.0f - (7.5625f * t * t + 0.984375f)) + c;
}

float out_bounce(float t, float a) { return out_bounce_by(t, 1.0f, a); }
float in_bounce(float t, float a)  { return 1.0f - out_bounce_by(1.0f - t, 1.0f, a); }
float in_out_bounce(float t, float a)
{
    if (t < 0.5f)
        return in_bounce(2.0f * t, a) * 0.5f;
    return t == 1.0f ? 1.0f : out_bounce(2.0f * t - 1.0f, a) * 0.5f + 0.5f;
}
float out_in_bounce(float t, float a)
{
    if (t < 0.5f)
        return out_bounce_by(t * 2.0f, 0.5f, a);
    return 1.0f - out_bounce_by(2.0f - 2.0f * t, 0.5f, a);
}

// InCurve and OutCurve: a half sine blended into a straight line.
float sin_progress(float t) { return sinf(t * kPi - kHalfPi) * 0.5f + 0.5f; }
float mix_factor(float t)
{
    float m = 1.0f - t * 2.0f + 0.3f;
    return m < 0.0f ? 0.0f : (m > 1.0f ? 1.0f : m);
}
float in_curve(float t)
{
    const float m = mix_factor(t);
    return sin_progress(t) * m + t * (1.0f - m);
}
float out_curve(float t)
{
    const float m = mix_factor(1.0f - t);
    return sin_progress(t) * m + t * (1.0f - m);
}

// An Out curve for the first half and an In curve for the second.
template <class F>
float out_in(F out, F in, float t)
{
    if (t < 0.5f)
        return out(2.0f * t) * 0.5f;
    return in(2.0f * t - 1.0f) * 0.5f + 0.5f;
}

} // namespace

float ease(const dil::EasingCurve& c, float t)
{
    if (!(t > 0.0f))
        t = 0.0f;
    if (!(t < 1.0f))
        t = 1.0f;

    const float a = c.amplitude;
    const float p = c.period;
    const float o = c.overshoot;

    switch (c.type)
    {
    case Easing::Linear:    return t;

    case Easing::EaseIn:    return t <= 0.0f || t >= 1.0f ? t : cubic_bezier(0.42f, 0.0f, 1.0f, 1.0f, t);
    case Easing::EaseOut:   return t <= 0.0f || t >= 1.0f ? t : cubic_bezier(0.0f, 0.0f, 0.58f, 1.0f, t);
    case Easing::EaseInOut: return t <= 0.0f || t >= 1.0f ? t : cubic_bezier(0.42f, 0.0f, 0.58f, 1.0f, t);
    case Easing::Ease:      return t <= 0.0f || t >= 1.0f ? t : cubic_bezier(0.25f, 0.1f, 0.25f, 1.0f, t);

    case Easing::InQuad:     return in_quad(t);
    case Easing::OutQuad:    return out_quad(t);
    case Easing::InOutQuad:  return in_out_quad(t);
    case Easing::OutInQuad:  return out_in(out_quad, in_quad, t);

    case Easing::InCubic:    return in_cubic(t);
    case Easing::OutCubic:   return out_cubic(t);
    case Easing::InOutCubic: return in_out_cubic(t);
    case Easing::OutInCubic: return out_in(out_cubic, in_cubic, t);

    case Easing::InQuart:    return in_quart(t);
    case Easing::OutQuart:   return out_quart(t);
    case Easing::InOutQuart: return in_out_quart(t);
    case Easing::OutInQuart: return out_in(out_quart, in_quart, t);

    case Easing::InQuint:    return in_quint(t);
    case Easing::OutQuint:   return out_quint(t);
    case Easing::InOutQuint: return in_out_quint(t);
    case Easing::OutInQuint: return out_in(out_quint, in_quint, t);

    case Easing::InSine:     return in_sine(t);
    case Easing::OutSine:    return out_sine(t);
    case Easing::InOutSine:  return in_out_sine(t);
    case Easing::OutInSine:  return out_in(out_sine, in_sine, t);

    case Easing::InExpo:     return in_expo(t);
    case Easing::OutExpo:    return out_expo(t);
    case Easing::InOutExpo:  return in_out_expo(t);
    case Easing::OutInExpo:  return out_in(out_expo, in_expo, t);

    case Easing::InCirc:     return in_circ(t);
    case Easing::OutCirc:    return out_circ(t);
    case Easing::InOutCirc:  return in_out_circ(t);
    case Easing::OutInCirc:  return out_in(out_circ, in_circ, t);

    case Easing::InElastic:    return in_elastic(t, 0.0f, 1.0f, a, p);
    case Easing::OutElastic:   return out_elastic(t, 0.0f, 1.0f, a, p);
    case Easing::InOutElastic: return in_out_elastic(t, a, p);
    case Easing::OutInElastic: return out_in_elastic(t, a, p);

    case Easing::InBack:    return t >= 1.0f ? 1.0f : (t <= 0.0f ? 0.0f : in_back(t, o));
    case Easing::OutBack:   return t >= 1.0f ? 1.0f : (t <= 0.0f ? 0.0f : out_back(t, o));
    case Easing::InOutBack: return t >= 1.0f ? 1.0f : (t <= 0.0f ? 0.0f : in_out_back(t, o));
    case Easing::OutInBack:
        if (t <= 0.0f || t >= 1.0f)
            return t;
        return t < 0.5f ? out_back(2.0f * t, o) * 0.5f : in_back(2.0f * t - 1.0f, o) * 0.5f + 0.5f;

    case Easing::InBounce:    return in_bounce(t, a);
    case Easing::OutBounce:   return out_bounce(t, a);
    case Easing::InOutBounce: return in_out_bounce(t, a);
    case Easing::OutInBounce: return out_in_bounce(t, a);

    case Easing::InCurve:     return in_curve(t);
    case Easing::OutCurve:    return out_curve(t);
    case Easing::SineCurve:   return (sinf(t * kPi * 2.0f - kHalfPi) + 1.0f) * 0.5f;
    case Easing::CosineCurve: return (cosf(t * kPi * 2.0f - kHalfPi) + 1.0f) * 0.5f;

    case Easing::CubicBezier:
        if (!c.points || c.count < 4 || t <= 0.0f || t >= 1.0f)
            return t;
        return cubic_bezier(c.points[0], c.points[1], c.points[2], c.points[3], t);

    case Easing::Bezier:
        if (!c.points || c.count < 6)
            return t;
        return bezier_spline(c.points, c.count, t);
    }
    return t;
}

} // namespace dil_old
