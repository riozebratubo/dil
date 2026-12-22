// dil::net reachability -- the portable half.
//
// What the platform says is one call, backend::reachability(), and it is asked
// only when something says it may have changed. That something is the
// platform's own notification where there is one (NotifyIpInterfaceChange on
// Windows) and a slow poll where there is not (Android -- see
// dil_net_status_android.cpp for why, and for the fact that it only runs while
// the app is on screen). Either way it sets a flag from whatever thread it
// likes and wakes the host, and the frame after that re-reads the network and
// tells the watchers -- but only if the answer is different from the one they
// were last given. A network that does not change costs one atomic read a
// frame here and not a single handler call.
//
// Its own translation unit, like every other part of dil::net, so an app that
// fetches without ever asking what the network is links no watcher, starts no
// thread and opens no socket. The platform half is a translation unit again of
// its own, so that is not linked either.

#include "dil/net/dil_net.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_screen.h"

#include <atomic>
#include <vector>

namespace dil {
namespace net {

const char* transport_name(Transport t)
{
    switch (t)
    {
    case Transport::Unknown:   return "unknown";
    case Transport::None:      return "none";
    case Transport::Wifi:      return "wifi";
    case Transport::Cellular:  return "cellular";
    case Transport::Ethernet:  return "ethernet";
    case Transport::Bluetooth: return "bluetooth";
    case Transport::Vpn:       return "vpn";
    case Transport::Other:     return "other";
    }
    return "unknown";
}

std::string Reachability::summary() const
{
    std::string s;
    if (!online)
        s = "offline";
    else if (transport == Transport::Unknown || transport == Transport::None)
        s = known ? "online" : "unknown";
    else
        s = transport_name(transport);

    if (online && metered)
        s += ", metered";
    if (simulated)
        s += " (simulated)";
    return s;
}

//-----------------------------------------------------------------------------
// The state of it
//-----------------------------------------------------------------------------

namespace {

struct Watcher
{
    int           id = 0;
    StatusHandler fn;
};

struct StatusState
{
    // What the platform last said, and what is being pretended instead.
    Reachability real;
    Reachability simulated;
    bool         simulating = false;

    // What the watchers were last told, which is what a change is measured
    // against -- so simulating exactly what the platform already said tells
    // nobody anything, as it should.
    Reachability announced;

    std::vector<Watcher> watchers;
    int                  next_id = 1;

    // The platform's watch is up; and it is up because status() asked rather
    // than because a watcher did, which is what decides whether dropping the
    // last watcher takes it down again.
    bool watching = false;
    bool pinned   = false;

    bool hook_installed = false;

    // Whether the app was on screen when the hook last looked. Only a backend
    // that polls does anything with it, but the question is the same
    // everywhere, so it is asked here rather than in each platform.
    bool visible = true;

