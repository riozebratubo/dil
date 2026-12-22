// DIL easing curves. See dil_easing.h.
//
// Every curve is written from what it is -- a power, a quarter turn, a
// parabola's bounces -- and drawn so that the same numbers written here and
// in DIL move a value along the same line: tests/runtime-anim-states's tests hold each one to
// the reference tables. The curves' names and
// shapes go back to Robert Penner's easing equations. Float rather than double:
// the difference is far below a pixel.

#include "dil/runtime/dil_easing.h"

#include <math.h>

namespace dil {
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

// ---- named curves -----------------------------------------------------
//
// Each family is one "in" shape: f(t) leaves 0 slowly and reaches 1. The other
// three are made from it: "out" is f turned end for end, 1 - f(1 - t); "in-out"
// runs f over the first half and "out" over the second; "out-in" runs them the
// other way round. Where DIL draws a family its own way, that is said with it,
// and dil-v8's tests hold every curve to the reference tables (golden_easing.h).

// Turned end for end.
template <class F>
float mirrored(F in, float t)
{
    return 1.0f - in(1.0f - t);
}

// `first` over [0, 1/2), `second` over [1/2, 1], each squeezed into its half.
template <class F, class G>
float halves(F first, G second, float t)
{
    if (t < 0.5f)
        return 0.5f * first(2.0f * t);
    return 0.5f + 0.5f * second(2.0f * t - 1.0f);
}

// A family given by its "in" shape.
template <class F>
float family(F in, int form, float t)   // form: 0 in, 1 out, 2 in-out, 3 out-in
{
    auto out = [&](float u) { return mirrored(in, u); };
    switch (form)
    {
    case 0:  return in(t);
    case 1:  return out(t);
    case 2:  return halves(in, out, t);
    default: return halves(out, in, t);
    }
}

float power(float t, int n)
{
    float r = t;
    for (int i = 1; i < n; ++i)
        r *= t;
    return r;
}

// Sine: a quarter turn of a cosine; it reaches 1 exactly.
float sine_in(float t) { return t >= 1.0f ? 1.0f : 1.0f - cosf(kHalfPi * t); }

// Circ: a quarter circle.
float circ_in(float t) { return 1.0f - sqrtf(1.0f - t * t); }

// Back: a cubic that dips below 0 by an amount `overshoot` sets.
float back_in(float t, float overshoot) { return t * t * ((overshoot + 1.0f) * t - overshoot); }

// Expo: doubles ten times over the move. it starts a thousandth below its
// curve and lifts "out" by a thousandth, so each meets its far end; the ends
// themselves are exact.
float expo_in(float t)
{
    if (t <= 0.0f || t >= 1.0f)
        return t <= 0.0f ? 0.0f : 1.0f;
    return exp2f(10.0f * t - 10.0f) - 0.001f;
}
float expo_out(float t)
{
    return t >= 1.0f ? 1.0f : 1.001f * (1.0f - exp2f(-10.0f * t));
}
float expo_in_out(float t)
{
    if (t <= 0.0f || t >= 1.0f)
        return t <= 0.0f ? 0.0f : 1.0f;
    if (t < 0.5f)
        return 0.5f * expo_in(2.0f * t);
    // The second half is stretched by 1.0005 so it meets 1.
    return 1.0005f - 0.50025f * exp2f(10.0f - 20.0f * t);
}

// Elastic: a sine `period` long whose swing grows 2^10-fold over the move,
// rising to `size`. A swing smaller than the move is made the move's size, and
// the sine is shifted so the curve ends where it should.
float elastic_shift(float size, float& swing, float period)
{
    if (swing < size)
        swing = size;
    return period / (2.0f * kPi) * asinf(size / swing);
}
float elastic_in(float t, float size, float swing, float period)
{
    if (t <= 0.0f || t >= 1.0f)
        return t <= 0.0f ? 0.0f : size;
    const float shift = elastic_shift(size, swing, period);
    const float u     = t - 1.0f;
    return -swing * exp2f(10.0f * u) * sinf(2.0f * kPi * (u - shift) / period);
}
float elastic_out(float t, float size, float swing, float period)
{
    if (t <= 0.0f || t >= 1.0f)
        return t <= 0.0f ? 0.0f : size;
    const float shift = elastic_shift(size, swing, period);
    return size + swing * exp2f(-10.0f * t) * sinf(2.0f * kPi * (t - shift) / period);
}

// Bounce, as an "out": a fall onto `size` by t = 4/11, then three bounces 1/4,
// 1/16 and 1/64 as high, scaled by `amplitude`, landing at 8/11, 10/11 and 1.
// Every arc is the same parabola, (11/4)^2 steep.
float bounce_out(float t, float size, float amplitude)
{
    const float steep = (11.0f / 4.0f) * (11.0f / 4.0f);
    if (t >= 1.0f)
        return size;
    if (t < 4.0f / 11.0f)
        return size * steep * t * t;
    struct Arc { float lands, top, height; };
    static const Arc kArcs[] = {
        { 8.0f / 11.0f, 6.0f / 11.0f, 1.0f / 4.0f },
        { 10.0f / 11.0f, 9.0f / 11.0f, 1.0f / 16.0f },
        { 1.0f, 21.0f / 22.0f, 1.0f / 64.0f },
    };
    for (const Arc& a : kArcs)
        if (t < a.lands || &a == &kArcs[2])
        {
            const float d = t - a.top;
            return size - amplitude * (a.height - steep * d * d);
        }
    return size;
}

// InCurve and OutCurve: a half cosine blended into a straight line, the
// cosine's share falling from all to none between t = 0.15 and 0.65 (InCurve)
// or rising over the mirror of that (OutCurve).
float curve_blend(float t, float share_at)
{
    const float s     = 0.5f - 0.5f * cosf(kPi * t);
    float       share = 1.3f - 2.0f * share_at;
    share             = share < 0.0f ? 0.0f : (share > 1.0f ? 1.0f : share);
    return t + share * (s - t);
}

} // namespace

