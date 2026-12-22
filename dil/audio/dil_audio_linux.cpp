// dil::audio on Linux: PipeWire if its daemon answers, else
// PulseAudio (which a PipeWire system also serves, through pipewire-pulse),
// else ALSA's "default" device. All three are dlopen'd through dil::dl
// (dil/support/dil_dl.h), so a machine without one still starts and simply
// tries the next; the headers come from the sysroot (tools/linux/make-sysroot.py:
// libpipewire-0.3-dev, libspa-0.2-dev, libpulse-dev, libasound2-dev). SPA's
// format builder is inline in its header, so no libspa is loaded.
//
// PipeWire and PulseAudio follow the default device themselves; ALSA's
// "default" is whatever the system's configuration says.

#include "dil/audio/dil_audio_backend.h"
#include "dil/support/dil_dl.h"

#include <alsa/asoundlib.h>
#include <pipewire/pipewire.h>
#include <pulse/pulseaudio.h>
#include <spa/param/audio/format-utils.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

// ---- the libraries ---------------------------------------------------------------

namespace dil {
namespace dl {

#define DIL_FNS_PW(F, O)                                                                        \
    F(pw_init) F(pw_get_library_version) F(pw_thread_loop_new) F(pw_thread_loop_destroy) F(pw_thread_loop_start)         \
    F(pw_thread_loop_stop) F(pw_thread_loop_lock) F(pw_thread_loop_unlock)                     \
    F(pw_thread_loop_get_loop) F(pw_stream_new_simple) F(pw_stream_destroy) F(pw_stream_connect) \
    F(pw_stream_dequeue_buffer) F(pw_stream_queue_buffer) F(pw_stream_set_active)              \
    F(pw_properties_new)
DIL_DL_LIBRARY(PipeWire, DIL_FNS_PW, "libpipewire-0.3.so.0")

#define DIL_FNS_PA(F, O)                                                                        \
    F(pa_threaded_mainloop_new) F(pa_threaded_mainloop_get_api) F(pa_threaded_mainloop_start)  \
    F(pa_threaded_mainloop_stop) F(pa_threaded_mainloop_free) F(pa_threaded_mainloop_lock)     \
    F(pa_threaded_mainloop_unlock) F(pa_threaded_mainloop_wait) F(pa_threaded_mainloop_signal) \
    F(pa_context_new) F(pa_context_set_state_callback) F(pa_context_connect)                   \
    F(pa_context_get_state) F(pa_context_disconnect) F(pa_context_unref)                       \
    F(pa_stream_new) F(pa_stream_set_state_callback) F(pa_stream_set_write_callback)           \
    F(pa_stream_set_read_callback) F(pa_stream_set_underflow_callback)                         \
    F(pa_stream_connect_playback) F(pa_stream_connect_record) F(pa_stream_begin_write)          \
    F(pa_stream_write) F(pa_stream_peek) F(pa_stream_drop) F(pa_stream_get_state)              \
    F(pa_stream_disconnect) F(pa_stream_unref) F(pa_stream_cork) F(pa_operation_unref)
DIL_DL_LIBRARY(Pulse, DIL_FNS_PA, "libpulse.so.0")

#define DIL_FNS_ALSA(F, O)                                                                      \
    F(snd_pcm_open) F(snd_pcm_close) F(snd_pcm_set_params) F(snd_pcm_get_params)               \
    F(snd_pcm_writei) F(snd_pcm_readi) F(snd_pcm_recover) F(snd_pcm_prepare) F(snd_pcm_drop)   \
    F(snd_pcm_start) F(snd_strerror)
DIL_DL_LIBRARY(Alsa, DIL_FNS_ALSA, "libasound.so.2")
} // namespace dl
} // namespace dil

namespace dil {
namespace audio {
namespace detail {
namespace {

int latency_frames(Latency l, int rate)
{
    switch (l)
    {
    case Latency::Low:         return rate / 200;   // 5 ms
    case Latency::PowerSaving: return rate / 10;    // 100 ms
    case Latency::Normal:      break;
    }
    return rate / 50;                               // 20 ms
}

//-----------------------------------------------------------------------------
// PipeWire
//-----------------------------------------------------------------------------

class PwDevice final : public Device
{
public:
    PwDevice(bool input, const StreamOptions& want, const Callbacks& cb)
        : input_(input), want_(want), cb_(cb)
    {
    }

