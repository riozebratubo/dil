// dil::async (dil/runtime/dil_async.h): work on a background thread, its result
// handed to `done` on the thread that runs what was posted (here the test's
// own, standing in for the frame thread); an owner whose going drops the
// answer; a result that cannot be copied; a worker's queue keeping the order.
#include "dil/runtime/dil_async.h"

#include "dil/runtime/dil_after.h"
#include "dil/test/dil_test.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

// Runs what was posted until `flag` is set, as a frame loop would.
bool pump_until(const std::atomic<bool>& flag, int ms = 3000)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (!flag.load() && std::chrono::steady_clock::now() < end)
    {
        dil::run_posted();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    dil::run_posted();
    return flag.load();
}

struct Panel : dil::Receiver
{
    int shown = 0;
};

} // namespace

DIL_TEST(Async, the_result_comes_back_on_the_posting_thread)
{
    const std::thread::id here = std::this_thread::get_id();
    std::thread::id       worked, finished;
    std::atomic<bool>     done{ false };
    int                   got = 0;
    dil::async(
        [&worked] {
            worked = std::this_thread::get_id();
            return 6 * 7;
        },
        [&](int v) {
            got      = v;
            finished = std::this_thread::get_id();
            done     = true;
        });
    DIL_VERIFY(pump_until(done));
    DIL_COMPARE(got, 42);
    DIL_VERIFY(worked != here);
    DIL_VERIFY(finished == here);
}

DIL_TEST(Async, work_that_returns_nothing)
{
    std::atomic<bool> ran{ false }, done{ false };
    dil::async([&ran] { ran = true; }, [&done] { done = true; });
    DIL_VERIFY(pump_until(done));
    DIL_VERIFY(ran.load());
}

DIL_TEST(Async, a_result_that_cannot_be_copied)
{
    std::atomic<bool> done{ false };
    std::string       got;
    dil::async([] { return std::make_unique<std::string>("moved"); },
               [&](std::unique_ptr<std::string> s) {
                   got  = *s;
                   done = true;
               });
    DIL_VERIFY(pump_until(done));
    DIL_COMPARE(got, std::string("moved"));
}

DIL_TEST(Async, an_owner_takes_the_answer_while_it_lives)
{
    Panel             panel;
    std::atomic<bool> done{ false };
    dil::async(&panel, [] { return 3; }, [&](int v) {
        panel.shown = v;
        done        = true;
    });
    DIL_VERIFY(pump_until(done));
    DIL_COMPARE(panel.shown, 3);
}

DIL_TEST(Async, an_owner_gone_first_drops_the_answer)
{
    std::atomic<bool> release{ false }, worked{ false }, after{ false };
    bool              called  = false;
    auto              dropped = std::make_shared<int>(0);   // held by `done` alone, once given
    {
        auto panel = std::make_unique<Panel>();
        dil::async(
            panel.get(),
            [&] {
                while (!release.load())
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                worked = true;
                return 1;
            },
            [&called, hold = dropped](int) { called = true; });
        DIL_COMPARE((int)dropped.use_count(), 2);
        panel.reset();   // gone while the work still runs
        // What `done` captured went with the owner, on this thread.
        DIL_COMPARE((int)dropped.use_count(), 1);
    }
    release = true;
    // Something posted after it: when this has run, the answer has been through.
    while (!worked.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    dil::async([] {}, [&after] { after = true; });
    DIL_VERIFY(pump_until(after));
    for (int i = 0; i < 20; ++i)
    {
        dil::run_posted();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    DIL_VERIFY(!called);
}

DIL_TEST(Alive, a_post_runs_while_its_owner_is_there_and_not_after)
{
    std::atomic<bool> after{ false };
    int               ran = 0;
    {
        dil::Alive here;
        here.post([&ran] { ran += 1; });
        dil::run_posted();
        DIL_COMPARE(ran, 1);

        // From another thread, as a worker reports.
        std::thread([&here, &ran] { here.post([&ran] { ran += 10; }); }).join();
        dil::run_posted();
        DIL_COMPARE(ran, 11);

        // Posted, and the owner gone before the frame thread gets to it.
        here.post([&ran] { ran += 100; });
        std::weak_ptr<char> mark = here.mark();
        DIL_VERIFY(mark.lock() != nullptr);
    }
    dil::post([&after] { after = true; });
    DIL_VERIFY(pump_until(after));
    DIL_COMPARE(ran, 11);

    // A copy has a life of its own.
    auto        first = std::make_unique<dil::Alive>();
    dil::Alive  second(*first);
    second.post([&ran] { ran += 1000; });
    first.reset();
    dil::run_posted();
    DIL_COMPARE(ran, 1011);
}

DIL_TEST(Async, a_workers_queue_keeps_the_order)
{
    dil::SerialWorker w;
    std::vector<int>  order;   // written by `done`, on this thread
    std::atomic<bool> done{ false };
    for (int i = 0; i < 20; ++i)
        dil::async(w, [i] { return i; }, [&order](int v) { order.push_back(v); });
    dil::async(w, [] {}, [&done] { done = true; });
    DIL_VERIFY(pump_until(done));
    DIL_COMPARE(order.size(), size_t(20));
    bool in_order = true;
    for (int i = 0; i < (int)order.size(); ++i)
        in_order = in_order && order[(size_t)i] == i;
    DIL_VERIFY(in_order);
}

DIL_TEST(Async, many_at_once_all_come_back_and_the_pool_empties)
{
    std::atomic<int>  sum{ 0 };
    int               back = 0;
    std::atomic<bool> done{ false };
    const int         n = 200;
    for (int i = 1; i <= n; ++i)
        dil::async(
            [i, &sum] {
                sum += i;
                return i;
            },
            [&](int) {
                if (++back == n)
                    done = true;
            });
    DIL_VERIFY(pump_until(done, 10000));
    DIL_COMPARE(sum.load(), n * (n + 1) / 2);
    DIL_COMPARE(dil::async_waiting(), 0);
    // Its threads end when there is no more work.
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (dil::async_running() != 0 && std::chrono::steady_clock::now() < end)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    DIL_COMPARE(dil::async_running(), 0);
}
