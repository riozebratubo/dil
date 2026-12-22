// dil::nowplaying's shared publisher (dil/nowplaying/dil_nowplaying.cpp) over
// a stub backend: which readings reach on_change. Built and run by
// desktop-system-test.ps1 beside desktop_system_test.cpp, which drives the
// real Windows backend.
//
// A caller keeps the snapshot on_change handed it and carries its position on
// (an app's MediaWatcher does), so a seek must arrive -- playing as well
// as paused -- while a re-read whose position is where the last one said it
// would be by now must not.

#include "dil/nowplaying/dil_nowplaying_backend.h"

#include <stdio.h>

#include <chrono>
#include <functional>
#include <string>
#include <vector>

namespace {
std::vector<std::function<void()>> g_posted;
} // namespace

namespace dil {
void post(std::function<void()> fn) { g_posted.push_back(std::move(fn)); }
namespace nowplaying {
namespace detail {
bool backend_available() { return true; }
bool backend_start() { return true; }
void backend_stop() {}
void backend_wake() {}
bool backend_send(Command) { return true; }
} // namespace detail
} // namespace nowplaying
} // namespace dil

namespace {

using namespace dil::nowplaying;
using Clock = std::chrono::steady_clock;

int checks = 0, failures = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

int    g_calls = 0;
double g_held  = -1;

// Publishes a reading and runs what it posted, as the frame thread would.
void reading(const Snapshot& s)
{
    detail::publish(s);
    for (auto& f : g_posted)
        f();
    g_posted.clear();
}

Snapshot playing(double position, Clock::time_point at)
{
    Snapshot s;
    s.valid       = true;
    s.status      = "playing";
    s.title       = "A track";
    s.advancing   = true;
    s.rate        = 1;
    s.duration    = 300;
    s.position    = position;
    s.position_at = at;
    return s;
}

} // namespace

int main()
{
    start(Options{}, [](const Snapshot& s) {
        ++g_calls;
        g_held = s.position;
    });
    const Clock::time_point t0 = Clock::now();

    reading(playing(10, t0));
    check(g_calls == 1, "the first reading arrives");

    // Re-read 2 s on at 12 s, and with a second's jitter: nothing new.
    reading(playing(12, t0 + std::chrono::seconds(2)));
    reading(playing(15, t0 + std::chrono::seconds(4)));
    check(g_calls == 1, "a playing position where it should be is no change");

    // The user seeks to 200 while it plays.
    reading(playing(200, t0 + std::chrono::seconds(5)));
    check(g_calls == 2, "a seek while playing arrives");
    check(g_held == 200, "and the caller holds the new position");

    // Back, to 30.
    reading(playing(30, t0 + std::chrono::seconds(6)));
    check(g_calls == 3, "a seek backwards while playing arrives");

    // At twice the speed the position runs twice as fast: no seek.
    Snapshot fast = playing(32, t0 + std::chrono::seconds(7));
    fast.rate     = 2;
    reading(fast);
    const int after_rate = g_calls;   // the rate itself is a change
    fast.position    = 42;
    fast.position_at = t0 + std::chrono::seconds(12);
    reading(fast);
    check(g_calls == after_rate, "the rate is counted in where the position should be");

    // Paused, any move is a seek.
    Snapshot paused = fast;
    paused.status    = "paused";
    paused.advancing = false;
    reading(paused);
    const int at_pause = g_calls;
    paused.position    = 100;
    reading(paused);
    check(g_calls == at_pause + 1, "a seek while paused arrives");
    reading(paused);
    check(g_calls == at_pause + 1, "a paused re-read is no change");

    stop();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