    ~PwDevice() override
    {
        const dl::PipeWire& pw = dl::PipeWire::get();
        if (loop_)
            pw.pw_thread_loop_stop(loop_);
        if (stream_)
            pw.pw_stream_destroy(stream_);
        if (loop_)
            pw.pw_thread_loop_destroy(loop_);
    }

    bool open(std::string& error)
    {
        const dl::PipeWire& pw = dl::PipeWire::get();
        pw.pw_init(nullptr, nullptr);
        // Asked of the library there is, not of the headers built with (the sysroot's are
        // 0.3.19's, where pw_buffer ends before `requested`).
        int major = 0, minor = 0, micro = 0;
        if (const char* v = pw.pw_get_library_version())
            sscanf(v, "%d.%d.%d", &major, &minor, &micro);
        says_frames_ = major > 0 || minor > 3 || (minor == 3 && micro >= 49);
        rate_  = want_.sample_rate > 0 ? want_.sample_rate : 48000;
        ch_    = want_.channels == 1 ? 1 : 2;
        quant_ = latency_frames(want_.latency, rate_);

        loop_ = pw.pw_thread_loop_new("dil-audio", nullptr);
        if (!loop_)
        {
            error = "pw_thread_loop_new failed";
            return false;
        }
        char lat[32];
        snprintf(lat, sizeof lat, "%d/%d", quant_, rate_);
        pw_properties* props = pw.pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio",
                                                    PW_KEY_MEDIA_CATEGORY, input_ ? "Capture" : "Playback",
                                                    PW_KEY_MEDIA_ROLE, "Music", PW_KEY_NODE_LATENCY, lat, nullptr);
        events_         = {};
        events_.version = PW_VERSION_STREAM_EVENTS;
        events_.process = on_process;
        events_.state_changed = on_state;

        pw.pw_thread_loop_lock(loop_);
        stream_ = pw.pw_stream_new_simple(pw.pw_thread_loop_get_loop(loop_), input_ ? "dil-audio-in" : "dil-audio",
                                          props, &events_, this);
        if (!stream_)
        {
            pw.pw_thread_loop_unlock(loop_);
            error = "pw_stream_new_simple failed";
            return false;
        }
        uint8_t buf[1024];
        spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
        spa_audio_info_raw info = {};
        info.format   = SPA_AUDIO_FORMAT_F32;
        info.channels = (uint32_t)ch_;
        info.rate     = (uint32_t)rate_;
        if (ch_ == 2)
        {
            info.position[0] = SPA_AUDIO_CHANNEL_FL;
            info.position[1] = SPA_AUDIO_CHANNEL_FR;
        }
        else
            info.position[0] = SPA_AUDIO_CHANNEL_MONO;
        const spa_pod* params[1] = { spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info) };
        const int r = pw.pw_stream_connect(stream_, input_ ? PW_DIRECTION_INPUT : PW_DIRECTION_OUTPUT, PW_ID_ANY,
                                           (pw_stream_flags)(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                                             PW_STREAM_FLAG_RT_PROCESS),
                                           params, 1);
        pw.pw_thread_loop_unlock(loop_);
        if (r < 0 || pw.pw_thread_loop_start(loop_) < 0)
        {
            error = "pw_stream_connect failed";
            return false;
        }
        // No daemon shows as an error state at once; give it a moment to say.
        for (int i = 0; i < 50 && state_.load() == PW_STREAM_STATE_CONNECTING; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (state_.load() == PW_STREAM_STATE_ERROR || state_.load() == PW_STREAM_STATE_UNCONNECTED)
        {
            error = "no PipeWire daemon";
            return false;
        }
        granted_.sample_rate   = rate_;
        granted_.channels      = ch_;
        granted_.buffer_frames = quant_;
        granted_.latency_ms    = 2000.0 * quant_ / rate_;
        return true;
    }

