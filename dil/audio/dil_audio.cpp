// dil::audio's streams: Out and In over a backend Device, and focus's front
// end. See dil_audio.h.

#include "dil/audio/dil_audio.h"
#include "dil/audio/dil_audio_backend.h"
#include "dil/runtime/dil_after.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>

namespace dil {
namespace audio {
namespace detail {

// What a handle shares. The device calls back into it on the audio thread; the
// numbers it reports are atomics because the frame thread reads them while
// the audio thread (or a reopen) writes them.
struct Stream
{
    RenderFn  render;
    CaptureFn capture;
    std::unique_ptr<Device> dev;
    std::string error;

    int                   want_channels = 2;
    std::atomic<int>      rate{0};
    std::atomic<int>      dev_channels{0};
    std::atomic<int>      buffer_frames{0};
    std::atomic<int>      latency_us{0};
    std::atomic<uint64_t> frames{0};
    std::atomic<int>      reopened{0};

    // The app's channel count differs from the device's: the callback works
    // in this and the samples are mapped across. Sized once, at open.
    static constexpr int kScratchFrames = 4096;
    std::vector<float> scratch;

    ~Stream() { dev.reset(); }   // the device's thread ends before the rest goes

    void take(const Granted& g)
    {
        rate.store(g.sample_rate);
        dev_channels.store(g.channels);
        buffer_frames.store(g.buffer_frames);
        latency_us.store((int)(g.latency_ms * 1000.0));
    }

