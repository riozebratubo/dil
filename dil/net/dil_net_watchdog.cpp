// The two-phase read timeout: Request::first_byte_timeout_ms and
// stall_timeout_ms.
//
// Neither backend can do it. WinHTTP has a timer for the answer to begin and
// another per read, but java.net.HttpURLConnection has exactly one read
// timeout, fixed before the connection is made and applied to every read after
// it. So dil::net does it itself, above both: one thread that knows every
// hop's clock and, when a phase runs out, breaks the hop out of whatever it is
// blocked in through the same registration Handle::cancel() uses. The core
// then calls that what it was -- Error::Timeout -- rather than a cancel.
//
// A hop has a clock only if its request asked for phases, and the thread only
// exists while there is one: it starts with the first watch, and goes away
// after a few idle seconds. An app that never asks links none of this -- the
// core reaches it through the hooks installed here, and it is Request::phases()
// (or a generated .req that names a `timeout first-byte`) that links it.
//
// The clocks:
//
//   first byte  starts when the hop starts and is pushed back whenever request
//               bytes go out, so a long upload is not "silence". Ends when the
//               status line and headers are in.
//   stall       starts when the answer begins and is pushed back whenever body
//               bytes arrive.
//
// touch() is a relaxed store and never wakes the thread; the thread finds out
// the deadline moved when it wakes at the old one, and sleeps again. That keeps
// a fast download from paying a wake-up per block.

#include "dil/net/dil_net.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace dil {
namespace net {

namespace {

using Clock = std::chrono::steady_clock;

int64_t now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch())
        .count();
}

} // namespace

namespace detail {

// One hop's clock.
struct Watch
{
    void*             ctx   = nullptr;
    WatchFire         fire  = nullptr;
    int               first = 0;   // ms; 0 = unlimited
    int               stall = 0;
    std::atomic<int64_t> last{ 0 };   // when something last moved
    std::atomic<int>  phase{ 0 };     // 0 first byte, 1 stall
    bool              fired  = false; // guarded by the manager's lock
    bool              firing = false; // guarded by the manager's lock
};

} // namespace detail

namespace {

using detail::Watch;

// How long the thread lives with nothing to watch.
constexpr int kThreadIdleMs = 5000;

struct Manager
{
    std::mutex              m;
    std::condition_variable wake;      // the thread waits here
    std::condition_variable settled;   // stop() waits here for a fire()
    std::vector<Watch*>     watches;
    bool                    running = false;
};

// Namespace scope, not a function-local static: DIL is built with
// -fno-threadsafe-statics, and the first to reach this is a worker thread --
// possibly two at once. Built before main instead, while there is one thread.
// And never destroyed: the thread is detached and may be waiting on `wake` when the process exits, which
// glibc's pthread_cond_destroy would wait for forever.
Manager& g_manager = *new Manager;

Manager& mgr() { return g_manager; }

// When this watch is due, or -1 for "never".
int64_t deadline_of(const Watch* w)
{
    const int limit = w->phase.load(std::memory_order_acquire) == 0 ? w->first : w->stall;
    if (limit <= 0)
        return -1;
    return w->last.load(std::memory_order_relaxed) + limit;
}

void thread_main()
{
    Manager&                     g = mgr();
    std::unique_lock<std::mutex> lock(g.m);

    int64_t idle_since = -1;
    for (;;)
    {
        const int64_t now      = now_ms();
        int64_t       next     = -1;   // the earliest deadline still to come
        Watch*        due      = nullptr;

        for (Watch* w : g.watches)
        {
            if (w->fired)
                continue;
            const int64_t d = deadline_of(w);
            if (d < 0)
                continue;
            if (d <= now)
            {
                due = w;
                break;
            }
            if (next < 0 || d < next)
                next = d;
        }

        if (due)
        {
            due->fired  = true;
            due->firing = true;
            const int phase = due->phase.load(std::memory_order_acquire);
            void*     ctx   = due->ctx;
            detail::WatchFire fire = due->fire;

            lock.unlock();
            fire(ctx, phase);   // may block on the backend's registration
            lock.lock();

            due->firing = false;
            g.settled.notify_all();
            continue;
        }

        if (g.watches.empty())
        {
            if (idle_since < 0)
                idle_since = now;
            else if (now - idle_since >= kThreadIdleMs)
            {
                g.running = false;
                return;
            }
            g.wake.wait_for(lock, std::chrono::milliseconds(kThreadIdleMs));
            continue;
        }
        idle_since = -1;

        if (next < 0)
            g.wake.wait(lock);   // nothing has a limit right now
        else
            g.wake.wait_for(lock, std::chrono::milliseconds(next - now + 1));
    }
}

Watch* watch_start(int first_ms, int stall_ms, void* ctx, detail::WatchFire fire)
{
    Watch* w = new Watch();
    w->ctx   = ctx;
    w->fire  = fire;
    w->first = first_ms < 0 ? 0 : first_ms;
    w->stall = stall_ms < 0 ? 0 : stall_ms;
    w->last.store(now_ms(), std::memory_order_relaxed);

    Manager& g = mgr();
    bool     spawn = false;
    {
        std::lock_guard<std::mutex> lock(g.m);
        g.watches.push_back(w);
        if (!g.running)
        {
            g.running = true;
            spawn     = true;
        }
    }
    if (spawn)
        std::thread(&thread_main).detach();
    else
        g.wake.notify_all();
    return w;
}

void watch_touch(Watch* w) { w->last.store(now_ms(), std::memory_order_relaxed); }

// The headers are in. The stall clock runs from here; it may be shorter than
// what was left of the first-byte one, so the thread is told.
void watch_answering(Watch* w)
{
    w->last.store(now_ms(), std::memory_order_relaxed);
    w->phase.store(1, std::memory_order_release);
    mgr().wake.notify_all();
}

// Gone, and finished going: not returning while a fire() is running is what
// lets the caller's Exchange be destroyed the moment this is done.
void watch_stop(Watch* w)
{
    Manager&                     g = mgr();
    std::unique_lock<std::mutex> lock(g.m);
    while (w->firing)
        g.settled.wait(lock);
    for (size_t i = 0; i < g.watches.size(); ++i)
    {
        if (g.watches[i] == w)
        {
            g.watches.erase(g.watches.begin() + (long)i);
            break;
        }
    }
    // A thread waiting with no deadline in hand (a watch with no limit for
    // its phase) has its idle clock started by this.
    const bool none_left = g.watches.empty();
    lock.unlock();
    delete w;
    if (none_left)
        g.wake.notify_all();
}

const detail::WatchHooks kHooks = { &watch_start, &watch_touch, &watch_answering, &watch_stop };

// Installs on the first use of anything here rather than at start-up, so that
// linking this unit costs nothing until a request asks for phases.
void install() { detail::set_watch_hooks(&kHooks); }

} // namespace

void enable_phase_timeouts() { install(); }

Request& Request::phases(int first_byte_ms, int stall_ms)
{
    install();
    first_byte_timeout_ms = first_byte_ms;
    stall_timeout_ms      = stall_ms;
    return *this;
}

Client& Client::phases(int first_byte_ms, int stall_ms)
{
    install();
    first_byte_timeout_ms = first_byte_ms;
    stall_timeout_ms      = stall_ms;
    return *this;
}

} // namespace net
} // namespace dil