    // Whether it found something to play to. A daemon that answers need not
    // have any audio: Ubuntu 22.04 runs PipeWire for screen sharing, with
    // PulseAudio as the sound server, and a stream there sits PAUSED for ever.
    bool linked() const
    {
        for (int i = 0; i < 40 && state_.load() == PW_STREAM_STATE_PAUSED; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return state_.load() == PW_STREAM_STATE_STREAMING;
    }

    Granted  granted() const override { return granted_; }
    uint64_t glitches() const override { return 0; }

    void start() override { set_active(true); }
    void stop() override { set_active(false); }

private:
    const bool        input_;
    StreamOptions     want_;
    Callbacks         cb_;
    int               rate_ = 48000, ch_ = 2, quant_ = 960;
    pw_thread_loop*   loop_   = nullptr;
    pw_stream*        stream_ = nullptr;
    pw_stream_events  events_ = {};
    Granted           granted_;
    std::atomic<int>  state_{PW_STREAM_STATE_CONNECTING};
    bool              says_frames_ = false;   // pw_buffer has `requested`

    void set_active(bool on)
    {
        const dl::PipeWire& pw = dl::PipeWire::get();
        pw.pw_thread_loop_lock(loop_);
        pw.pw_stream_set_active(stream_, on);
        pw.pw_thread_loop_unlock(loop_);
    }

    static void on_state(void* user, pw_stream_state, pw_stream_state state, const char*)
    {
        ((PwDevice*)user)->state_.store(state);
    }

    static void on_process(void* user)
    {
        PwDevice* d = (PwDevice*)user;
        const dl::PipeWire& pw = dl::PipeWire::get();
        pw_buffer* b = pw.pw_stream_dequeue_buffer(d->stream_);
        if (!b)
            return;
        spa_buffer* buf = b->buffer;
        spa_data&   sd  = buf->datas[0];
        if (!sd.data)
        {
            pw.pw_stream_queue_buffer(d->stream_, b);
            return;
        }
        const uint32_t stride = 4u * (uint32_t)d->ch_;
        if (d->input_)
        {
            const uint32_t off = sd.chunk->offset < sd.maxsize ? sd.chunk->offset : 0;
            const uint32_t n   = (sd.chunk->size < sd.maxsize - off ? sd.chunk->size : sd.maxsize - off) / stride;
            if (n)
                d->cb_.capture(d->cb_.user, (const float*)((const uint8_t*)sd.data + off), (int)n, d->ch_);
        }
        else
        {
            uint32_t n = sd.maxsize / stride;
            // What the graph wants this time. Giving our own quantum instead, whatever the
            // graph's is, leaves a gap in each cycle when it is the larger.
            struct Since0349   // pw_buffer from 0.3.49 on
            {
                spa_buffer* buffer;
                void*       user_data;
                uint64_t    size, requested;
            };
            const uint64_t asked = d->says_frames_ ? ((const Since0349*)b)->requested : 0;
            const uint32_t give  = asked ? (uint32_t)asked : (uint32_t)d->quant_;
            if (give < n)
                n = give;
            d->cb_.render(d->cb_.user, (float*)sd.data, (int)n, d->ch_);
            sd.chunk->offset = 0;
            sd.chunk->stride = (int32_t)stride;
            sd.chunk->size   = n * stride;
        }
        pw.pw_stream_queue_buffer(d->stream_, b);
    }
};

//-----------------------------------------------------------------------------
// PulseAudio
//-----------------------------------------------------------------------------

class PaDevice final : public Device
{
public:
    PaDevice(bool input, const StreamOptions& want, const Callbacks& cb)
        : input_(input), want_(want), cb_(cb)
    {
    }

    ~PaDevice() override
    {
        const dl::Pulse& pa = dl::Pulse::get();
        if (!ml_)
            return;
        pa.pa_threaded_mainloop_lock(ml_);
        if (s_)
        {
            pa.pa_stream_disconnect(s_);
            pa.pa_stream_unref(s_);
        }
        if (ctx_)
        {
            pa.pa_context_disconnect(ctx_);
            pa.pa_context_unref(ctx_);
        }
        pa.pa_threaded_mainloop_unlock(ml_);
        pa.pa_threaded_mainloop_stop(ml_);
        pa.pa_threaded_mainloop_free(ml_);
    }

