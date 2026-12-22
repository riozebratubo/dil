// DIL easing curves: how far along an animation is, bent.
//
// Every curve Easing names, with its amplitude, period and overshoot, and
// its multi-segment bezierCurve; and the CSS cubic-bezier() that Slint's names
// and DIL's ease-in, ease-out and ease-in-out are. Each draws the same line it
// draws; dil_easing.cpp says how.
//
// `ease()` is its own translation unit, dil_easing.cpp, which a UI that
// animates nothing does not link.
#pragma once

#include <stdint.h>

namespace dil {

enum class Easing : uint8_t
{
    Linear,

    // CSS's curves, by CSS's names: cubic-beziers, not InQuad and the
    // rest. `ease` is CSS's default.
    EaseIn,
    EaseOut,
    EaseInOut,
    Ease,

    InQuad,    OutQuad,    InOutQuad,    OutInQuad,
    InCubic,   OutCubic,   InOutCubic,   OutInCubic,
    InQuart,   OutQuart,   InOutQuart,   OutInQuart,
    InQuint,   OutQuint,   InOutQuint,   OutInQuint,
    InSine,    OutSine,    InOutSine,    OutInSine,
    InExpo,    OutExpo,    InOutExpo,    OutInExpo,
    InCirc,    OutCirc,    InOutCirc,    OutInCirc,
    InElastic, OutElastic, InOutElastic, OutInElastic,
    InBack,    OutBack,    InOutBack,    OutInBack,
    InBounce,  OutBounce,  InOutBounce,  OutInBounce,
    InCurve,   OutCurve,   SineCurve,    CosineCurve,

    // CSS's cubic-bezier(x1, y1, x2, y2): `points` holds the four numbers.
    CubicBezier,

    // easing.bezierCurve: segments of three points each -- two control
    // points and an end point -- the last of which is (1, 1). `points` holds
    // six numbers a segment.
    Bezier,
};

// A curve and what shapes it. The defaults are the usual ones.
struct EasingCurve
{
    Easing         type      = Easing::Linear;
    float          amplitude = 1.0f;       // Elastic and Bounce
    float          period    = 0.3f;       // Elastic
    float          overshoot = 1.70158f;   // Back
    const float*   points    = nullptr;    // CubicBezier and Bezier
    uint16_t       count     = 0;          // how many numbers `points` holds

    EasingCurve() = default;
    constexpr EasingCurve(Easing e) : type(e) {}
    constexpr EasingCurve(Easing e, float a, float p, float o, const float* pts = nullptr,
                          uint16_t n = 0)
        : type(e), amplitude(a), period(p), overshoot(o), points(pts), count(n) {}
};

// Progress `t`, 0 to 1, bent along the curve. Outside 0..1 it is clamped first,
// so only the curve itself -- Back, Elastic -- ever leaves 0..1.
float ease(const EasingCurve& c, float t);

inline float ease(Easing e, float t)
{
    return ease(EasingCurve(e), t);
}

} // namespace dil
