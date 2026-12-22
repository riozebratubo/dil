// dil::after and dil::every -- see dil_after.h.
//
// Its own translation unit, reached only by an app that starts a timer from
// C++, so every other app keeps none of it after --gc-sections.

#include "dil/runtime/dil_after.h"

#include "dil/runtime/dil.h"

#include <algorithm>
#include <chrono>
#include <utility>
#include <mutex>
#include <vector>

namespace dil {

namespace {

using Clock = std::chrono::steady_clock;

struct Entry
{
    uint64_t              id = 0;
    Clock::time_point     due;
    int64_t               period_ms = 0;   // 0 for a one-shot
    std::function<void()> fn;
};

struct State
{
    std::vector<Entry> pending;
    uint64_t           next_id = 0;
    bool               hooked  = false;
};

State& state()
{
    static State s;
    return s;
}

// Asks the host for a frame by the soonest deadline. want_frame_in() counts
// from the frame time, which the hosts set before they run frame tasks, so a
// timer started from a completion or a handler wakes the host on time.
void ask_for_frame()
{
    const int64_t ms = ms_until_next_timer();
    if (ms < 0)
        return;
    want_frame_in((double)ms / 1000.0);
}

uint64_t start(int64_t ms, int64_t period_ms, std::function<void()> fn)
{
    State& s = state();
    if (!s.hooked)
    {
        s.hooked = true;
        add_frame_task_hook(&run_due_timers);
    }

    Entry e;
    e.id        = ++s.next_id;
    e.due       = Clock::now() + std::chrono::milliseconds(ms < 0 ? 0 : ms);
    e.period_ms = period_ms;
    e.fn        = std::move(fn);
    s.pending.push_back(std::move(e));

    ask_for_frame();
    return s.next_id;
}

} // namespace

void TimerHandle::cancel()
{
    if (id_ == 0)
        return;
    State& s = state();
    s.pending.erase(std::remove_if(s.pending.begin(), s.pending.end(),
                                   [this](const Entry& e) { return e.id == id_; }),
                    s.pending.end());
}

bool TimerHandle::active() const
{
    if (id_ == 0)
        return false;
    for (const Entry& e : state().pending)
        if (e.id == id_)
            return true;
    return false;
}

TimerHandle after(int ms, std::function<void()> fn)
{
    return TimerHandle(start(ms, 0, std::move(fn)));
}

TimerHandle every(int ms, std::function<void()> fn)
{
    const int period = ms < 1 ? 1 : ms;
    return TimerHandle(start(period, period, std::move(fn)));
}

void run_due_timers()
{
    State&                  s   = state();
    const Clock::time_point now = Clock::now();

    // What is due now, soonest first, decided before any of it runs: a
    // callback that starts `after(0)` gets the next frame, not this loop,
    // so nothing can keep this one going forever.
    std::vector<std::pair<Clock::time_point, uint64_t>> due;
    for (const Entry& e : s.pending)
        if (e.due <= now)
            due.emplace_back(e.due, e.id);
    std::sort(due.begin(), due.end());

    for (const auto& d : due)
    {
        // Looked up again each time: an earlier callback may have cancelled
        // this one, or started others that moved the vector.
        auto it = std::find_if(s.pending.begin(), s.pending.end(),
                               [&](const Entry& e) { return e.id == d.second; });
        if (it == s.pending.end())
            continue;

        std::function<void()> fn;
        if (it->period_ms > 0)
        {
            // The next interval counts from its own deadline, so an `every`
            // keeps its rhythm -- unless the app was away long enough to miss
            // one, which is dropped rather than replayed.
            const auto period = std::chrono::milliseconds(it->period_ms);
            it->due += period;
            if (it->due <= now)
                it->due = now + period;
            fn = it->fn;   // a copy: the entry stays, and may be cancelled by its own call
        }
        else
        {
            fn = std::move(it->fn);
            s.pending.erase(it);
        }
        if (fn)
            fn();
    }

    ask_for_frame();
}

int64_t ms_until_next_timer()
{
    const State& s = state();
    if (s.pending.empty())
        return -1;
    Clock::time_point soonest = s.pending.front().due;
    for (const Entry& e : s.pending)
        soonest = std::min(soonest, e.due);
    const int64_t ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(soonest - Clock::now()).count();
    // Rounded up by one, so a wake does not come a fraction of a millisecond
    // early, find nothing due, and ask again for the same instant.
    return ms < 0 ? 0 : ms + 1;
}


//-----------------------------------------------------------------------------
// post(): from any thread to the frame thread
//-----------------------------------------------------------------------------

namespace {

// Namespace scope rather than a function-local static: the first post may come
// from any thread, and the runtime is built with -fno-threadsafe-statics.
// Made once and never destroyed: a detached worker may still post while the
// process exits, after static destruction has begun -- a destroyed mutex and
// vector there were undefined behaviour (a crash on quit). Posted that late,
// a task is kept and never run.
std::mutex&                         g_post_lock = *new std::mutex;
std::vector<std::function<void()>>& g_posted    = *new std::vector<std::function<void()>>;

} // namespace

void cancel_all_timers()
{
    // Both lists taken out first and let go after: what a callback holds may
    // cancel a timer or post in its destructor, which would otherwise change
    // the vector being cleared, or lock g_post_lock a second time.
    std::vector<Entry> timers;
    timers.swap(state().pending);
    std::vector<std::function<void()>> posted;
    {
        std::lock_guard<std::mutex> hold(g_post_lock);
        posted.swap(g_posted);
    }
}

void post(std::function<void()> fn)
{
    if (!fn)
        return;
    {
        std::lock_guard<std::mutex> hold(g_post_lock);
        g_posted.push_back(std::move(fn));
    }
    set_post_drain(&run_posted);
    wake_host();
}

void run_posted()
{
    std::vector<std::function<void()>> now;
    {
        std::lock_guard<std::mutex> hold(g_post_lock);
        if (g_posted.empty())
            return;
        now.swap(g_posted);
    }
    // A task may post again; that goes to the next frame, not this loop.
    for (std::function<void()>& fn : now)
        fn();
}

} // namespace dil
