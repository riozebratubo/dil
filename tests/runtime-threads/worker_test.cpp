// dil::SerialWorker (dil/runtime/dil_worker.h): tasks in order, the tick, and
// stop() or the destructor from one of its own tasks -- which joined the
// worker's own thread: "resource deadlock would occur", then std::terminate
// from the destructor (review 2026-11-01).
#include "dil/runtime/dil_worker.h"

#include "dil/test/dil_test.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace {

bool wait_for(const std::atomic<bool>& flag, int ms)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (!flag.load() && std::chrono::steady_clock::now() < end)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    return flag.load();
}

} // namespace

DIL_TEST(SerialWorker, tasks_run_in_order_on_one_thread)
{
    dil::SerialWorker w;
    std::mutex        m;
    std::string       seen;
    std::thread::id   ids[2];
    std::atomic<bool> done{ false };
    for (int i = 0; i < 5; ++i)
        w.post([&, i] {
            std::lock_guard<std::mutex> hold(m);
            seen += (char)('0' + i);
            ids[i == 0 ? 0 : 1] = std::this_thread::get_id();
        });
    w.post([&] { done = true; });
    DIL_VERIFY(wait_for(done, 3000));
    DIL_COMPARE(seen, std::string("01234"));
    DIL_VERIFY(ids[0] == ids[1]);
    DIL_VERIFY(ids[0] != std::this_thread::get_id());
}

DIL_TEST(SerialWorker, tick_repeats_until_cancelled)
{
    dil::SerialWorker w;
    std::atomic<int>  n{ 0 };
    w.tick(5, [&] { ++n; });
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (n.load() < 3 && std::chrono::steady_clock::now() < end)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    DIL_VERIFY(n.load() >= 3);
    w.cancel_tick();
}

DIL_TEST(SerialWorker, stop_from_its_own_task)
{
    std::atomic<bool> after{ false }, later{ false };
    {
        dil::SerialWorker w;
        w.post([&] {
            w.stop();       // no self-join: returns, and the task goes on
            after = true;
        });
        w.post([&] { later = true; });   // dropped: stop() drops what is queued
        DIL_VERIFY(wait_for(after, 3000));
        w.post([&] { later = true; });   // refused once stopped
    }   // the destructor, after a stop() from inside: no join of a detached thread
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    DIL_VERIFY(!later.load());
}

DIL_TEST(SerialWorker, destroyed_from_its_own_task)
{
    std::atomic<bool> after{ false };
    auto*             w = new dil::SerialWorker;
    w->post([&, w] {
        delete w;       // the thread keeps what it runs on until this task returns
        after = true;
    });
    DIL_VERIFY(wait_for(after, 3000));
}
