// DIL animation elements: NumberAnimation, ColorAnimation and
// RotationAnimation, and what SpringAnimation and SmoothedAnimation share with
// them. See dil_animation.h.

#include "dil/runtime/dil_animation.h"

#include <math.h>

namespace dil {

void PropertyAnimation::set_props(const AnimProp* props, int count, void* self)
{
    props_ = props;
    count_ = count;
    self_  = self;
    at_.assign((size_t)count, 0);
    int n = 0;
    for (int i = 0; i < count; ++i)
    {
        at_[(size_t)i] = n;
        n += chan(i);
    }
    from_.assign((size_t)n, 0.0f);
    to_.assign((size_t)n, 0.0f);
    end_.assign((size_t)n, 0.0f);
}

void PropertyAnimation::begin(bool)
{
    const int own = width();
    float     given[4];
    for (int i = 0; i < count_; ++i)
    {
        const int    w = chan(i);
        float* const f = &from_[(size_t)at(i)];
        float* const t = &to_[(size_t)at(i)];
        float* const e = &end_[(size_t)at(i)];

        // Unwritten, `from` is wherever the property is as the pass starts. `to`
        // unwritten is where a Behavior's change is going, and otherwise where
        // the property is too. What is written fills the animation's own floats;
        // a width's second one, its fraction, goes to 0.
        float here[4], aim_at[4];
        props_[i].read(self_, here);
        const bool has_from = from_value(given);
        for (int k = 0; k < w; ++k)
            f[k] = has_from ? (k < own ? given[k] : 0.0f) : here[k];
        const bool has_to  = to_value(given);
        const bool has_aim = !has_to && props_[i].target && props_[i].target(self_, aim_at);
        for (int k = 0; k < w; ++k)
            t[k] = e[k] = has_to ? (k < own ? given[k] : 0.0f) : has_aim ? aim_at[k] : here[k];
        aim(f, t);
    }
    elapsed_ = 0.0f;
}

void PropertyAnimation::put(float k)
{
    float v[4];
    for (int i = 0; i < count_; ++i)
    {
        const float* const f = &from_[(size_t)at(i)];
        const float* const t = &to_[(size_t)at(i)];
        for (int c = 0; c < chan(i); ++c)
            v[c] = f[c] + (t[c] - f[c]) * k;
        write(i, v);
    }
}

float PropertyAnimation::advance(float d)
{
    elapsed_ += d;
    if (ms <= 0.0f || elapsed_ >= ms)
    {
        finish();
        return ms <= 0.0f ? elapsed_ : elapsed_ - ms;
    }
    // Backwards -- in a reversed transition -- the value still goes from
    // `from` to `to`, but along the curve with its time run back: the
    // 1 - e(1 - t), so a transition that eased in on the way there eases out on
    // the way back.
    const float p = elapsed_ / ms;
    put(backward() ? 1.0f - ease(easing, 1.0f - p) : ease(easing, p));
    return -1.0f;
}

void PropertyAnimation::finish()
{
    // Exactly the end, not wherever the curve's arithmetic leaves it.
    for (int i = 0; i < count_; ++i)
        write(i, &end_[(size_t)at(i)]);
}

void RotationAnimation::aim(const float* start, float* end) const
{
    // Each case is the obvious loop ("add full turns until the difference has
    // the right sign") in closed form, so an end a million degrees off costs
    // one ceil rather than thousands of rounds. A positive multiple of 360 is
    // deliberately kept: `to: 720` clockwise means two whole turns.
    const float diff = end[0] - start[0];
    switch (direction)
    {
    case Direction::Clockwise:
        if (diff < 0.0f)
            end[0] += 360.0f * ceilf(-diff / 360.0f);
        break;
    case Direction::Counterclockwise:
        if (diff > 0.0f)
            end[0] -= 360.0f * ceilf(diff / 360.0f);
        break;
    case Direction::Shortest:
        if (diff > 180.0f)
            end[0] -= 360.0f * ceilf((diff - 180.0f) / 360.0f);
        else if (diff < -180.0f)
            end[0] += 360.0f * ceilf((-diff - 180.0f) / 360.0f);
        break;
    default:
        break;
    }
}

} // namespace dil