    bool open(std::string& error)
    {
        const dl::Pulse& pa = dl::Pulse::get();
        rate_ = want_.sample_rate > 0 ? want_.sample_rate : 48000;
        ch_   = want_.channels == 1 ? 1 : 2;
        ml_   = pa.pa_threaded_mainloop_new();
        if (!ml_)
        {
            error = "pa_threaded_mainloop_new failed";
            return false;
        }
        ctx_ = pa.pa_context_new(pa.pa_threaded_mainloop_get_api(ml_), "DIL");
        pa.pa_context_set_state_callback(ctx_, on_signal, this);
        if (pa.pa_context_connect(ctx_, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0 ||
            pa.pa_threaded_mainloop_start(ml_) < 0)
        {
            error = "no PulseAudio server";
            return false;
        }
        pa.pa_threaded_mainloop_lock(ml_);
        for (;;)
        {
            const pa_context_state_t st = pa.pa_context_get_state(ctx_);
            if (st == PA_CONTEXT_READY)
                break;
            if (!PA_CONTEXT_IS_GOOD(st))
            {
                pa.pa_threaded_mainloop_unlock(ml_);
                error = "no PulseAudio server";
                return false;
            }
            pa.pa_threaded_mainloop_wait(ml_);
        }

        pa_sample_spec spec = {};
        spec.format   = PA_SAMPLE_FLOAT32LE;
        spec.rate     = (uint32_t)rate_;
        spec.channels = (uint8_t)ch_;
        s_ = pa.pa_stream_new(ctx_, input_ ? "dil-audio-in" : "dil-audio", &spec, nullptr);
        pa.pa_stream_set_state_callback(s_, on_signal, this);
        const int frames = latency_frames(want_.latency, rate_);
        pa_buffer_attr attr;
        attr.maxlength = (uint32_t)-1;
        attr.tlength   = input_ ? (uint32_t)-1 : (uint32_t)(frames * 4 * ch_);
        attr.prebuf    = (uint32_t)-1;
        attr.minreq    = (uint32_t)-1;
        attr.fragsize  = input_ ? (uint32_t)(frames * 4 * ch_) : (uint32_t)-1;
        int r;
        if (input_)
        {
            pa.pa_stream_set_read_callback(s_, on_read, this);
            r = pa.pa_stream_connect_record(s_, nullptr, &attr, PA_STREAM_ADJUST_LATENCY);
        }
        else
        {
            pa.pa_stream_set_write_callback(s_, on_write, this);
            pa.pa_stream_set_underflow_callback(s_, on_underflow, this);
            r = pa.pa_stream_connect_playback(s_, nullptr, &attr, PA_STREAM_ADJUST_LATENCY, nullptr, nullptr);
        }
        if (r < 0)
        {
            pa.pa_threaded_mainloop_unlock(ml_);
            error = "pa_stream_connect failed";
            return false;
        }
        for (;;)
        {
            const pa_stream_state_t st = pa.pa_stream_get_state(s_);
            if (st == PA_STREAM_READY)
                break;
            if (!PA_STREAM_IS_GOOD(st))
            {
                pa.pa_threaded_mainloop_unlock(ml_);
                error = "the PulseAudio stream failed";
                return false;
            }
            pa.pa_threaded_mainloop_wait(ml_);
        }
        pa.pa_threaded_mainloop_unlock(ml_);
        granted_.sample_rate   = rate_;
        granted_.channels      = ch_;
        granted_.buffer_frames = frames;
        granted_.latency_ms    = 1000.0 * frames / rate_;
        return true;
    }

    Granted  granted() const override { return granted_; }
    uint64_t glitches() const override { return glitches_.load(); }
    void     start() override { cork(false); }
    void     stop() override { cork(true); }

private:
    const bool      input_;
    StreamOptions   want_;
    Callbacks       cb_;
    int             rate_ = 48000, ch_ = 2;
    pa_threaded_mainloop* ml_  = nullptr;
    pa_context*     ctx_ = nullptr;
    pa_stream*      s_   = nullptr;
    Granted         granted_;
    std::atomic<uint64_t> glitches_{0};

    void cork(bool on)
    {
        const dl::Pulse& pa = dl::Pulse::get();
        pa.pa_threaded_mainloop_lock(ml_);
        if (pa_operation* op = pa.pa_stream_cork(s_, on ? 1 : 0, nullptr, nullptr))
            pa.pa_operation_unref(op);   // not waited for, only let go
        pa.pa_threaded_mainloop_unlock(ml_);
    }

    static void on_signal(void*, void* user) { dl::Pulse::get().pa_threaded_mainloop_signal(((PaDevice*)user)->ml_, 0); }
    static void on_signal(pa_context*, void* user) { on_signal(static_cast<void*>(nullptr), user); }
    static void on_signal(pa_stream*, void* user) { on_signal(static_cast<void*>(nullptr), user); }
    static void on_underflow(pa_stream*, void* user) { ((PaDevice*)user)->glitches_.fetch_add(1); }

    static void on_write(pa_stream* s, size_t bytes, void* user)
    {
        PaDevice* d = (PaDevice*)user;
        const dl::Pulse& pa = dl::Pulse::get();
        void* data = nullptr;
        if (pa.pa_stream_begin_write(s, &data, &bytes) < 0 || !data)
            return;
        const size_t stride = 4u * (size_t)d->ch_;
        const int    n      = (int)(bytes / stride);
        d->cb_.render(d->cb_.user, (float*)data, n, d->ch_);
        pa.pa_stream_write(s, data, (size_t)n * stride, nullptr, 0, PA_SEEK_RELATIVE);
    }

    static void on_read(pa_stream* s, size_t, void* user)
    {
        PaDevice* d = (PaDevice*)user;
        const dl::Pulse& pa = dl::Pulse::get();
        const void* data = nullptr;
        size_t bytes = 0;
        while (pa.pa_stream_peek(s, &data, &bytes) == 0 && bytes > 0)
        {
            if (data)
                d->cb_.capture(d->cb_.user, (const float*)data, (int)(bytes / (4u * (size_t)d->ch_)), d->ch_);
            else
                d->glitches_.fetch_add(1);   // a hole in the stream
            pa.pa_stream_drop(s);
        }
    }
};

//-----------------------------------------------------------------------------
// ALSA
//-----------------------------------------------------------------------------

class AlsaDevice final : public Device
{
public:
    AlsaDevice(bool input, const StreamOptions& want, const Callbacks& cb)
        : input_(input), want_(want), cb_(cb)
    {
    }

