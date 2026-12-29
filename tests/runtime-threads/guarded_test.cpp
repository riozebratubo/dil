// dil::Guarded<T> (dil/runtime/dil_guarded.h): a value reached only with its
// lock held.
#include "dil/runtime/dil_guarded.h"
#include "dil/test/dil_test.h"

#include <string>
#include <thread>
#include <vector>

namespace {
struct Stats
{
    int         done = 0;
    std::string last;
};
}

DIL_TEST(Guarded, with_get_set)
{
    dil::Guarded<Stats> stats;
    stats.with([](Stats& s) {
        s.done += 2;
        s.last = "b";
    });
    COMPARE(stats.with([](const Stats& s) { return s.done; }), 2);
    const Stats copy = stats.get();
    COMPARE(copy.last, std::string("b"));
    stats.set(Stats{ 9, "z" });
    COMPARE(stats.get().done, 9);

    const dil::Guarded<int> fixed(41);                       // const: read through with() and get()
    COMPARE(fixed.get(), 41);
    COMPARE(fixed.with([](const int& v) { return v + 1; }), 42);

    dil::Guarded<std::string> text(3, 'x');                  // built as the value is
    COMPARE(text.get(), std::string("xxx"));
}

DIL_TEST(Guarded, with_answers_a_reference_as_one)
{
    static int outside = 5;
    dil::Guarded<int> g;
    int& r = g.with([](int&) -> int& { return outside; });
    r = 6;
    COMPARE(outside, 6);
}

DIL_TEST(Guarded, take_leaves_it_empty)
{
    dil::Guarded<std::vector<int>> inbox;
    inbox.with([](std::vector<int>& q) { q.push_back(1); });
    inbox.with([](std::vector<int>& q) { q.push_back(2); });
    const std::vector<int> all = inbox.take();
    COMPARE(all.size(), size_t(2));
    VERIFY(inbox.get().empty());
    VERIFY(inbox.take().empty());
}

DIL_TEST(Guarded, locked_for_several_statements)
{
    dil::Guarded<Stats> stats;
    {
        auto s = stats.lock();
        s->done = 3;
        (*s).last = "c";
    }
    COMPARE(stats.get().done, 3);
    COMPARE(stats.get().last, std::string("c"));
}

DIL_TEST(Guarded, many_threads_lose_nothing)
{
    dil::Guarded<long long> total;
    dil::Guarded<std::vector<int>> seen;
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
        threads.emplace_back([&, t] {
            for (int i = 0; i < 20000; ++i)
                total.with([](long long& v) { v += 1; });
            seen.with([t](std::vector<int>& v) { v.push_back(t); });
        });
    for (std::thread& t : threads)
        t.join();
    COMPARE(total.get(), 160000LL);
    COMPARE(seen.get().size(), size_t(8));
}
