// dil::audio on Android: AAudio.
//
// AAudio is API 26 and DIL apps build for 24, so libaaudio.so is dlopen'd and
// every entry point looked up; on Android 7 the open fails and says so -- or,
// with dil_app(... AUDIO opensl), falls back to OpenSL ES
// (dil_audio_opensl.cpp). The NDK's header is used for its types and numbers
// only.
//
// The data callback renders straight into AAudio's buffer on its own
// high-priority thread. A device that goes away (headphones out, a Bluetooth
// headset turning off) ends the stream with AAUDIO_ERROR_DISCONNECTED; it is
// reopened on a thread of ours -- AAudio forbids closing from its own
// callback -- on whatever is default now, and Callbacks::moved says so.

#include "dil/audio/dil_audio_backend.h"

#include <aaudio/AAudio.h>
#include <android/log.h>
#include <dlfcn.h>
#include <time.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <type_traits>

#define DIL_AU_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "dil.audio", __VA_ARGS__)
#define DIL_AU_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "dil.audio", __VA_ARGS__)

namespace dil {
namespace audio {
namespace detail {

#if DIL_AUDIO_OPENSL
std::unique_ptr<Device> opensl_open(bool input, const StreamOptions& want, const Callbacks& cb, std::string& error);
#endif

namespace {

using DataCb  = aaudio_data_callback_result_t (*)(AAudioStream*, void*, void*, int32_t);
using ErrorCb = void (*)(AAudioStream*, void*, aaudio_result_t);

// libaaudio.so's entry points.
struct Api
{
    bool ok = false;
    aaudio_result_t (*createStreamBuilder)(AAudioStreamBuilder**);
    void (*setDirection)(AAudioStreamBuilder*, aaudio_direction_t);
    void (*setSampleRate)(AAudioStreamBuilder*, int32_t);
    void (*setChannelCount)(AAudioStreamBuilder*, int32_t);
    void (*setFormat)(AAudioStreamBuilder*, aaudio_format_t);
    void (*setSharingMode)(AAudioStreamBuilder*, aaudio_sharing_mode_t);
    void (*setPerformanceMode)(AAudioStreamBuilder*, aaudio_performance_mode_t);
    void (*setDataCallback)(AAudioStreamBuilder*, DataCb, void*);
    void (*setErrorCallback)(AAudioStreamBuilder*, ErrorCb, void*);
    void (*setUsage)(AAudioStreamBuilder*, aaudio_usage_t);                 // 28, may be null
    void (*setContentType)(AAudioStreamBuilder*, aaudio_content_type_t);    // 28, may be null
    void (*setInputPreset)(AAudioStreamBuilder*, aaudio_input_preset_t);    // 28, may be null
    aaudio_result_t (*openStream)(AAudioStreamBuilder*, AAudioStream**);
    aaudio_result_t (*builderDelete)(AAudioStreamBuilder*);
    aaudio_result_t (*requestStart)(AAudioStream*);
    aaudio_result_t (*requestStop)(AAudioStream*);
    aaudio_result_t (*close)(AAudioStream*);
    int32_t (*getSampleRate)(AAudioStream*);
    int32_t (*getChannelCount)(AAudioStream*);
    int32_t (*getFramesPerBurst)(AAudioStream*);
    int32_t (*getBufferSizeInFrames)(AAudioStream*);
    aaudio_result_t (*setBufferSizeInFrames)(AAudioStream*, int32_t);
    int32_t (*getXRunCount)(AAudioStream*);
    aaudio_format_t (*getFormat)(AAudioStream*);
    int64_t (*getFramesWritten)(AAudioStream*);
    int64_t (*getFramesRead)(AAudioStream*);
    aaudio_result_t (*getTimestamp)(AAudioStream*, clockid_t, int64_t*, int64_t*);
    const char* (*convertResultToText)(aaudio_result_t);
};

Api g_api;
bool g_api_tried = false;

const Api* api()
{
    if (g_api_tried)
        return g_api.ok ? &g_api : nullptr;
    g_api_tried = true;
    void* so = dlopen("libaaudio.so", RTLD_NOW);
    if (!so)
        return nullptr;
    bool all = true;
    auto get = [&](auto& fn, const char* name, bool required = true) {
        fn = (std::remove_reference_t<decltype(fn)>)dlsym(so, name);
        if (!fn && required)
            all = false;
    };
    Api& a = g_api;
    get(a.createStreamBuilder, "AAudio_createStreamBuilder");
    get(a.setDirection, "AAudioStreamBuilder_setDirection");
    get(a.setSampleRate, "AAudioStreamBuilder_setSampleRate");
    get(a.setChannelCount, "AAudioStreamBuilder_setChannelCount");
    get(a.setFormat, "AAudioStreamBuilder_setFormat");
    get(a.setSharingMode, "AAudioStreamBuilder_setSharingMode");
    get(a.setPerformanceMode, "AAudioStreamBuilder_setPerformanceMode");
    get(a.setDataCallback, "AAudioStreamBuilder_setDataCallback");
    get(a.setErrorCallback, "AAudioStreamBuilder_setErrorCallback");
    get(a.setUsage, "AAudioStreamBuilder_setUsage", false);
    get(a.setContentType, "AAudioStreamBuilder_setContentType", false);
    get(a.setInputPreset, "AAudioStreamBuilder_setInputPreset", false);
    get(a.openStream, "AAudioStreamBuilder_openStream");
    get(a.builderDelete, "AAudioStreamBuilder_delete");
    get(a.requestStart, "AAudioStream_requestStart");
    get(a.requestStop, "AAudioStream_requestStop");
    get(a.close, "AAudioStream_close");
    get(a.getSampleRate, "AAudioStream_getSampleRate");
    get(a.getChannelCount, "AAudioStream_getChannelCount");
    get(a.getFramesPerBurst, "AAudioStream_getFramesPerBurst");
    get(a.getBufferSizeInFrames, "AAudioStream_getBufferSizeInFrames");
    get(a.setBufferSizeInFrames, "AAudioStream_setBufferSizeInFrames");
    get(a.getXRunCount, "AAudioStream_getXRunCount");
    get(a.getFormat, "AAudioStream_getFormat");
    get(a.getFramesWritten, "AAudioStream_getFramesWritten");
    get(a.getFramesRead, "AAudioStream_getFramesRead");
    get(a.getTimestamp, "AAudioStream_getTimestamp");
    get(a.convertResultToText, "AAudio_convertResultToText");
    a.ok = all;
    return a.ok ? &a : nullptr;
}

int64_t now_ns()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

class AAudioDevice final : public Device
{
public:
    AAudioDevice(bool input, const StreamOptions& want, const Callbacks& cb)
        : input_(input), want_(want), cb_(cb)
    {
    }

