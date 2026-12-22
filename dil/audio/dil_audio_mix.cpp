// dil::audio::mixer -- N voices into one shared Out. See dil_audio.h.
//
// The audio thread owns the live voices: it hears of new ones, gain changes
// and stops through a command ring, and hands finished ones back through a
// retire ring, so nothing is locked, allocated or freed on it. The frame
// thread drains the retire ring from a frame-task hook (the audio thread wakes
// the host for it), runs each voice's on_end, and frees it there.

#include "dil/audio/dil_audio.h"
#include "dil/audio/dil_audio_backend.h"
#include "dil/audio/dil_audio_dsp.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_after.h"

#include <algorithm>
#include <map>
#include <mutex>

namespace dil {
namespace audio {
namespace mixer {
namespace {

using detail::Resampler;
using detail::Ring;

constexpr int kSlots     = 64;
constexpr int kBlock     = 512;     // frames mixed at a time
constexpr int kRampMax   = 480;     // samples a gain change ramps over (10 ms at 48 kHz)

// A voice as the audio thread holds it. Made and freed on the control side.
struct Live
{
    std::shared_ptr<Voice> keep;     // control side's reference; the audio thread uses `v`
    Voice*    v        = nullptr;
    VoiceId   id       = 0;
    int       vrate    = 0;
    int       vch      = 2;
    float     gain     = 1.0f;       // where the ramp is
    float     target   = 1.0f;       // what was asked
    bool      paused   = false;
    bool      stopping = false;
    bool      ended    = false;      // the voice said so
    int       rs_rate  = 0;          // the device rate the resampler was set up for
    Resampler rs;
    std::vector<float> vbuf;         // kBlock frames at the voice's channels
};

enum class Op : uint8_t { Add, Gain, Pause, Stop, Master };

struct Cmd
{
    Op      op   = Op::Add;
    VoiceId id   = 0;
    float   f    = 0;
    Live*   live = nullptr;
};

std::recursive_mutex             g_mu;          // the control side
Ring<Cmd>                        g_cmds(1024);
Ring<Live*>                      g_retired(1024);
std::map<VoiceId, std::pair<Live*, std::function<void()>>> g_entries;
VoiceId                          g_next_id = 0;

Out             g_out;
std::string     g_error;
StreamOptions   g_options;
int             g_idle_ms    = 5000;
bool            g_keep_open  = false;
TimerHandle     g_idle_timer;
bool            g_hooked     = false;

bool            g_offline    = false;
int             g_off_rate   = 48000;
int             g_off_ch     = 2;

std::atomic<float> g_master{1.0f};
std::atomic<bool>  g_wake_pending{false};

// The audio thread's own state.
Live*              t_live[kSlots] = {};
bool               t_retired_any  = false;
float              t_master       = 1.0f;
std::vector<float> t_dev(kBlock * 8);       // one block at the device's channels

// Hands a slot's voice back to the frame thread.
void retire(Live*& s)
{
    g_retired.push(s);
    s             = nullptr;
    t_retired_any = true;
}

int pull_voice(void* user, float* out, int frames)
{
    Live* l = (Live*)user;
    if (l->ended)
        return 0;
    const int got = l->v->pull(out, frames);
    if (got < frames)
        l->ended = true;
    return got;
}

void apply(const Cmd& c)
{
    if (c.op == Op::Add)
    {
        for (Live*& s : t_live)
            if (!s)
            {
                s = c.live;
                return;
            }
        Live* l  = c.live;   // no room: retired at once
        l->ended = true;
        retire(l);
        return;
    }
    if (c.op == Op::Master)
    {
        t_master = c.f;
        return;
    }
    for (Live* s : t_live)
        if (s && s->id == c.id)
        {
            if (c.op == Op::Gain)
                s->target = c.f;
            else if (c.op == Op::Pause)
                s->paused = c.f != 0.0f;
            else
                s->stopping = true;
            return;
        }
}

// Mixes one block of `frames` (<= kBlock) frames into `out`, which is zeroed.
void mix_block(float* out, int frames, int dch, int rate)
{
    for (Live*& s : t_live)
    {
        if (!s)
            continue;
        Live& l = *s;
        const float goal = (l.paused || l.stopping) ? 0.0f : l.target;

        // Paused (or stopping) and faded: nothing pulled, nothing heard. A
        // voice merely at gain 0 -- a muted Player or SoundEffect -- still
        // plays on in silence, so its position moves and it ends (review
        // 2026-11-01b: a muted Player stayed at 0 ms and never finished).
        if (l.gain == 0.0f && goal == 0.0f && !l.ended && (l.paused || l.stopping))
        {
            if (l.stopping)
                retire(s);
            continue;
        }

        // The voice's frames, at the device's rate, in the voice's channels.
        int got;
        detail::PullFn pf{pull_voice, &l};
        if (l.vrate == rate)
            got = pull_voice(&l, l.vbuf.data(), frames);
        else
        {
            if (l.rs_rate != rate)
            {
                // First block, or the device moved to a new rate.
                l.rs.setup(l.vrate, rate, l.vch);
                l.rs_rate = rate;
            }
            got = l.rs.process(l.vbuf.data(), frames, pf);
        }

        // Gain, ramped, and into the device's channels.
        const int ramp  = std::min(frames, kRampMax);
        const float step = (goal - l.gain) / (float)(ramp > 0 ? ramp : 1);
        float g = l.gain;
        for (int f = 0; f < got; ++f)
        {
            if (f < ramp)
                g += step;
            else
                g = goal;
            const float* v = &l.vbuf[(size_t)f * l.vch];
            float* d = out + (size_t)f * dch;
            const float a = v[0] * g;
            const float b = (l.vch > 1 ? v[1] : v[0]) * g;
            if (dch == 1)
                d[0] += 0.5f * (a + b);
            else
            {
                d[0] += a;
                d[1] += b;
            }
        }
        l.gain = got >= ramp ? goal : g;

        if (got < frames || (l.stopping && l.gain == 0.0f))
        {
            l.ended = true;
            retire(s);
        }
    }
}

void render(float* out, int frames, int channels)
{
    // Before the commands: an Add with every slot taken retires its voice right there,
    // and that voice's end has to wake the frame like any other.
    t_retired_any = false;
    Cmd c;
    while (g_cmds.pop(c))
        apply(c);

    const int rate = callback_rate();
    int done = 0;
    while (done < frames)
    {
        const int n = std::min(frames - done, kBlock);
        float* dst = out + (size_t)done * channels;
        std::fill(dst, dst + (size_t)n * channels, 0.0f);
        float* two = channels <= 2 ? dst : t_dev.data();
        if (channels > 2)
            std::fill(two, two + (size_t)n * 2, 0.0f);
        const int mch = channels <= 2 ? channels : 2;

        mix_block(two, n, mch, rate);

        const float m = t_master;
        if (channels > 2)
        {
            for (int f = 0; f < n; ++f)
            {
                dst[(size_t)f * channels]     = detail::clamp_sample(two[(size_t)f * 2] * m);
                dst[(size_t)f * channels + 1] = detail::clamp_sample(two[(size_t)f * 2 + 1] * m);
            }
        }
        else
        {
            for (int i = 0; i < n * channels; ++i)
                dst[i] = detail::clamp_sample(dst[i] * m);
        }
        done += n;
    }

    // The frame thread has to hear about what ended, idle host or not.
    if (t_retired_any && !g_wake_pending.exchange(true))
        wake_host();
}

void schedule_idle_close();

// The frame-task hook: what the audio thread finished with.
void drain()
{
    g_wake_pending.store(false);
    std::vector<std::function<void()>> ends;
    {
        std::lock_guard<std::recursive_mutex> lock(g_mu);
        Live* l;
        bool  any = false;
        while (g_retired.pop(l))
        {
            any = true;
            auto it = g_entries.find(l->id);
            if (it != g_entries.end())
            {
                if (it->second.second)
                    ends.push_back(std::move(it->second.second));
                g_entries.erase(it);
            }
            delete l;
        }
        // Only when the last voice ended just now: this hook runs at the top
        // of every frame, and re-arming the timer each time put the close off
        // for as long as anything animated -- the device stayed open, and a
        // timer was made a frame (review 2026-11-06b).
        if (any && g_entries.empty())
            schedule_idle_close();
    }
    for (auto& fn : ends)
        fn();
}

void close_now()
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    if (!g_entries.empty() || g_keep_open)
        return;
    g_out.close();
    // Whatever was still in the audio thread's hands went with the stream's
    // thread; nothing was live, so nothing is lost.
    for (Live*& s : t_live)
        s = nullptr;
}

void schedule_idle_close()
{
    if (g_offline || g_keep_open || !g_out.valid())
        return;
    g_idle_timer.cancel();
    g_idle_timer = dil::after(g_idle_ms, [] { close_now(); });
}

bool ensure_open()
{
    if (!g_hooked)
    {
        add_frame_task_hook(drain);
        g_hooked = true;
    }
    g_idle_timer.cancel();
    if (g_offline || g_out.valid())
        return true;
    g_out = Out::open(g_options, [](float* out, int frames, int channels) { render(out, frames, channels); });
    if (!g_out.valid())
    {
        g_error = g_out.error();
        g_out   = Out();
        return false;
    }
    g_error.clear();
    return true;
}

// A command the audio thread takes at its next callback. False when the ring
// is full (a thousand it has not taken -- a stalled device): the caller drops it.
bool send(const Cmd& c) { return g_cmds.push(c); }

} // namespace

VoiceId play(std::shared_ptr<Voice> v, float gain, std::function<void()> on_end)
{
    if (!v || v->channels() < 1 || v->sample_rate() < 1)
        return 0;
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    if (!ensure_open())
        return 0;

    Live* l   = new Live;
    l->v      = v.get();
    l->keep   = std::move(v);
    l->id     = ++g_next_id;
    if (l->id == 0)
        l->id = ++g_next_id;
    l->vrate  = l->v->sample_rate();
    l->vch    = std::min(l->v->channels(), 2);
    l->gain   = gain;       // a sound starts as it starts; ramps are for changes
    l->target = gain;
    l->vbuf.assign((size_t)kBlock * std::max(l->v->channels(), 2), 0.0f);
    if (l->v->channels() > 2)
        l->vch = l->v->channels();   // pulled as is; the first two are heard
    // The resampler is set up here, off the audio thread, for the rate the
    // device has now; a later device move sets it up again there.
    const int rate = g_offline ? g_off_rate : g_out.granted().sample_rate;
    if (rate > 0 && rate != l->vrate)
    {
        l->rs.setup(l->vrate, rate, l->vch);
        l->rs_rate = rate;
    }
    Cmd c;
    c.op   = Op::Add;
    c.id   = l->id;
    c.live = l;
    if (!send(c))
    {
        delete l;
        g_error = "the audio thread is not taking commands";
        return 0;
    }
    g_entries[c.id] = {l, std::move(on_end)};
    return c.id;
}

void set_gain(VoiceId id, float gain)
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    if (!g_entries.count(id))
        return;
    Cmd c;
    c.op = Op::Gain;
    c.id = id;
    c.f  = gain < 0 ? 0 : gain;
    send(c);
}

void set_paused(VoiceId id, bool paused)
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    if (!g_entries.count(id))
        return;
    Cmd c;
    c.op = Op::Pause;
    c.id = id;
    c.f  = paused ? 1.0f : 0.0f;
    send(c);
}