    // Set by the platform, from whatever thread it has; cleared on the frame
    // thread by the hook below. The only thing here another thread touches.
    std::atomic<int> dirty{ 0 };
};

StatusState g;

// The platform's "something moved". Any thread, as often as it likes: all it
// does is arrange for a frame, and the frame does the asking.
void platform_changed()
{
    g.dirty.store(1, std::memory_order_relaxed);
    dil::wake_host();
}

void tell_watchers(const Reachability& now)
{
    g.announced = now;

    // A copy, because a handler may add or drop a watcher -- a screen that
    // stops watching when it goes away is exactly that. And each one is
    // asked for again before it is called: one an earlier handler dropped
    // (its owner destroyed, say) was still called from the copy, into
    // whatever its function had captured.
    std::vector<Watcher> copy = g.watchers;
    for (Watcher& w : copy)
    {
        bool still = false;
        for (const Watcher& have : g.watchers)
            still = still || have.id == w.id;
        if (still && w.fn)
            w.fn(now);
    }
}

Reachability effective()
{
    if (!g.simulating)
        return g.real;
    Reachability r = g.simulated;
    r.simulated    = true;
    return r;
}

// Ask the platform again and, if that changed what a screen would show, say so.
void refresh()
{
    Reachability fresh;
    if (backend::reachability(fresh))
    {
        fresh.known = true;
        g.real      = fresh;
    }

    const Reachability now = effective();
    if (now != g.announced)
        tell_watchers(now);
}

// Is the app on screen? Active or Inactive means yes -- visible, with or
// without focus. Suspended and Hidden mean there is nothing to show an answer
// on.
bool visible_now()
{
    const dil::app::State s = dil::app::state();
    return s == dil::app::State::Active || s == dil::app::State::Inactive;
}

// The frame thread's end of it, run at the top of every frame the host draws.
// One relaxed read of an atomic and one of the app's state when nothing has
// happened, which is nearly always.
void status_pump()
{
    // Coming back to the foreground is the one transition that needs a frame
    // to be noticed -- an app in the background draws none -- and it is the
    // one that matters: a backend that polls is parked, and the network may
    // well have changed while nobody was looking.
    const bool vis = visible_now();
    if (vis != g.visible)
    {
        g.visible = vis;
        backend::reachability_foreground(vis);
    }

    if (g.dirty.exchange(0, std::memory_order_relaxed) == 0)
        return;
    refresh();
}

// First use starts the platform's watch, and it stays up while anything is
// interested: a watcher, or a status() call (which pins it, so that reading
// the network in a `bind` stays a read of a cached value rather than a query
// a frame). unwatch_status() takes it down again only when it was watching
// that put it up and every watcher has now gone.
void start_watching()
{
    if (g.watching)
        return;
    g.watching = true;

    if (!g.hook_installed)
    {
        g.hook_installed = true;
        dil::add_frame_task_hook(&status_pump);
    }

    Reachability first;
    if (backend::reachability(first))
    {
        first.known = true;
        g.real      = first;
    }
    g.announced = effective();

    backend::watch_reachability(&platform_changed);
    g.visible = visible_now();
    backend::reachability_foreground(g.visible);
}

void stop_watching()
{
    if (!g.watching)
        return;
    g.watching = false;
    backend::unwatch_reachability();
    g.dirty.store(0, std::memory_order_relaxed);
}

} // namespace

//-----------------------------------------------------------------------------
// What an app calls
//-----------------------------------------------------------------------------

Reachability status()
{
    g.pinned = true;
    start_watching();
    return effective();
}

Reachability status_now()
{
    if (g.simulating)
        return effective();
    Reachability r;
    if (backend::reachability(r))
        r.known = true;
    return r;
}

int watch_status(StatusHandler on_change)
{
    start_watching();

    Watcher w;
    w.id = g.next_id++;
    w.fn = std::move(on_change);
    g.watchers.push_back(w);

    // Once, now, with what the network is -- so a screen has something to show
    // before anything moves. Through the local copy, not the vector's entry:
    // the handler may add or drop a watcher, and the vector moving under the
    // std::function being executed would pull its state away mid-call.
    if (w.fn)
        w.fn(effective());
    return w.id;
}

void unwatch_status(int watch)
{
    for (size_t i = 0; i < g.watchers.size(); ++i)
    {
        if (g.watchers[i].id != watch)
            continue;
        g.watchers.erase(g.watchers.begin() + (long)i);
        break;
    }
    if (g.watchers.empty() && !g.pinned)
        stop_watching();
}

void simulate_status(const Reachability& r)
{
    g.simulated            = r;
    g.simulated.simulated  = true;
    g.simulating           = true;

    const Reachability now = effective();
    if (now != g.announced)
        tell_watchers(now);
    else
        g.announced = now;
}

void use_real_status()
{
    g.simulating = false;
    if (!g.watching)
    {
        // Nothing has asked the platform yet, so there is nothing to go back
        // to: start, which asks, and tell the watchers what it said.
        start_watching();
        if (effective() != g.announced)
            tell_watchers(effective());
        return;
    }
    refresh();
}

} // namespace net
} // namespace dil