    ~AAudioDevice() override
    {
        // Under th_mu_, so an error callback either saw closing_ and starts
        // nothing, or has handed its thread over already and it is joined
        // here. Unordered, a disconnect at the moment of closing could start
        // a reopen after the check -- on a freed device, and a joinable
        // std::thread destroyed with it (review 2026-11-04g).
        std::thread reopener;
        {
            std::lock_guard<std::mutex> hold(th_mu_);
            closing_.store(true);
            reopener = std::move(reopener_);
        }
        if (reopener.joinable())
            reopener.join();
        std::lock_guard<std::mutex> lock(mu_);
        close_stream();
    }

    bool open(std::string& error)
    {
        std::lock_guard<std::mutex> lock(mu_);
        return open_stream(error) && start_stream(error);
    }

    Granted granted() const override
    {
        std::lock_guard<std::mutex> lock(mu_);
        Granted g = granted_;
        // The latency now, from where the hardware is against what was written.
        const Api* a = api();
        int64_t pos = 0, at = 0;
        if (s_ && a->getTimestamp(s_, CLOCK_MONOTONIC, &pos, &at) == AAUDIO_OK && g.sample_rate > 0)
        {
            const int64_t mine = input_ ? a->getFramesRead(s_) : a->getFramesWritten(s_);
            const double  hw   = (double)(input_ ? pos - mine : mine - pos) * 1000.0 / g.sample_rate;
            const double  age  = (double)(now_ns() - at) / 1e6;
            g.latency_ms = input_ ? hw + age : hw - age;
            if (g.latency_ms < 0)
                g.latency_ms = 0;
        }
        return g;
    }

