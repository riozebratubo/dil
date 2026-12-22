// DIL - the points Material 3 Expressive's progress pieces are drawn from:
// a wave along a line or round a circle, and the seven
// shapes the LoadingIndicator morphs through.
//
// Header-only and inline: only a screen that draws one of them (the controls'
// LoadingIndicator, Material You's ProgressTrack and BusySpinner) includes it,
// and the points are a polyline a Shape's PathPolyline strokes or fills.
//
// The shapes are radial functions -- a radius for each angle -- sampled at the
// same angles, so a morph is the radii blended point by point. Material's own
// RoundedPolygon morphs match features instead; at 48 dp the two look alike.
#pragma once

#include <math.h>

#include <vector>

#include "dil/runtime/dil.h"

namespace dil {
namespace expressive {

constexpr float kPi = 3.14159265358979f;

// A sine wave from x0 to x1 about the line y, `amp` high, a crest every
// `wavelength`, moved `phase` (0..1 of a wavelength) along. The amplitude
// ramps in over the first wavelength and out over the last when `ramp` is set,
// as the determinate indicator's does near 0 and 1.
inline std::vector<Point> wave_line(float x0, float x1, float y, float amp, float wavelength, float phase,
                                    bool ramp)
{
    std::vector<Point> pts;
    if (x1 <= x0)
        return pts;
    if (wavelength < 1.0f)
        wavelength = 1.0f;
    const float step = 1.5f;
    const int   n    = (int)ceilf((x1 - x0) / step);
    pts.reserve((size_t)n + 1);
    for (int i = 0; i <= n; ++i)
    {
        const float x = i == n ? x1 : x0 + step * (float)i;
        float       a = amp;
        if (ramp)
        {
            const float in  = (x - x0) / wavelength;
            const float out = (x1 - x) / wavelength;
            const float k   = fminf(1.0f, fminf(in, out));
            a *= k < 0.0f ? 0.0f : k;
        }
        pts.push_back(Point{ x, y + a * sinf(2.0f * kPi * (x / wavelength - phase)) });
    }
    return pts;
}

// An arc of the circle about (cx, cy), radius r, from `start` turning
// `sweep` degrees clockwise (0 is up), its radius waving `amp` with
// `waves` crests round a whole circle, moved `phase` (0..1).
inline std::vector<Point> wave_arc(float cx, float cy, float r, float start, float sweep, float amp,
                                   float waves, float phase)
{
    std::vector<Point> pts;
    if (sweep <= 0.0f)
        return pts;
    const int n = (int)ceilf(sweep / 3.0f) + 1;
    pts.reserve((size_t)n + 1);
    for (int i = 0; i <= n; ++i)
    {
        const float deg = start + sweep * (float)i / (float)n;
        const float th  = deg * kPi / 180.0f;
        const float rr  = r + amp * sinf(2.0f * kPi * (waves * deg / 360.0f - phase));
        pts.push_back(Point{ cx + rr * sinf(th), cy - rr * cosf(th) });
    }
    return pts;
}

// One of the LoadingIndicator's shapes, as its radius at angle `th` (radians),
// 1 at its widest: 0 soft burst, 1 nine-sided cookie, 2 pentagon, 3 pill,
// 4 sunny, 5 four-sided cookie, 6 oval -- Material's order.
inline float shape_radius(int shape, float th)
{
    auto lobes = [&](int k, float depth, float sharp) {
        float c = 0.5f + 0.5f * cosf((float)k * th);
        c       = powf(c, sharp);
        return 1.0f - depth + depth * c;
    };
    auto ellipse = [&](float b, float turn) {
        const float t = th - turn;
        const float c = cosf(t), s = sinf(t) / b;
        return 1.0f / sqrtf(c * c + s * s);
    };
    switch (((shape % 7) + 7) % 7)
    {
    case 0: return lobes(10, 0.16f, 1.6f);
    case 1: return lobes(9, 0.12f, 1.0f);
    case 2:
    {
        const int   n  = 5;
        const float seg = 2.0f * kPi / (float)n;
        float       a  = fmodf(th + kPi * 0.5f, seg);
        if (a < 0.0f)
            a += seg;
        const float poly = cosf(kPi / (float)n) / cosf(a - kPi / (float)n);
        return 0.75f * poly + 0.25f * 0.92f;   // the corners rounded off
    }
    case 3: return ellipse(0.58f, kPi * 0.25f);
    case 4: return lobes(8, 0.2f, 2.2f);
    case 5: return lobes(4, 0.18f, 1.0f);
    default: return ellipse(0.82f, -kPi * 0.25f);
    }
}

// loading_points() samples at these angles every animated frame, and the
// radius depends only on the shape and the angle -- the turn is applied after
// -- so the seven outlines are sampled once into a table and a frame is two
// lookups and a blend per point instead of shape_radius()'s powf and cosf
// twice per point (controls audit 2026-10-18: 24 us -> table per instance).
constexpr int kLoadingPoints = 96;

inline const float* loading_shape_table(int shape)
{
    static const std::vector<float> tab = [] {
        std::vector<float> v((size_t)7 * (kLoadingPoints + 1));
        for (int s = 0; s < 7; ++s)
            for (int i = 0; i <= kLoadingPoints; ++i)
                v[(size_t)s * (kLoadingPoints + 1) + i] =
                    shape_radius(s, 2.0f * kPi * (float)i / (float)kLoadingPoints);
        return v;
    }();
    return &tab[(size_t)(((shape % 7) + 7) % 7) * (kLoadingPoints + 1)];
}

// The unit circle at the same angles, for the same reason: a frame turns the
// whole outline by one angle, so it needs that angle's sine and cosine once,
// not a sinf and a cosf per point (194 a frame; controls review 24).
inline const float* loading_circle_table()
{
    static const std::vector<float> tab = [] {
        std::vector<float> v((size_t)2 * (kLoadingPoints + 1));
        for (int i = 0; i <= kLoadingPoints; ++i)
        {
            const float th = 2.0f * kPi * (float)i / (float)kLoadingPoints;
            v[(size_t)2 * i]     = cosf(th);
            v[(size_t)2 * i + 1] = sinf(th);
        }
        return v;
    }();
    return tab.data();
}

// The outline at time `t` (0..7, a shape a unit): shape floor(t) morphing to
// the next, with a spring's overshoot, the whole turning as it goes; centred
// in w x h, `scale` of its shorter side across.
// Shape `from` blended `e` of the way to the next, turned by `turn` radians;
// centred in w x h, `scale` of its shorter side across.
inline std::vector<Point> loading_outline(int from, float e, float turn, float w, float h, float scale)
{
    const float R    = 0.5f * fminf(w, h) * scale;
    const float cx = w * 0.5f, cy = h * 0.5f;
    const int   n  = kLoadingPoints;
    const float* ta = loading_shape_table(from);
    const float* tb = loading_shape_table(from + 1);
    const float* uc = loading_circle_table();
    // cos(th + turn) and sin(th + turn) from the table and the one turn.
    const float ct = cosf(turn), st = sinf(turn);
    std::vector<Point> pts;
    pts.reserve((size_t)n + 1);
    for (int i = 0; i <= n; ++i)
    {
        const float a  = ta[i];
        const float b  = tb[i];
        const float r  = R * (a + (b - a) * e);
        const float c  = uc[2 * i], s = uc[2 * i + 1];
        pts.push_back(Point{ cx + r * (c * ct - s * st), cy + r * (s * ct + c * st) });
    }
    return pts;
}

inline std::vector<Point> loading_points(float t, float w, float h, float scale)
{
    const int   from = (int)floorf(t);
    float       p    = t - (float)from;
    // Morph in the first 60% of each unit, then hold: a spring that settles.
    float m = p / 0.6f;
    if (m > 1.0f)
        m = 1.0f;
    const float e = 1.0f - expf(-6.0f * m) * cosf(9.0f * m);   // overshoots a little, settles at 1
    const float turn = (float)from * (2.0f * kPi / 7.0f) * 1.4f + e * 0.9f + p * 0.35f;
    return loading_outline(from, e, turn, w, h, scale);
}

// The spring of a morph `m` (0..1) of the way through: overshoots a little and
// ends at exactly 1, so the next shape starts where this one stopped.
inline float loading_spring(float m)
{
    m = fmaxf(0.0f, fminf(m, 1.0f));
    static const float end = 1.0f - expf(-6.0f) * cosf(9.0f);
    return (1.0f - expf(-6.0f * m) * cosf(9.0f * m)) / end;
}

// What LoadingIndicator draws (review 2026-11-22e): shape `shape` morphing
// `m` of the way to the next, turned a seventh of a circle for each shape it
// has been and by the spring as it morphs -- seven make one whole turn, so
// shape 6 into 0 is seamless. The steady turn is not here: the control turns
// the outline with a RotationAnimator, so the outline is the same while a
// shape holds and those frames are fast frames (only the turn is drawn
// again), where loading_points() above rebuilt the screen every frame.
inline std::vector<Point> loading_morph_points(int shape, float m, float w, float h, float scale)
{
    const int   from = ((shape % 7) + 7) % 7;
    const float e    = loading_spring(m);
    const float turn = ((float)from + e) * (2.0f * kPi / 7.0f);
    return loading_outline(from, e, turn, w, h, scale);
}

} // namespace expressive
} // namespace dil