    ~AlsaDevice() override
    {
        quit_.store(true);
        if (thread_.joinable())
            thread_.join();
        if (pcm_)
            dl::Alsa::get().snd_pcm_close(pcm_);
    }

    bool open(std::string& error)
    {
        const dl::Alsa& a = dl::Alsa::get();
        rate_ = want_.sample_rate > 0 ? want_.sample_rate : 48000;
        ch_   = want_.channels == 1 ? 1 : 2;
        int r = a.snd_pcm_open(&pcm_, "default", input_ ? SND_PCM_STREAM_CAPTURE : SND_PCM_STREAM_PLAYBACK, 0);
        if (r < 0)
        {
            error = std::string("ALSA: ") + a.snd_strerror(r);
            return false;
        }
        const unsigned latency_us = (unsigned)(2000000.0 * latency_frames(want_.latency, rate_) / rate_);
        r = a.snd_pcm_set_params(pcm_, SND_PCM_FORMAT_FLOAT_LE, SND_PCM_ACCESS_RW_INTERLEAVED, (unsigned)ch_,
                                 (unsigned)rate_, 1, latency_us);
        if (r < 0)
        {
            error = std::string("ALSA: ") + a.snd_strerror(r);
            return false;
        }
        snd_pcm_uframes_t buffer = 0, period = 0;
        a.snd_pcm_get_params(pcm_, &buffer, &period);
        period_ = period > 0 ? (int)period : rate_ / 100;
        buf_.assign((size_t)period_ * ch_, 0.0f);
        granted_.sample_rate   = rate_;
        granted_.channels      = ch_;
        granted_.buffer_frames = period_;
        granted_.latency_ms    = 1000.0 * (double)buffer / rate_;
        thread_ = std::thread([this] { run(); });
        return true;
    }