    void start() override
    {
        std::lock_guard<std::mutex> lock(mu_);
        running_ = true;
        if (s_)
            api()->requestStart(s_);
    }

    void stop() override
    {
        std::lock_guard<std::mutex> lock(mu_);
        running_ = false;
        if (s_)
            api()->requestStop(s_);
    }

    uint64_t glitches() const override
    {
        std::lock_guard<std::mutex> lock(mu_);
        return base_xruns_ + (uint64_t)(s_ ? api()->getXRunCount(s_) : 0);
    }

private:
    const bool      input_;
    StreamOptions   want_;
    Callbacks       cb_;
    mutable std::mutex mu_;
    AAudioStream*   s_ = nullptr;
    Granted         granted_;
    bool            running_ = true;
    uint64_t        base_xruns_ = 0;      // xruns of streams since closed
    std::thread     reopener_;          // under th_mu_
    std::mutex      th_mu_;             // reopener_ and the closing_ it is checked against
    std::atomic<bool> closing_{false};
    std::atomic<bool> reopening_{false};

    static aaudio_data_callback_result_t on_data(AAudioStream*, void* user, void* data, int32_t frames)
    {
        AAudioDevice* d = (AAudioDevice*)user;
        if (d->input_)
            d->cb_.capture(d->cb_.user, (const float*)data, frames, d->granted_.channels);
        else
            d->cb_.render(d->cb_.user, (float*)data, frames, d->granted_.channels);
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    static void on_error(AAudioStream*, void* user, aaudio_result_t err)
    {
        AAudioDevice* d = (AAudioDevice*)user;
        if (err != AAUDIO_ERROR_DISCONNECTED)
            return;
        std::lock_guard<std::mutex> hold(d->th_mu_);
        if (d->closing_.load() || d->reopening_.exchange(true))
            return;
        // Not from this thread: AAudio's callback thread may not close its stream.
        if (d->reopener_.joinable())
            d->reopener_.detach();   // a finished earlier reopen
        d->reopener_ = std::thread([d] { d->reopen(); });
    }

    void reopen()
    {
        for (int attempt = 0; attempt < 50 && !closing_.load(); ++attempt)
        {
            std::string err;
            {
                std::lock_guard<std::mutex> lock(mu_);
                close_stream();
                if (open_stream(err) && (!running_ || start_stream(err)))
                {
                    DIL_AU_LOGI("followed the device change: %d Hz, %d ch", granted_.sample_rate, granted_.channels);
                    if (cb_.moved)
                        cb_.moved(cb_.user, granted_);
                    reopening_.store(false);
                    return;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        reopening_.store(false);
        DIL_AU_LOGE("the audio device went away and no other could be opened");
    }

    void close_stream()
    {
        if (!s_)
            return;
        const Api* a = api();
        base_xruns_ += (uint64_t)a->getXRunCount(s_);
        a->requestStop(s_);
        a->close(s_);
        s_ = nullptr;
    }

    bool open_stream(std::string& error)
    {
        const Api* a = api();
        AAudioStreamBuilder* b = nullptr;
        aaudio_result_t r = a->createStreamBuilder(&b);
        if (r != AAUDIO_OK)
        {
            error = std::string("AAudio_createStreamBuilder: ") + a->convertResultToText(r);
            return false;
        }
        a->setDirection(b, input_ ? AAUDIO_DIRECTION_INPUT : AAUDIO_DIRECTION_OUTPUT);
        if (want_.sample_rate > 0)
            a->setSampleRate(b, want_.sample_rate);
        a->setChannelCount(b, want_.channels == 1 ? 1 : 2);
        a->setFormat(b, AAUDIO_FORMAT_PCM_FLOAT);
        a->setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
        a->setPerformanceMode(b, want_.latency == Latency::Low ? AAUDIO_PERFORMANCE_MODE_LOW_LATENCY
                                 : want_.latency == Latency::PowerSaving ? AAUDIO_PERFORMANCE_MODE_POWER_SAVING
                                                                         : AAUDIO_PERFORMANCE_MODE_NONE);
        if (input_)
        {
            if (a->setInputPreset)
                a->setInputPreset(b, AAUDIO_INPUT_PRESET_GENERIC);
        }
        else
        {
            const bool alarm = want_.usage == Usage::Alarm;
            if (a->setUsage)
                a->setUsage(b, alarm ? AAUDIO_USAGE_ALARM : AAUDIO_USAGE_MEDIA);
            if (a->setContentType)
                a->setContentType(b, alarm ? AAUDIO_CONTENT_TYPE_SONIFICATION : AAUDIO_CONTENT_TYPE_MUSIC);
        }
        a->setDataCallback(b, on_data, this);
        a->setErrorCallback(b, on_error, this);
        r = a->openStream(b, &s_);
        a->builderDelete(b);
        if (r != AAUDIO_OK || !s_)
        {
            s_ = nullptr;
            error = std::string(input_ ? "could not open the microphone: " : "could not open the audio output: ") +
                    a->convertResultToText(r);
            return false;
        }
        if (a->getFormat(s_) != AAUDIO_FORMAT_PCM_FLOAT)
        {
            close_stream();
            error = "the audio device would not take float samples";
            return false;
        }
        const int32_t burst = a->getFramesPerBurst(s_);
        // Low latency: two bursts in the buffer, the usual floor without glitches.
        if (want_.latency == Latency::Low && burst > 0)
            a->setBufferSizeInFrames(s_, burst * 2);
        granted_.sample_rate   = a->getSampleRate(s_);
        granted_.channels      = a->getChannelCount(s_);
        granted_.buffer_frames = burst;
        const int32_t buf      = a->getBufferSizeInFrames(s_);
        granted_.latency_ms    = granted_.sample_rate > 0 ? 1000.0 * buf / granted_.sample_rate : 0;
        return true;
    }

    bool start_stream(std::string& error)
    {
        const aaudio_result_t r = api()->requestStart(s_);
        if (r != AAUDIO_OK)
        {
            error = std::string("AAudioStream_requestStart: ") + api()->convertResultToText(r);
            close_stream();
            return false;
        }
        return true;
    }
};

std::unique_ptr<Device> open(bool input, const StreamOptions& want, const Callbacks& cb, std::string& error)
{
    if (api())
    {
        std::unique_ptr<AAudioDevice> d(new AAudioDevice(input, want, cb));
        if (d->open(error))
            return d;
        return nullptr;
    }
#if DIL_AUDIO_OPENSL
    return opensl_open(input, want, cb, error);
#else
    error = "no AAudio on this device (Android 8.0 and later); dil_app(... AUDIO opensl) adds OpenSL ES for Android 7";
    return nullptr;
#endif
}

} // namespace

std::unique_ptr<Device> open_output(const StreamOptions& want, const Callbacks& cb, std::string& error)
{
    return open(false, want, cb, error);
}

std::unique_ptr<Device> open_input(const StreamOptions& want, const Callbacks& cb, std::string& error)
{
#if DIL_AUDIO_RECORD
    return open(true, want, cb, error);
#else
    (void)want;
    (void)cb;
    error = "recording is not in this build (dil_app(... AUDIO record))";
    return nullptr;
#endif
}

bool backend_available()
{
#if DIL_AUDIO_OPENSL
    return true;
#else
    return api() != nullptr;
#endif
}

} // namespace detail
} // namespace audio
} // namespace dil
