// DIL's Timer. See dil.h for what it is and why it drops missed intervals.
//
// Its own translation unit, so a screen that declares no Timer references none
// of these symbols and --gc-sections drops the lot.

#include "dil/runtime/dil.h"

#include <math.h>
#include <vector>

namespace dil {

namespace {

// How far back a Timer's count may reach before the tick that starts it
// (Timer::tick): a frame or two at the slowest, never an idle spell.
constexpr double kFreshStart = 0.1;
// The longest dt that is one frame's and not a wait for something to happen:
// 20 frames a second.
constexpr double kOneFrame = 0.05;

// Every Timer alive. Never freed: a Timer in a static outlives any order the
// statics would be torn down in.
std::vector<Timer*>& all_timers()
{
    static std::vector<Timer*>* v = new std::vector<Timer*>;
    return *v;
}

// What the tree did not reach this frame -- a Timer in a hidden item, a closed
// popup, an overlay -- counts on. One the tree ticked has this
// frame's serial and is passed over. By index, and re-read each time round: a
// handler may make or drop Timers.
void sweep(const Ctx& c)
{
    if (frame_serial() == 0)
        return;   // no frames counted: nothing tells the tree's ticks from these
    std::vector<Timer*>& v = all_timers();
    for (size_t i = 0; i < v.size(); ++i)
        v[i]->tick(c);
}

// A Timer's count starts at a tick, and a frame's ticks come before the last
// of its recomputes: one a binding turned on after them, or gave another
// interval, waits for the next frame's -- which nothing asked for. On a host
// that sleeps until asked, a Button's second autoRepeat came after its delay
// instead of its interval (the old wait was the only frame asked for), and a
// Timer another Timer's handler set running did not start (review 2026-11-15).
bool restless()
{
    for (const Timer* t : all_timers())
        if (t->changed_since_tick_())
            return true;
    return false;
}

} // namespace

bool Timer::changed_since_tick_() const
{
    // Only one this frame ticked: another has no tick to be after.
    if (!running || interval <= 0.0f || ticked_in_ == 0 || ticked_in_ != frame_serial())
        return false;
    return !was_running_ || interval != seen_interval_ || repeat != seen_repeat_;
}

Timer::Timer()
{
    // In the tree, but not part of the picture: no size, no painting, no taps,
    // and no share of a layout's spacing.
    no_layout = true;
    w_mode    = SizeMode::Affine;
    h_mode    = SizeMode::Affine;
    all_timers().push_back(this);
    set_timer_sweep(&sweep, &restless);
}

Timer::~Timer()
{
    std::vector<Timer*>& v = all_timers();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == this)
        {
            v.erase(v.begin() + (std::ptrdiff_t)i);
            break;
        }
}

void Timer::start()
{
    if (running)
        return;   // setRunning(true) on a running Timer changes nothing
    running      = true;
    seen_interval_ = interval;
    seen_repeat_   = repeat;
    was_running_ = true;
    since_       = -1.0;
    // The frame it was started in: a hover or a tap is routed after that
    // frame's tick, and a repeat restarted from its own handler runs inside
    // it, so the next tick counts from here rather than a frame late.
    started_at_ = frame_serial() ? frame_time() : -1.0;
    want_next_frame();   // so the frame that counts from now comes
    // Not from inside that very call: `triggeredOnStart: true` with an
    // onTriggered that says restart() called itself until the stack ran out
    // (a queued first tick would be one a turn).
    if (triggered_on_start && on_trigger && !in_start_)
    {
        in_start_ = true;
        on_trigger(trigger_ctx);
        in_start_ = false;
    }
}

void Timer::stop()
{
    running      = false;
    was_running_ = false;
    since_       = -1.0;
    started_at_  = -1.0;
}

void Timer::restart()
{
    // restart(): setRunning(false), then setRunning(true).
    running = false;
    start();
}

