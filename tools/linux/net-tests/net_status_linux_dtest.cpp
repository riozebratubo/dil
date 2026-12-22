// Reachability on Linux -- NetworkManager over D-Bus where it answers, rtnetlink where not.
// The machine's real state is whatever it is, so the checks are about shape: the backend answers, "online" agrees
// with a default route, the watch starts and stops cleanly, and no callback arrives after unwatch.

#include "test_support.h"

#include <atomic>

using namespace dil::net;

DIL_TEST(StatusLinux, the_backend_answers)
{
    Reachability r;
    VERIFY2(backend::reachability(r), "reachability() must always answer on Linux (rtnetlink at the least)");
    printf("  this machine: online=%d metered=%d transport=%s\n", (int)r.online, (int)r.metered,
           transport_name(r.transport));
    if (r.online)
        VERIFY(r.transport != Transport::None);
    else
        COMPARE(r.transport, Transport::None);
}

DIL_TEST(StatusLinux, core_status_is_known)
{
    VERIFY(status().known);
}

static std::atomic<int> g_changes{ 0 };

DIL_TEST(StatusLinux, watch_starts_and_stops)
{
    backend::watch_reachability([] { ++g_changes; });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    backend::unwatch_reachability();
    const int after = g_changes.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    COMPARE(g_changes.load(), after);   // nothing runs once unwatch has returned
    // And again: the thread and its sockets are gone, a second watch is a fresh start.
    backend::watch_reachability([] { ++g_changes; });
    backend::unwatch_reachability();
}
