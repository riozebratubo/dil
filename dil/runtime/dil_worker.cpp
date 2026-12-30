// dil::SerialWorker -- see dil_worker.h.
//
// Its own translation unit, reached only by an app that makes one, so every
// other app keeps none of it after --gc-sections.

#include "dil/runtime/dil_worker.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

namespace dil {

struct SerialWorker::State
{
    std::thread                       thread;
    std::mutex                        lock;
    std::condition_variable           wake;
    std::deque<std::function<void()>> tasks;
    std::function<void()>             tick_fn;
    int                                tick_ms = 0;
    std::chrono::steady_clock::time_point tick_due;
    bool                               started = false;
    bool                               stopping = false;
};

// The worker's whole life: pull the next task, or run the tick once it falls
// due, until told to stop. A task always goes first, even one queued the
// same instant a tick comes due, so a burst of posts cannot starve behind a
// slow tick and vice versa is impossible (a tick fires only when the queue
// is empty).
void SerialWorker::run_(std::shared_ptr<State> s)
{
    for (;;)
    {
        std::function<void()> task;
        std::function<void()> due_tick;
        {
            std::unique_lock<std::mutex> hold(s->lock);
            for (;;)
            {
                if (s->stopping)
                    return;
                if (!s->tasks.empty())
                {
                    task = std::move(s->tasks.front());
                    s->tasks.pop_front();
                    break;
                }
                if (s->tick_ms > 0)
                {
                    const auto now = std::chrono::steady_clock::now();
                    if (now >= s->tick_due)
                    {
                        due_tick    = s->tick_fn;
                        s->tick_due = now + std::chrono::milliseconds(s->tick_ms);
                        break;
                    }
#ifdef DIL_NO_THREADS
                    // (A tick has no thread to run on: see below.)
                    s->started = false;
                    return;
#else
                    s->wake.wait_until(hold, s->tick_due);
#endif
                }
                else
                {
#ifdef DIL_NO_THREADS
                    // One thread (dil/embedded/dil_no_threads.h): this is not a
                    // thread of its own but the call that posted the task, and
                    // nothing will wake a wait. It is over; the next task
                    // posted starts it again.
                    s->started = false;
                    return;
#else
                    s->wake.wait(hold);
#endif
                }
            }
        }
        if (task)
            task();
        else if (due_tick)
            due_tick();
    }
}

SerialWorker::SerialWorker()
    : state_(std::make_shared<State>())
{
}

SerialWorker::~SerialWorker()
{
    stop();
}

void SerialWorker::post(std::function<void()> fn)
{
    if (!fn)
        return;
    State* s = state_.get();
    {
        std::lock_guard<std::mutex> hold(s->lock);
        if (s->stopping)
            return;
        if (!s->started)
        {
            s->started = true;
            s->thread  = std::thread(&SerialWorker::run_, state_);
        }
        s->tasks.push_back(std::move(fn));
    }
    s->wake.notify_one();
}

void SerialWorker::tick(int ms, std::function<void()> fn)
{
    State* s = state_.get();
    {
        std::lock_guard<std::mutex> hold(s->lock);
        if (s->stopping)
            return;
        if (!s->started)
        {
            s->started = true;
            s->thread  = std::thread(&SerialWorker::run_, state_);
        }
        s->tick_ms  = ms < 1 ? 1 : ms;
        s->tick_fn  = std::move(fn);
        s->tick_due = std::chrono::steady_clock::now() + std::chrono::milliseconds(s->tick_ms);
    }
    s->wake.notify_one();
}

void SerialWorker::cancel_tick()
{
    State* s = state_.get();
    std::lock_guard<std::mutex> hold(s->lock);
    s->tick_ms = 0;
    s->tick_fn = nullptr;
}

void SerialWorker::stop()
{
    State* s = state_.get();
    bool   join = false;
    {
        std::lock_guard<std::mutex> hold(s->lock);
        if (s->stopping)
            return;
        s->stopping = true;
        join        = s->started;
    }
    s->wake.notify_one();
    if (!join || !s->thread.joinable())
        return;
    // From one of its own tasks: joining itself would throw (or abort, with
    // no exceptions). The thread leaves at its next look at `stopping`, and
    // holds the State until then, so the worker may even be destroyed now.
    if (s->thread.get_id() == std::this_thread::get_id())
        s->thread.detach();
    else
        s->thread.join();
}

} // namespace dil
