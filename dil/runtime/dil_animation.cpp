// DIL animation elements: the clock every kind shares. See dil_animation.h.

#include "dil/runtime/dil_animation.h"

namespace dil {

float Animation::total() const
{
    const float d = duration();
    if (d < 0.0f || loops < 0)
        return -1.0f;
    return d * (float)loops;
}

void Animation::rewind(bool backward)
{
    loop_     = 0;
    begun_    = false;
    backward_ = backward;
}

float Animation::run(float ms)
{
    if (loops == 0)
        return ms;

    for (;;)
    {
        if (!begun_)
        {
            begin(backward_);
            begun_ = true;
        }
        const float left = advance(ms);
        if (left < 0.0f)
            return -1.0f;

        begun_ = false;
        ++loop_;
        if ((loops > 0 && loop_ >= loops) || stopping_)
            return left;

        // A pass that took no time -- a loop of actions -- would otherwise go
        // round forever inside one frame. It goes round once a frame instead.
        if (left >= ms)
            return -1.0f;
        ms = left;
    }
}

void Animation::run_to_end()
{
    if (!begun_)
        begin(backward_);
    finish();
    begun_ = false;
    ++loop_;
}

void Animation::start()
{
    if (running_ && !stopping_)
        return;   // starting a running animation does nothing
    running_  = true;
    paused_   = false;
    stopping_ = false;
    if (!live_)
        fresh_ = true;
    want_next_frame();   // it begins in the next one
}

void Animation::stop()
{
    if (!running_)
        return;
    if (always_run_to_end && live_ && !paused_)
    {
        stopping_ = true;   // the loop that is running ends it
        return;
    }
    running_    = false;
    paused_     = false;
    fresh_      = false;
    completing_ = false;
    stopping_   = false;
    if (live_)
        say_stop_ = true;   // `started` was said, so `stopped` is owed
    live_ = false;
    halted();
}

void Animation::restart()
{
    if (running_)
    {
        running_ = false;
        paused_  = false;
        if (live_)
            say_stop_ = true;
        live_ = false;
        halted();
    }
    stopping_   = false;
    completing_ = false;
    start();
}

void Animation::pause()
{
    if (running_)
        paused_ = true;
}

void Animation::resume()
{
    paused_ = false;
    if (running_)
        want_next_frame();
}

void Animation::complete()
{
    if (running_)
    {
        completing_ = true;
        want_next_frame();
    }
}

bool Animation::tick(float dt, bool settled)
{
    if (say_stop_)
    {
        say_stop_ = false;
        say(on_stopped, stopped_ctx);
    }
    if (!running_ || !settled)
        return false;

    if (fresh_)
    {
        fresh_ = false;
        live_  = true;
        rewind(start_backward);
        say(on_started, started_ctx);
        if (!running_)
            return false;   // its own handler stopped it
    }

    bool ended = false;
    if (completing_)
    {
        completing_ = false;
        run_to_end();
        ended = true;
    }
    else if (!paused_)
    {
        ended = run(dt * 1000.0f) >= 0.0f;
    }
    else
    {
        return false;
    }

    if (ended)
    {
        const bool asked = stopping_;
        running_  = false;
        live_     = false;
        stopping_ = false;
        say(on_stopped, stopped_ctx);
        if (!asked)
            say(on_finished, finished_ctx);
    }
    else if (fast_)
    {
        want_fast_frame();   // the next one can be a fast frame (dil_fast.h)
    }
    else
    {
        want_next_frame();
    }
    return true;
}

void Animation::set_fast(Item* const* items, int count, uint8_t fields)
{
    fast_items_.assign(items, items + count);
    fast_fields_ = fields;
    static const FastAnimOps kOps = {
        [](Animation* a, float dt) { return a->tick(dt, true); },
        [](const Animation* a, float ms) { return a->fast_steppable(ms); },
        [](const Animation* a) { return a->fast_rest_ms(); },
    };
    if (!fast_)
    {
        fast_ = true;
        fast_register(this, &kOps);
    }
}

void Animation::set_fast_native(void (*targets)(void*, std::vector<Item*>&), void (*apply)(void*), void* ctx,
                                uint8_t fields)
{
    fast_targets_ = targets;
    fast_apply_   = apply;
    fast_ctx_     = ctx;
    set_fast(nullptr, 0, fields);
}

bool Animation::fast_steppable(float ms) const
{
    if (!running_ || paused_)
        return true;   // a fast frame does nothing to it
    if (fresh_ || say_stop_ || completing_ || stopping_ || !live_ || group)
        return false;
    if (loops < 0)
        return true;
    // A step that reaches the end finishes it, and `finished` is the
    // component's to say.
    const float rest = fast_rest_ms();
    return rest >= 0.0f && ms < rest;
}

float Animation::fast_rest_ms() const
{
    if (loops < 0)
        return -1.0f;
    // The time left in this pass and the loops after it.
    const float d       = duration();
    const float elapsed = begun_ ? pass_elapsed() : 0.0f;
    if (d <= 0.0f || elapsed < 0.0f)
        return -1.0f;
    return (d - elapsed) + d * (float)(loops - loop_ - 1);
}

} // namespace dil