    Granted granted() const
    {
        Granted g;
        g.sample_rate   = rate.load();
        g.channels      = want_channels;
        g.buffer_frames = buffer_frames.load();
        g.latency_ms    = latency_us.load() / 1000.0;
        return g;
    }
};

namespace {

// Device channels from the app's: mono goes to the first two, stereo to the
// first two with the rest silent, and anything else to one.
void spread(const float* src, int src_ch, float* dst, int dst_ch, int frames)
{
    for (int f = 0; f < frames; ++f)
    {
        const float* s = src + (size_t)f * src_ch;
        float*       d = dst + (size_t)f * dst_ch;
        if (dst_ch == 1)
        {
            float sum = 0;
            for (int c = 0; c < src_ch; ++c)
                sum += s[c];
            d[0] = sum / (float)src_ch;
            continue;
        }
        d[0] = s[0];
        d[1] = src_ch > 1 ? s[1] : s[0];
        for (int c = 2; c < dst_ch; ++c)
            d[c] = 0.0f;
    }
}

// The app's channels from the device's: the first two make stereo, their
// average makes mono.
void gather(const float* src, int src_ch, float* dst, int dst_ch, int frames)
{
    for (int f = 0; f < frames; ++f)
    {
        const float* s = src + (size_t)f * src_ch;
        float*       d = dst + (size_t)f * dst_ch;
        const float  l = s[0];
        const float  r = src_ch > 1 ? s[1] : s[0];
        if (dst_ch == 1)
            d[0] = 0.5f * (l + r);
        else
        {
            d[0] = l;
            d[1] = r;
        }
    }
}

thread_local int t_rate = 0;

void render_trampoline(void* user, float* out, int frames, int channels)
{
    Stream* s = (Stream*)user;
    t_rate    = s->rate.load(std::memory_order_relaxed);
    if (t_rate <= 0)
    {
        // The backend's first fill, before open() has the numbers: silence.
        std::fill(out, out + (size_t)frames * channels, 0.0f);
        return;
    }
    if (channels == s->want_channels)
        s->render(out, frames, channels);
    else
    {
        int done = 0;
        while (done < frames)
        {
            const int n = std::min(frames - done, Stream::kScratchFrames);
            s->render(s->scratch.data(), n, s->want_channels);
            spread(s->scratch.data(), s->want_channels, out + (size_t)done * channels, channels, n);
            done += n;
        }
    }
    s->frames.fetch_add((uint64_t)frames, std::memory_order_relaxed);
}

void capture_trampoline(void* user, const float* in, int frames, int channels)
{
    Stream* s = (Stream*)user;
    t_rate    = s->rate.load(std::memory_order_relaxed);
    if (t_rate <= 0)
        return;
    if (channels == s->want_channels)
        s->capture(in, frames, channels);
    else
    {
        int done = 0;
        while (done < frames)
        {
            const int n = std::min(frames - done, Stream::kScratchFrames);
            gather(in + (size_t)done * channels, channels, s->scratch.data(), s->want_channels, n);
            s->capture(s->scratch.data(), n, s->want_channels);
            done += n;
        }
    }
    s->frames.fetch_add((uint64_t)frames, std::memory_order_relaxed);
}

void moved_trampoline(void* user, const Granted& g)
{
    Stream* s = (Stream*)user;
    s->take(g);
    s->reopened.fetch_add(1);
}

std::shared_ptr<Stream> open_stream(const StreamOptions& o, RenderFn r, CaptureFn c)
{
    auto s           = std::make_shared<Stream>();
    s->render        = std::move(r);
    s->capture       = std::move(c);
    s->want_channels = o.channels == 1 ? 1 : 2;
    s->scratch.assign((size_t)Stream::kScratchFrames * 2, 0.0f);

    StreamOptions want = o;
    want.channels      = s->want_channels;

    Callbacks cb;
    cb.user  = s.get();
    cb.moved = moved_trampoline;
    if (s->render)
        cb.render = render_trampoline;
    else
        cb.capture = capture_trampoline;

    std::string err;
    s->dev = s->render ? open_output(want, cb, err) : open_input(want, cb, err);
    if (!s->dev)
    {
        s->error = err.empty() ? std::string("no audio device") : err;
        return s;
    }
    s->take(s->dev->granted());
    return s;
}

} // namespace

void set_callback_rate(int rate) { t_rate = rate; }

} // namespace detail

int callback_rate() { return detail::t_rate; }

//-----------------------------------------------------------------------------
// Out
//-----------------------------------------------------------------------------

Out Out::open(const StreamOptions& options, RenderFn render)
{
    Out o;
    if (!render)
        return o;
    o.s_ = detail::open_stream(options, std::move(render), {});
    return o;
}

bool Out::valid() const { return s_ && s_->dev; }

std::string Out::error() const
{
    if (!s_)
        return "not open";
    return s_->error;
}

Granted Out::granted() const { return valid() ? s_->granted() : Granted{}; }

void Out::stop()
{
    if (valid())
        s_->dev->stop();
}

void Out::start()
{
    if (valid())
        s_->dev->start();
}

void Out::close() { s_.reset(); }

uint64_t Out::underruns() const { return valid() ? s_->dev->glitches() : 0; }
uint64_t Out::frames() const { return s_ ? s_->frames.load() : 0; }
int      Out::reopened() const { return s_ ? s_->reopened.load() : 0; }

//-----------------------------------------------------------------------------
// In
//-----------------------------------------------------------------------------

In In::open(const StreamOptions& options, CaptureFn capture)
{
    In i;
    if (!capture)
        return i;
    i.s_ = detail::open_stream(options, {}, std::move(capture));
    return i;
}

bool In::valid() const { return s_ && s_->dev; }

std::string In::error() const
{
    if (!s_)
        return "not open";
    return s_->error;
}

Granted In::granted() const { return valid() ? s_->granted() : Granted{}; }

void In::stop()
{
    if (valid())
        s_->dev->stop();
}

void In::start()
{
    if (valid())
        s_->dev->start();
}

void     In::close() { s_.reset(); }
uint64_t In::overruns() const { return valid() ? s_->dev->glitches() : 0; }
uint64_t In::frames() const { return s_ ? s_->frames.load() : 0; }

bool can_play() { return detail::backend_available(); }

bool can_record()
{
#if DIL_AUDIO_RECORD
    return detail::backend_available();
#else
    return false;
#endif
}

//-----------------------------------------------------------------------------
// Focus
//-----------------------------------------------------------------------------
//
// One platform request stands while any caller holds one; every holder hears
// every change.

namespace focus {
namespace {

std::mutex                                     g_mu;
std::map<int, std::function<void(Change)>>     g_holders;
int                                            g_next = 0;

void notify(int change)
{
    dil::post([change] {
        std::vector<std::function<void(Change)>> fns;
        {
            std::lock_guard<std::mutex> lock(g_mu);
            for (auto& kv : g_holders)
                fns.push_back(kv.second);
        }
        for (auto& fn : fns)
            if (fn)
                fn((Change)change);
    });
}

} // namespace

int request(std::function<void(Change)> on_change)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_holders.empty() && !detail::focus_request(notify, (int)mixer::options().usage))
        return 0;
    const int id  = ++g_next;
    g_holders[id] = std::move(on_change);
    return id;
}

void abandon(int id)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_holders.erase(id) && g_holders.empty())
        detail::focus_abandon();
}

} // namespace focus

} // namespace audio
} // namespace dil
