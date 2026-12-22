// dil::nowplaying's shared half -- see dil_nowplaying.h and
// dil_nowplaying_backend.h.

#include "dil/nowplaying/dil_nowplaying.h"
#include "dil/nowplaying/dil_nowplaying_backend.h"

#include "dil/runtime/dil_after.h"

#include <cmath>
#include <memory>
#include <mutex>

namespace dil {
namespace nowplaying {

namespace {

struct Shared
{
    std::mutex m;
    Options    opts;
    Snapshot   snap;
    bool       have = false;   // a reading has been published since start()
    // The frame thread's: replaced by start(), cleared by stop(). A post that
    // arrives after stop() finds a newer generation and does nothing.
    std::function<void(const Snapshot&)> on_change;
    uint64_t                             generation = 0;
    bool                                 running    = false;
};

Shared g_shared;

// How far a playing position may stray from the one carried on before it
// counts as a seek, in seconds: players report it coarsely (Windows' timeline
// is often a second or two stale), and a re-read must not wake on_change.
const double kSeekSlack = 2.5;

bool differs(const Snapshot& a, const Snapshot& b)
{
    const Controls& x = a.controls;
    const Controls& y = b.controls;
    return a.valid != b.valid || a.status != b.status || a.title != b.title || a.artist != b.artist ||
           a.album != b.album || a.album_artist != b.album_artist || a.subtitle != b.subtitle ||
           a.genres != b.genres || a.app_id != b.app_id || a.type != b.type || a.track_number != b.track_number ||
           a.track_count != b.track_count || a.shuffle != b.shuffle || a.repeat != b.repeat || a.rate != b.rate ||
           a.duration != b.duration || a.advancing != b.advancing || a.sessions != b.sessions ||
           a.controls_known != b.controls_known || x.play != y.play || x.pause != y.pause ||
           x.play_pause != y.play_pause || x.stop != y.stop || x.next != y.next || x.previous != y.previous ||
           x.seek != y.seek || x.shuffle != y.shuffle || x.repeat != y.repeat || a.artwork != b.artwork ||
           a.artwork_mime != b.artwork_mime;
}

} // namespace

namespace detail {

void publish(Snapshot s)
{
    Shared&  g = g_shared;
    bool     changed;
    uint64_t gen;
    {
        std::lock_guard<std::mutex> lock(g.m);
        if (!g.running)
            return;
        // A seek is a change worth hearing about: a caller carries the
        // position on from the reading it was handed, so a jump would
        // otherwise go unseen until something else moved. Paused, any change
        // of position is one; playing, a position off from where the last
        // reading says it should be by now (more than readings jitter).
        bool jumped = false;
        if (!s.advancing)
            jumped = s.position != g.snap.position;
        else if (g.snap.advancing && s.position >= 0 && g.snap.position >= 0)
        {
            const double secs =
                std::chrono::duration<double>(s.position_at - g.snap.position_at).count();
            double expect = g.snap.position + secs * (g.snap.rate > 0 ? g.snap.rate : 1.0);
            if (g.snap.duration >= 0 && expect > g.snap.duration)
                expect = g.snap.duration;
            jumped = std::fabs(s.position - expect) > kSeekSlack;
        }
        else
            jumped = s.position != g.snap.position;
        changed           = !g.have || differs(s, g.snap) || jumped;
        g.snap            = std::move(s);
        g.have            = true;
        gen               = g.generation;
    }
    if (!changed)
        return;
    dil::post([gen] {
        Shared&                              g = g_shared;
        std::function<void(const Snapshot&)> cb;
        Snapshot                             snap;
        {
            std::lock_guard<std::mutex> lock(g.m);
            if (gen != g.generation || !g.running)
                return;
            cb   = g.on_change;
            snap = g.snap;
        }
        if (cb)
            cb(snap);
    });
}

Options options()
{
    std::lock_guard<std::mutex> lock(g_shared.m);
    return g_shared.opts;
}

Snapshot last()
{
    std::lock_guard<std::mutex> lock(g_shared.m);
    return g_shared.snap;
}

bool same_track(const Snapshot& a, const Snapshot& b)
{
    return a.valid && b.valid && a.title == b.title && a.artist == b.artist && a.album == b.album &&
           a.app_id == b.app_id;
}

} // namespace detail

bool available() { return detail::backend_available(); }

bool start(const Options& o, std::function<void(const Snapshot&)> on_change)
{
    Shared& g = g_shared;
    Options fixed = o;
    if (fixed.resync_ms < 500)
        fixed.resync_ms = 500;
    bool was;
    {
        std::lock_guard<std::mutex> lock(g.m);
        was         = g.running;
        g.opts      = fixed;
        g.on_change = std::move(on_change);
        ++g.generation;
        g.running = true;
        g.have    = false;
    }
    if (was)
    {
        detail::backend_wake();
        return true;
    }
    if (!detail::backend_start())
    {
        std::lock_guard<std::mutex> lock(g.m);
        g.running   = false;
        g.on_change = nullptr;
        return false;
    }
    return true;
}

void set_options(const Options& o)
{
    Options fixed = o;
    if (fixed.resync_ms < 500)
        fixed.resync_ms = 500;
    {
        std::lock_guard<std::mutex> lock(g_shared.m);
        g_shared.opts = fixed;
    }
    detail::backend_wake();
}

void stop()
{
    Shared& g = g_shared;
    {
        std::lock_guard<std::mutex> lock(g.m);
        if (!g.running)
            return;
        g.running = false;
        ++g.generation;
    }
    detail::backend_stop();
    std::lock_guard<std::mutex> lock(g.m);
    g.on_change = nullptr;
    g.snap      = Snapshot();
    g.have      = false;
}

bool running()
{
    std::lock_guard<std::mutex> lock(g_shared.m);
    return g_shared.running;
}

Snapshot current() { return detail::last(); }

double live_position(const Snapshot& s)
{
    if (s.position < 0)
        return -1;
    double p = s.position;
    if (s.advancing)
    {
        const double age =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - s.position_at).count();
        if (age > 0)
            p += age * (s.rate > 0 ? s.rate : 1.0);
    }
    if (s.duration >= 0 && p > s.duration)
        p = s.duration;
    return p;
}

bool send(Command c) { return detail::backend_send(c); }

} // namespace nowplaying
} // namespace dil
