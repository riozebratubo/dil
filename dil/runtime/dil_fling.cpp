// DIL device runtime: Android's fling curve. See dil_fling.h.
//
// A transcription of android.widget.OverScroller.SplineOverScroller, constants
// and all, so that the numbers can be checked against the platform rather than
// tuned by eye.

#include "dil/runtime/dil_fling.h"

#include <math.h>

namespace dil {
namespace fling {
namespace {

constexpr int kSamples = 100;   // OverScroller's NB_SAMPLES

// Where the two tension lines cross, and ViewConfiguration's scroll friction.
constexpr float kInflexion = 0.35f;
constexpr float kFriction  = 0.015f;

constexpr float kStartTension = 0.5f;
constexpr float kEndTension   = 1.0f;
constexpr float kP1           = kStartTension * kInflexion;
constexpr float kP2           = 1.0f - kEndTension * (1.0f - kInflexion);

// OverScroller's DECELERATION_RATE: ln(0.78) / ln(0.9), about 2.358.
float rate()
{
    static const float r = logf(0.78f) / logf(0.9f);
    return r;
}

// The spline OverScroller builds once when it is first loaded: for each
// hundredth of the duration, the share of the distance covered by then. The
// lower bound of the search carries from one sample to the next, since the
// curve only ever climbs -- which is how the platform does it too.
const float* table()
{
    static float spline[kSamples + 1];
    static bool  made = false;
    if (made)
        return spline;

    float x_min = 0.0f;
    for (int i = 0; i < kSamples; ++i)
    {
        const float alpha = (float)i / (float)kSamples;

        float x_max = 1.0f;
        float x     = 0.0f;
        float coef  = 0.0f;
        for (int guard = 0; guard < 64; ++guard)
        {
            x    = x_min + (x_max - x_min) / 2.0f;
            coef = 3.0f * x * (1.0f - x);
            const float tx = coef * ((1.0f - x) * kP1 + x * kP2) + x * x * x;
            if (fabsf(tx - alpha) < 1e-5f)
                break;
            if (tx > alpha)
                x_max = x;
            else
                x_min = x;
        }
        spline[i] = coef * ((1.0f - x) * kStartTension + x) + x * x * x;
    }
    spline[kSamples] = 1.0f;
    made = true;
    return spline;
}

// SensorManager.GRAVITY_EARTH, in inches a second squared, over the screen's
// dots per inch, with the platform's fudge factor of 0.84.
float physical(float scale)
{
    const float dp  = scale > 0.0f ? scale : 1.0f;
    const float ppi = 160.0f * dp;
    return 9.80665f * 39.37f * ppi * 0.84f;
}

// OverScroller's getSplineDeceleration().
float deceleration(float velocity_px, float scale)
{
    const float v = velocity_px > 1.0f ? velocity_px : 1.0f;
    return logf(kInflexion * v / (kFriction * physical(scale)));
}

} // namespace

float duration(float velocity_px, float scale)
{
    // The platform's is in milliseconds: 1000 * exp(l / (RATE - 1)).
    return expf(deceleration(velocity_px, scale) / (rate() - 1.0f));
}

float distance(float velocity_px, float scale)
{
    const float l = deceleration(velocity_px, scale);
    return kFriction * physical(scale) * expf(rate() / (rate() - 1.0f) * l);
}

void sample(float t, float& d, float& v)
{
    if (t >= 1.0f)
    {
        d = 1.0f;
        v = 0.0f;
        return;
    }
    if (t < 0.0f)
        t = 0.0f;

    const float* const s     = table();
    const int          index = (int)((float)kSamples * t);
    const float        t_inf = (float)index / (float)kSamples;

    v = (s[index + 1] - s[index]) * (float)kSamples;
    d = s[index] + (t - t_inf) * v;
}

} // namespace fling
} // namespace dil
