// Reachability on the Mac: the Network framework's path monitor, the sibling
// of dil_net_status_linux.cpp (NetworkManager / rtnetlink) and dil_net_status_win32.cpp (the Network List
// Manager).
//
// One nw_path_monitor runs for the process on a queue of its own and keeps the last path it heard; reachability()
// answers from that, and watch_reachability()'s callback is called on each update. A path is "satisfied" when
// the system believes something reaches out; "expensive" is what the system calls metered (a cellular hotspot,
// Low Data Mode); the interface types say how.

#include "dil/net/dil_net.h"

#import <Foundation/Foundation.h>
#include <Network/Network.h>

#include <mutex>

namespace dil {
namespace net {
namespace backend {

namespace {

std::mutex            g_lock;
nw_path_monitor_t     g_monitor = nullptr;
dispatch_queue_t      g_queue   = nullptr;
dispatch_semaphore_t  g_first   = nullptr;
bool                  g_have    = false;
Reachability          g_last;
void                (*g_changed)() = nullptr;

Reachability from_path(nw_path_t path)
{
    Reachability r;
    const nw_path_status_t st = nw_path_get_status(path);
    r.online  = st == nw_path_status_satisfied;
    r.metered = r.online && (nw_path_is_expensive(path) || nw_path_is_constrained(path));
    if (!r.online)
        r.transport = Transport::None;
    else if (nw_path_uses_interface_type(path, nw_interface_type_wifi))
        r.transport = Transport::Wifi;
    else if (nw_path_uses_interface_type(path, nw_interface_type_wired))
        r.transport = Transport::Ethernet;
    else if (nw_path_uses_interface_type(path, nw_interface_type_cellular))
        r.transport = Transport::Cellular;
    else if (nw_path_uses_interface_type(path, nw_interface_type_other))
        r.transport = Transport::Other;   // a VPN's utun, Thunderbolt bridge, iPhone USB
    else
        r.transport = Transport::Unknown;
    return r;
}

// The monitor, started once; the first answer is waited for (briefly) so the first reachability() is real.
std::once_flag g_once;

void start_monitor_once()
{
    g_queue   = dispatch_queue_create("dil.net.reachability", DISPATCH_QUEUE_SERIAL);
    g_first   = dispatch_semaphore_create(0);
    g_monitor = nw_path_monitor_create();
    nw_path_monitor_set_queue(g_monitor, g_queue);
    nw_path_monitor_set_update_handler(g_monitor, ^(nw_path_t path) {
        void (*cb)() = nullptr;
        bool first = false;
        {
            std::lock_guard<std::mutex> g(g_lock);
            first  = !g_have;
            g_last = from_path(path);
            g_have = true;
            cb     = g_changed;
        }
        if (first)
            dispatch_semaphore_signal(g_first);
        if (cb)
            cb();
    });
    nw_path_monitor_start(g_monitor);
    dispatch_semaphore_wait(g_first, dispatch_time(DISPATCH_TIME_NOW, 500 * NSEC_PER_MSEC));
}

void start_monitor() { std::call_once(g_once, &start_monitor_once); }

} // namespace

bool reachability(Reachability& out)
{
    start_monitor();
    std::lock_guard<std::mutex> g(g_lock);
    if (!g_have)
        return false;
    out.online    = g_last.online;
    out.metered   = g_last.metered;
    out.transport = g_last.transport;
    return true;
}

void watch_reachability(void (*changed)())
{
    {
        std::lock_guard<std::mutex> g(g_lock);
        g_changed = changed;
    }
    start_monitor();
}

void unwatch_reachability()
{
    std::lock_guard<std::mutex> g(g_lock);
    g_changed = nullptr;
}

// The monitor costs nothing while nothing changes: it stays on in the background as well.
void reachability_foreground(bool) {}

} // namespace backend
} // namespace net
} // namespace dil
