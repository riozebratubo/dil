// dil::volume on Linux: PulseAudio's default sink (see dil_volume.h). A
// PipeWire system answers the same protocol through pipewire-pulse.
//
// libpulse is dlopen'd (dil/support/dil_dl.h), so a machine without it still
// starts: available() is false there. One context is kept connected, on a
// mainloop of this module's own that each call iterates until its operation
// is done -- a call is one round trip to the sound server. "@DEFAULT_SINK@"
// names whichever sink is the default when the call is made, so plugging
// headphones in needs nothing here.
//
// Setting the level scales every channel together (pa_cvolume_scale), so a
// balance the user set stays as it was.

#include "dil/volume/dil_volume_backend.h"
#include "dil/support/dil_dl.h"

#include <pulse/pulseaudio.h>

#include <chrono>
#include <thread>

namespace dil {
namespace dl {
#define DIL_FNS_PAVOL(F, O)                                                                      \
    F(pa_mainloop_new) F(pa_mainloop_get_api) F(pa_mainloop_iterate) F(pa_mainloop_free)        \
    F(pa_context_new) F(pa_context_connect) F(pa_context_get_state) F(pa_context_disconnect)    \
    F(pa_context_unref) F(pa_context_get_sink_info_by_name) F(pa_context_set_sink_volume_by_name) \
    F(pa_context_set_sink_mute_by_name) F(pa_operation_get_state) F(pa_operation_unref)          \
    F(pa_operation_cancel) F(pa_cvolume_avg) F(pa_cvolume_max) F(pa_cvolume_scale) F(pa_cvolume_valid)
DIL_DL_LIBRARY(PulseVolume, DIL_FNS_PAVOL, "libpulse.so.0")
} // namespace dl
} // namespace dil

namespace dil {
namespace volume {
namespace detail {

namespace {

const char* const kSink = "@DEFAULT_SINK@";

struct Conn
{
    pa_mainloop* loop = nullptr;
    pa_context*  ctx  = nullptr;
};

Conn g_conn;

void drop()
{
    const dl::PulseVolume& p = dl::PulseVolume::get();
    if (g_conn.ctx)
    {
        p.pa_context_disconnect(g_conn.ctx);
        p.pa_context_unref(g_conn.ctx);
        g_conn.ctx = nullptr;
    }
    if (g_conn.loop)
    {
        p.pa_mainloop_free(g_conn.loop);
        g_conn.loop = nullptr;
    }
}

// Iterates the loop until `done` or two seconds have gone. False on the timeout.
template <class F> bool run_until(F done)
{
    const dl::PulseVolume& p     = dl::PulseVolume::get();
    const auto             until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!done())
    {
        // Not blocking: a blocking iterate waits for an event that may never
        // come, and the timeout would never be looked at.
        const int n = p.pa_mainloop_iterate(g_conn.loop, 0, nullptr);
        if (n < 0)
            return false;
        if (done())
            break;
        if (std::chrono::steady_clock::now() > until)
            return false;
        if (n == 0)
            std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return true;
}

// The connected context, connecting (again) when there is none or it failed.
pa_context* context()
{
    const dl::PulseVolume& p = dl::PulseVolume::get();
    if (!p.ok)
        return nullptr;
    if (g_conn.ctx && p.pa_context_get_state(g_conn.ctx) == PA_CONTEXT_READY)
        return g_conn.ctx;
    drop();
    g_conn.loop = p.pa_mainloop_new();
    if (!g_conn.loop)
        return nullptr;
    g_conn.ctx = p.pa_context_new(p.pa_mainloop_get_api(g_conn.loop), "dil-volume");
    if (!g_conn.ctx || p.pa_context_connect(g_conn.ctx, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0)
    {
        drop();
        return nullptr;
    }
    const bool up = run_until([&] {
        const pa_context_state_t s = p.pa_context_get_state(g_conn.ctx);
        return s == PA_CONTEXT_READY || s == PA_CONTEXT_FAILED || s == PA_CONTEXT_TERMINATED;
    });
    if (!up || p.pa_context_get_state(g_conn.ctx) != PA_CONTEXT_READY)
    {
        drop();
        return nullptr;
    }
    return g_conn.ctx;
}

// Waits for an operation; false when it timed out (it is cancelled then).
bool wait(pa_operation* op)
{
    const dl::PulseVolume& p = dl::PulseVolume::get();
    if (!op)
        return false;
    const bool ok = run_until([&] { return p.pa_operation_get_state(op) != PA_OPERATION_RUNNING; });
    if (!ok)
        p.pa_operation_cancel(op);
    p.pa_operation_unref(op);
    return ok;
}

struct Sink
{
    bool       found = false;
    pa_cvolume volume{};
    int        mute = 0;
};

void on_sink(pa_context*, const pa_sink_info* i, int eol, void* user)
{
    Sink* s = (Sink*)user;
    if (eol || !i)
        return;
    s->found  = true;
    s->volume = i->volume;
    s->mute   = i->mute;
}

bool read_sink(Sink& s)
{
    const dl::PulseVolume& p = dl::PulseVolume::get();
    pa_context*            c = context();
    if (!c)
        return false;
    if (!wait(p.pa_context_get_sink_info_by_name(c, kSink, &on_sink, &s)))
    {
        drop();
        return false;
    }
    return s.found;
}

struct Done
{
    int success = 0;
};

void on_done(pa_context*, int success, void* user) { ((Done*)user)->success = success; }

} // namespace

bool available()
{
    Sink s;
    return read_sink(s);
}

int level()
{
    const dl::PulseVolume& p = dl::PulseVolume::get();
    Sink                   s;
    if (!read_sink(s) || !p.pa_cvolume_valid(&s.volume))
        return -1;
    // The loudest channel, as the desktop's own slider shows it.
    const pa_volume_t v = p.pa_cvolume_max(&s.volume);
    return (int)(((double)v * 100.0) / PA_VOLUME_NORM + 0.5);
}

bool set_level(int percent)
{
    const dl::PulseVolume& p = dl::PulseVolume::get();
    Sink                   s;
    if (!read_sink(s) || !p.pa_cvolume_valid(&s.volume))
        return false;
    const pa_volume_t target = (pa_volume_t)((double)percent * PA_VOLUME_NORM / 100.0 + 0.5);
    p.pa_cvolume_scale(&s.volume, target);
    Done d;
    if (!wait(p.pa_context_set_sink_volume_by_name(g_conn.ctx, kSink, &s.volume, &on_done, &d)))
    {
        drop();
        return false;
    }
    return d.success != 0;
}

int muted()
{
    Sink s;
    if (!read_sink(s))
        return -1;
    return s.mute ? 1 : 0;
}

bool set_muted(bool m)
{
    const dl::PulseVolume& p = dl::PulseVolume::get();
    pa_context*            c = context();
    if (!c)
        return false;
    Done d;
    if (!wait(p.pa_context_set_sink_mute_by_name(c, kSink, m ? 1 : 0, &on_done, &d)))
    {
        drop();
        return false;
    }
    return d.success != 0;
}

} // namespace detail
} // namespace volume
} // namespace dil