    Granted  granted() const override { return granted_; }
    uint64_t glitches() const override { return glitches_.load(); }
    void     start() override { running_.store(true); }
    void     stop() override { running_.store(false); }

private:
    const bool         input_;
    StreamOptions      want_;
    Callbacks          cb_;
    snd_pcm_t*         pcm_ = nullptr;
    int                rate_ = 48000, ch_ = 2, period_ = 480;
    std::vector<float> buf_;
    Granted            granted_;
    std::thread        thread_;
    std::atomic<bool>  quit_{false};
    std::atomic<bool>  running_{true};
    std::atomic<uint64_t> glitches_{0};

    void run()
    {
        const dl::Alsa& a = dl::Alsa::get();
        bool was_running = true;
        while (!quit_.load())
        {
            const bool on = running_.load();
            if (on != was_running)
            {
                if (on)
                    a.snd_pcm_prepare(pcm_);
                else
                    a.snd_pcm_drop(pcm_);
                was_running = on;
            }
            if (!on)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            snd_pcm_sframes_t r;
            if (input_)
            {
                r = a.snd_pcm_readi(pcm_, buf_.data(), (snd_pcm_uframes_t)period_);
                if (r > 0)
                    cb_.capture(cb_.user, buf_.data(), (int)r, ch_);
            }
            else
            {
                cb_.render(cb_.user, buf_.data(), period_, ch_);
                r = a.snd_pcm_writei(pcm_, buf_.data(), (snd_pcm_uframes_t)period_);
            }
            if (r < 0)
            {
                if (r == -EPIPE)
                    glitches_.fetch_add(1);
                if (a.snd_pcm_recover(pcm_, (int)r, 1) < 0)
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }
    }
};

std::unique_ptr<Device> open_any(bool input, const StreamOptions& want, const Callbacks& cb, std::string& error)
{
    std::string why;
    // A PipeWire stream with nothing to play to is kept back: what comes after
    // may do better, and if nothing does, a slow link beats no device. Having
    // done better once, it is not asked again (each open would wait for it).
    static std::atomic<bool> pw_silent[2];
    std::atomic<bool>&       silent = pw_silent[input ? 1 : 0];
    std::unique_ptr<PwDevice> kept;
    if (dl::PipeWire::get().ok && !silent.load())
    {
        std::unique_ptr<PwDevice> d(new PwDevice(input, want, cb));
        if (d->open(why))
        {
            if (d->linked())
                return d;
            kept = std::move(d);
        }
    }
    if (dl::Pulse::get().ok)
    {
        std::unique_ptr<PaDevice> d(new PaDevice(input, want, cb));
        if (d->open(why))
        {
            if (kept)
                silent.store(true);
            return d;
        }
    }
    if (dl::Alsa::get().ok)
    {
        std::unique_ptr<AlsaDevice> d(new AlsaDevice(input, want, cb));
        if (d->open(why))
        {
            if (kept)
                silent.store(true);
            return d;
        }
    }
    if (kept)
        return kept;
    error = why.empty() ? std::string("no PipeWire, PulseAudio or ALSA on this system") : why;
    return nullptr;
}

} // namespace

std::unique_ptr<Device> open_output(const StreamOptions& want, const Callbacks& cb, std::string& error)
{
    return open_any(false, want, cb, error);
}

std::unique_ptr<Device> open_input(const StreamOptions& want, const Callbacks& cb, std::string& error)
{
#if DIL_AUDIO_RECORD
    return open_any(true, want, cb, error);
#else
    (void)want;
    (void)cb;
    error = "recording is not in this build (dil_app(... AUDIO record))";
    return nullptr;
#endif
}

bool backend_available()
{
    return dl::PipeWire::get().ok || dl::Pulse::get().ok || dl::Alsa::get().ok;
}

} // namespace detail
} // namespace audio
} // namespace dil
