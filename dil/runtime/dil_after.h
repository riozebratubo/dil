#pragma once

// Timers for C++ -- what a .dil file has in the Timer element, for the code
// behind it: a service that has to look again in a minute, a queue that
// retries in five seconds, a probe that gives up after two and a half, and
// "once the stack has unwound" (a zero-length timer).
//
//     dil::TimerHandle tick = dil::every(60000, [] { scheduler::check(); });
//     tick.cancel();
//     dil::after(0, [] { queue::pump(); });    // the next frame's tasks
//
// A callback runs on the frame thread, from the frame-task hook -- the same
// place a dil::net completion runs -- so it may touch a screen, a model or a
// global, and it never runs inside another callback's stack. What is due runs
// in order of when it fell due.
//
// The clock is the steady one; the host is asked for a frame at the soonest
// deadline (want_frame_in), so an idle app sleeps until then rather than
// polling. Like everything the frame loop does, nothing runs while the host
// draws no frames: on Android, while the activity has no window. What fell
// due in the meantime runs on the first frame back, once -- an `every` does
// not replay the intervals it missed.
//
// Start and cancel them from the frame thread. An app that calls neither
// function links none of this: it is its own translation unit, and installs
// its frame-task hook the first time one is started.

#include <cstdint>
#include <functional>

namespace dil {

class TimerHandle
{
public:
    TimerHandle() = default;

    // Stops it: a one-shot that has not fired never will, an `every` fires no
    // more. Harmless on a handle that names nothing, or one already done.
    void cancel();

    // Waiting to fire: a one-shot that has not, or an `every` not cancelled.
    bool active() const;

    explicit operator bool() const { return id_ != 0; }

private:
    friend TimerHandle after(int, std::function<void()>);
    friend TimerHandle every(int, std::function<void()>);
    explicit TimerHandle(uint64_t id)
        : id_(id)
    {
    }
    uint64_t id_ = 0;
};

// Once, `ms` milliseconds from now; 0 means the next frame.
TimerHandle after(int ms, std::function<void()> fn);

// Every `ms` milliseconds from now until cancelled; `ms` below 1 is taken as 1.
TimerHandle every(int ms, std::function<void()> fn);

// From ANY thread: runs `fn` on the frame thread, at the top of the next frame,
// and wakes the host for it. What a worker hands back -- a derivation that took
// a second, a file it read -- so that the result can touch a screen, a model
// or a global. Posts run in the order they were made. The one call here that
// is not frame-thread only.
void post(std::function<void()> fn);

// Runs whatever has been posted, now. The frame loop calls it; a test program
// with no frame loop calls it itself while it waits.
void run_posted();

// Runs whatever is due, now. The frame-task hook calls this; a test program
// with no frame loop calls it itself while it waits.
void run_due_timers();

// Milliseconds until the soonest pending timer, or -1 when none is pending.
int64_t ms_until_next_timer();

// Drops every pending timer without running it: dil::test's Screen calls this
// as it tears down, so a `dil::after` a test's screen started -- its
// std::function often capturing the screen or one of its elements -- cannot
// fire once they are gone. Also drops what dil::post() queued, for the same
// reason. Not meant for an app's own use.
void cancel_all_timers();

} // namespace dil