void stop(VoiceId id)
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    if (!g_entries.count(id))
        return;
    Cmd c;
    c.op = Op::Stop;
    c.id = id;
    send(c);
}

bool active(VoiceId id)
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    return id != 0 && g_entries.count(id) != 0;
}

void set_master_gain(float gain)
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    g_master.store(gain);
    Cmd c;
    c.op = Op::Master;
    c.f  = gain;
    if (g_offline || g_out.valid())
        send(c);
    else
        t_master = gain;   // no audio thread to race with
}

float master_gain() { return g_master.load(); }

Granted granted()
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    if (g_offline)
    {
        Granted g;
        g.sample_rate   = g_off_rate;
        g.channels      = g_off_ch;
        g.buffer_frames = kBlock;
        return g;
    }
    return g_out.granted();
}

std::string error()
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    return g_error;
}

uint64_t underruns()
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    return g_out.underruns();
}

void set_idle_close_ms(int ms)
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    g_idle_ms = ms < 0 ? 0 : ms;
}

void set_keep_open(bool on)
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    g_keep_open = on;
    if (on)
        g_idle_timer.cancel();
    else if (g_entries.empty())
        schedule_idle_close();
}

StreamOptions options()
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    return g_options;
}

void set_options(const StreamOptions& options)
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    const bool same = options.sample_rate == g_options.sample_rate && options.channels == g_options.channels &&
                      options.latency == g_options.latency && options.usage == g_options.usage;
    g_options = options;
    if (same || g_offline || !g_out.valid())
        return;
    // Open now with what was asked. The live voices are the mixer's, not the
    // stream's: closing joins the old audio thread, and the new one carries
    // them on (resampled again if the rate changed).
    g_out.close();
    ensure_open();
}

void use_offline(int rate, int channels)
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    g_out.close();
    g_offline  = true;
    g_off_rate = rate;
    g_off_ch   = channels;
}

void use_device()
{
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    g_offline = false;
}

void render_offline(float* out, int frames)
{
    detail::set_callback_rate(g_off_rate);
    render(out, frames, g_off_ch);
    detail::set_callback_rate(0);
}

} // namespace mixer
} // namespace audio
} // namespace dil