void Timer::tick(const Ctx& c)
{
    // Once a frame, whoever asks: the tree, then the sweep for the rest. A
    // program that never says a frame began (serial 0) ticks as it always did,
    // on a clock of its own made of the dt it is given.
    double now;
    if (const uint64_t f = frame_serial())
    {
        if (ticked_in_ == f)
            return;
        ticked_in_ = f;
        now        = c.time;
    }
    else
    {
        own_clock_ += c.dt;
        now = own_clock_;
    }

    // `running` is an ordinary field, so a binding can turn it on and off
    // without going through start(); a change either way restarts the count.
    if (running != was_running_)
    {
        was_running_ = running;
        since_       = -1.0;
        started_at_  = -1.0;   // turned on here, not by an earlier start()
        if (running && triggered_on_start && on_trigger)
            on_trigger(trigger_ctx);
    }

    // A new interval or repeat while it runs: the count starts over from
    // this frame.
    if (running && (interval != seen_interval_ || repeat != seen_repeat_))
    {
        since_      = -1.0;
        started_at_ = -1.0;
    }
    seen_interval_ = interval;
    seen_repeat_   = repeat;

    if (!running || interval <= 0.0f)
        return;

    // On the frame clock, not by adding up dt: fast frames tick nothing, and
    // the full frame after them has a dt of one frame. Summed, a ToolTip's
    // 1 s delay took seconds while an app's Bluetooth spinner turned
    // (2026-10-24; frame_time() in dil.h).
    if (since_ < 0.0)
    {
        // Started in this frame, before this tick (a binding, a handler in
        // the update, made already running): this frame's dt counts, as an
        // animation's first step counts it and as the dt sum always did --
        // but no more than a frame or two of it, so the first frame after an
        // idle spell does not count the spell and fire at once.
        // A frame's dt is the time since the frame before, and after an idle
        // spell that is the spell: the touch that woke the host and set this
        // Timer running came at its end, not its start. Up to kFreshStart of
        // it was counted, so a Button's autoRepeat pressed on a screen at
        // rest repeated 100 ms early, and a Timer of 100 ms or less fired in
        // the frame that started it (review 2026-11-15).
        const double this_frame = (double)c.dt <= kOneFrame ? now - (double)c.dt : now;
        if (started_at_ < 0.0 || started_at_ == now)
            since_ = this_frame;
        // Started in the frame before, after its tick (a hover, a tap, a
        // restart from its own handler): from that frame.
        else if (started_at_ < now && now - started_at_ <= kFreshStart)
            since_ = started_at_;
        // Older: called between frames after an idle spell, and its frame
        // time is stale. Counted from it, the Timer would fire at once.
        else
            since_ = now;
        started_at_ = -1.0;
    }
    // A hair under the interval counts: frame times that add up to it in
    // float steps can land a rounding short of it.
    const double due = since_ + (double)interval / 1000.0;
    if (now < due - 1e-6)
    {
        want_frame_in(due - now);
        return;
    }

    // At most once a frame. Whatever piled up while a frame was late is gone,
    // and the next interval is then timed from now. A frame that is only a
    // little late -- it always is, a frame comes when it comes -- keeps the
    // beat: the next is due an interval after this one WAS due
    // looping pause carries what ran over into the next loop. Timed from now
    // every time, each interval grew to a whole number of frames: 40 ms at
    // 60 Hz came every 50 ms, a clock of one-second ticks lost a frame's wait
    // with every tick (review 2026-11-13c).
    const double every = (double)interval / 1000.0;
    since_ = now - due < every ? due : now;
    if (!repeat)
    {
        running      = false;
        was_running_ = false;
        since_       = -1.0;
    }
    if (on_trigger)
        on_trigger(trigger_ctx);
    // The handler may have changed the interval, stopped or restarted it.
    if (running && interval > 0.0f && since_ >= 0.0)
    {
        const double left = since_ + (double)interval / 1000.0 - now;
        if (left > 0.0)
            want_frame_in(left);
        else
            want_next_frame();
    }
}

} // namespace dil
