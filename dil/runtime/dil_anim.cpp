// DIL animation: advancing a value. See dil_anim.h; the curves are dil_easing.cpp.
//
// Its own translation unit, so a UI that animates nothing links none of it.

#include "dil/runtime/dil_anim.h"

#include <math.h>

namespace dil {
namespace {

// How far back a delay's count may reach before the step that starts it
// (Anim::step): a frame or two at the slowest, never an idle spell -- as a
// Timer's.
constexpr double kFreshAsk = 0.1;

// Which way iteration `k` runs: forwards, or from the end back to the start.
bool forwards(uint8_t direction, int k)
{
    switch (direction)
    {
    case 1:  return false;           // reverse
    case 2:  return (k & 1) == 0;    // alternate
    case 3:  return (k & 1) == 1;    // alternate-reverse
    default: return true;
    }
}

} // namespace

bool Anim::step(float dt)
{
    if (!running_)
        return false;

    if (delay_ > 0.0f && !frame_serial())
    {
        // No frame clock (a program that never says a frame began): the dt
        // it is given, as it always was.
        delay_ -= dt * 1000.0f;
        if (delay_ > 0.0f)
        {
            want_frame_in(delay_ / 1000.0f);
            return false;
        }
        elapsed_ = -delay_;
        delay_   = 0.0f;
    }
    else if (delay_ > 0.0f)
    {
        // Still waiting out its delay. It sleeps until then, so fast frames
        // may draw meanwhile, and they step nothing here: measured on the
        // frame clock, as a sum of dt would come up short. Asked in this
        // frame (a binding, before the steps): this frame's dt counts, as it
        // always did, but no more than a frame or two of it. Asked in the
        // frame before, after its steps (a handler): from that frame. Older:
        // a call between frames after an idle spell, whose time is stale.
        const double now = frame_time();
        if (delay_from_ < 0.0)
        {
            if (delay_asked_ < 0.0 || delay_asked_ == now)
                delay_from_ = now - fmin((double)dt, kFreshAsk);
            else if (delay_asked_ < now && now - delay_asked_ <= kFreshAsk)
                delay_from_ = delay_asked_;
            else
                delay_from_ = now;
        }
        const double past = (now - delay_from_) * 1000.0 - (double)delay_;
        if (past < -1e-3)
        {
            want_frame_in(-past / 1000.0);
            return false;
        }
        delay_   = 0.0f;
        elapsed_ = (float)(past > 0.0 ? past : 0.0);   // what this frame ran on past it
    }
    else
    {
        elapsed_ += dt * 1000.0f;
    }

    // One that repeats forever keeps its time within two iterations (two, so
    // an alternate one stays on the same leg): a float of ms that only grew
    // lost the frame's dt to rounding -- choppy after a day or two, stopped
    // after about six (review 2026-11-02h). An app left running, an alarm
    // clock's spinner.
    if (iterations_ < 0 && ms_ > 0.0f && elapsed_ >= 2.0f * ms_)
        elapsed_ = fmodf(elapsed_, 2.0f * ms_);

    const float t = ms_ > 0.0f ? elapsed_ / ms_ : (float)(iterations_ > 0 ? iterations_ : 1);
    if (iterations_ >= 0 && t >= (float)(iterations_ > 0 ? iterations_ : 1))
    {
        // Exactly where the last iteration ends, not wherever float rounding
        // leaves it.
        const int  last = (iterations_ > 0 ? iterations_ : 1) - 1;
        const bool fwd  = forwards(direction_, last);
        for (int i = 0; i < n_; ++i)
            cur_[i] = fwd ? to_[i] : from_[i];
        running_ = false;
        return true;
    }

    const int   k = (int)t;
    const float p = t - (float)k;
    const float e = ease(easing_, forwards(direction_, k) ? p : 1.0f - p);
    for (int i = 0; i < n_; ++i)
        cur_[i] = from_[i] + (to_[i] - from_[i]) * e;
    want_next_frame();
    return true;
}

} // namespace dil