float ease(const EasingCurve& c, float t)
{
    if (!(t > 0.0f))
        t = 0.0f;
    if (!(t < 1.0f))
        t = 1.0f;

    // A negative amplitude, period or overshoot is "not set": the default.
    const float a = c.amplitude < 0.0f ? 1.0f : c.amplitude;
    const float p = c.period < 0.0f ? 0.3f : c.period;
    const float o = c.overshoot < 0.0f ? 1.70158f : c.overshoot;
    const int   type = (int)c.type;

    // The twelve families laid out in fours: in, out, in-out, out-in.
    auto form = [&](Easing first) { return type - (int)first; };

    switch (c.type)
    {
    case Easing::Linear:    return t;

    case Easing::EaseIn:    return t <= 0.0f || t >= 1.0f ? t : cubic_bezier(0.42f, 0.0f, 1.0f, 1.0f, t);
    case Easing::EaseOut:   return t <= 0.0f || t >= 1.0f ? t : cubic_bezier(0.0f, 0.0f, 0.58f, 1.0f, t);
    case Easing::EaseInOut: return t <= 0.0f || t >= 1.0f ? t : cubic_bezier(0.42f, 0.0f, 0.58f, 1.0f, t);
    case Easing::Ease:      return t <= 0.0f || t >= 1.0f ? t : cubic_bezier(0.25f, 0.1f, 0.25f, 1.0f, t);

    case Easing::InQuad: case Easing::OutQuad: case Easing::InOutQuad: case Easing::OutInQuad:
        return family([](float u) { return power(u, 2); }, form(Easing::InQuad), t);
    case Easing::InCubic: case Easing::OutCubic: case Easing::InOutCubic: case Easing::OutInCubic:
        return family([](float u) { return power(u, 3); }, form(Easing::InCubic), t);
    case Easing::InQuart: case Easing::OutQuart: case Easing::InOutQuart: case Easing::OutInQuart:
        return family([](float u) { return power(u, 4); }, form(Easing::InQuart), t);
    case Easing::InQuint: case Easing::OutQuint: case Easing::InOutQuint: case Easing::OutInQuint:
        return family([](float u) { return power(u, 5); }, form(Easing::InQuint), t);
    case Easing::InSine: case Easing::OutSine: case Easing::InOutSine: case Easing::OutInSine:
        return family(sine_in, form(Easing::InSine), t);
    case Easing::InCirc: case Easing::OutCirc: case Easing::InOutCirc: case Easing::OutInCirc:
        return family(circ_in, form(Easing::InCirc), t);

    case Easing::InExpo:    return expo_in(t);
    case Easing::OutExpo:   return expo_out(t);
    case Easing::InOutExpo: return expo_in_out(t);
    case Easing::OutInExpo: return halves(expo_out, expo_in, t);

    case Easing::InElastic:    return elastic_in(t, 1.0f, a, p);
    case Easing::OutElastic:   return elastic_out(t, 1.0f, a, p);
    case Easing::InOutElastic:
        return halves([&](float u) { return elastic_in(u, 1.0f, a, p); },
                      [&](float u) { return elastic_out(u, 1.0f, a, p); }, t);
    case Easing::OutInElastic:
        // Each half is a move of size 1/2 in its own right, not a whole one squeezed.
        if (t < 0.5f)
            return elastic_out(2.0f * t, 0.5f, a, p);
        return 0.5f + elastic_in(2.0f * t - 1.0f, 0.5f, a, p);

    case Easing::InBack: case Easing::OutBack: case Easing::InOutBack: case Easing::OutInBack:
    {
        if (t <= 0.0f || t >= 1.0f)
            return t;
        // In-out dips by a 1.525 times larger overshoot.
        const float s = c.type == Easing::InOutBack ? o * 1.525f : o;
        return family([s](float u) { return back_in(u, s); }, form(Easing::InBack), t);
    }

    case Easing::InBounce:    return mirrored([a](float u) { return bounce_out(u, 1.0f, a); }, t);
    case Easing::OutBounce:   return bounce_out(t, 1.0f, a);
    case Easing::InOutBounce:
        return halves([a](float u) { return mirrored([a](float v) { return bounce_out(v, 1.0f, a); }, u); },
                      [a](float u) { return bounce_out(u, 1.0f, a); }, t);
    case Easing::OutInBounce:
        // As with elastic, each half bounces a move of size 1/2.
        if (t < 0.5f)
            return bounce_out(2.0f * t, 0.5f, a);
        return 1.0f - bounce_out(2.0f - 2.0f * t, 0.5f, a);

    case Easing::InCurve:     return curve_blend(t, t);
    case Easing::OutCurve:    return curve_blend(t, 1.0f - t);
    case Easing::SineCurve:   return 0.5f - 0.5f * cosf(2.0f * kPi * t);   // up and back down
    case Easing::CosineCurve: return 0.5f + 0.5f * sinf(2.0f * kPi * t);   // from the middle, up, down, back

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

} // namespace dil
