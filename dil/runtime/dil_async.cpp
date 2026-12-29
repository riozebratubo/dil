// dil::async's pool -- see dil_async.h.
//
// Its own translation unit, reached only by an app that calls dil::async, so
// every other app keeps none of it after --gc-sections.

#include "dil/runtime/dil_async.h"

#include <deque>
#include <mutex>
#include <thread>

namespace dil {
namespace asyncd {

namespace {

// Threads that take work while there is some and end when there is none: no
// condition to wait on, so nothing to wake or join when the program ends, and
// an idle app has no thread of this. Never destroyed (a thread may still be
// in it as the statics go).
struct Pool
{
    std::mutex                        lock;
    std::deque<std::function<void()>> waiting;
    int                               threads = 0;
    int                               most    = 0;
};

Pool& pool()
{
    static Pool* const p = [] {
        Pool* made = new Pool;
        const unsigned cores = std::thread::hardware_concurrency();
        made->most = cores < 2 ? 2 : cores > 8 ? 8 : (int)cores;
        return made;
    }();
    return *p;
}

void drain()
{
    Pool& p = pool();
    for (;;)
    {
        std::function<void()> work;
        {
            std::lock_guard<std::mutex> hold(p.lock);
            if (p.waiting.empty())
            {
                --p.threads;
                return;
            }
            work = std::move(p.waiting.front());
            p.waiting.pop_front();
        }
        work();
    }
}

} // namespace

void run(std::function<void()> work)
{
    Pool& p     = pool();
    bool  start = false;
    {
        std::lock_guard<std::mutex> hold(p.lock);
        p.waiting.push_back(std::move(work));
        // One more thread while there are fewer than may be: a thread that is
        // about to end has not looked at the queue since this was added only
        // if it holds the lock now, which it cannot.
        if (p.threads < p.most)
        {
            ++p.threads;
            start = true;
        }
    }
    if (start)
        std::thread(&drain).detach();
}

} // namespace asyncd

int async_running()
{
    asyncd::Pool& p = asyncd::pool();
    std::lock_guard<std::mutex> hold(p.lock);
    return p.threads;
}

int async_waiting()
{
    asyncd::Pool& p = asyncd::pool();
    std::lock_guard<std::mutex> hold(p.lock);
    return (int)p.waiting.size();
}

} // namespace dil
