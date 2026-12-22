// dil::audio on Windows: WASAPI, shared mode, event-driven.
//
// One thread per stream, MTA, registered with MMCSS as "Pro Audio". It owns
// every COM object of the stream: start/stop and device changes reach it
// through a control event rather than by calling into the client from another
// apartment. The format is always 32-bit float at the device's channel count;
// a rate other than the device's is asked of the engine's own converter
// (AUTOCONVERTPCM). Latency::Low on a device that allows it goes through
// IAudioClient3 at the engine's smallest period.
//
// A default device change (headphones in or out) or a device that goes away
// tears the client down and opens the new default on the same thread; the
// callback carries on, perhaps at a new rate (Callbacks::moved says so).

#include "dil/audio/dil_audio_backend.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "ole32.lib")

namespace dil {
namespace audio {
namespace detail {
namespace {

// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, spelled out so no ksuser.lib is needed.
const GUID kSubtypeFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

template <typename T>
void release(T*& p)
{
    if (p)
    {
        p->Release();
        p = nullptr;
    }
}

// Hears the default device change, and pokes the stream's thread.
class Notify final : public IMMNotificationClient
{
public:
    Notify(EDataFlow flow, HANDLE ctl, std::atomic<bool>* changed)
        : flow_(flow), ctl_(ctl), changed_(changed)
    {
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG r = --refs_;
        if (r == 0)
            delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override
    {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient))
        {
            *out = (IMMNotificationClient*)this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override
    {
        if (flow == flow_ && role == eConsole)
        {
            changed_->store(true);
            SetEvent(ctl_);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    std::atomic<ULONG> refs_{1};
    EDataFlow          flow_;
    HANDLE             ctl_;
    std::atomic<bool>* changed_;
};

// MMCSS, from avrt.dll when it is there.
// Not a function's own static: that is set up on first use with no lock in a
// DIL build (/Zc:threadSafeInit-), and two audio threads can start at once.
// Two that both load it only add to the module's count.
std::atomic<HMODULE> g_avrt{ nullptr };

HANDLE mmcss_join()
{
    using Fn = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
    HMODULE avrt = g_avrt.load(std::memory_order_acquire);
    if (!avrt)
    {
        avrt = LoadLibraryW(L"avrt.dll");
        if (avrt)
            g_avrt.store(avrt, std::memory_order_release);
    }
    if (!avrt)
        return nullptr;
    auto fn = (Fn)(void*)GetProcAddress(avrt, "AvSetMmThreadCharacteristicsW");
    DWORD task = 0;
    return fn ? fn(L"Pro Audio", &task) : nullptr;
}

void mmcss_leave(HANDLE h)
{
    using Fn = BOOL(WINAPI*)(HANDLE);
    HMODULE avrt = GetModuleHandleW(L"avrt.dll");
    if (!avrt || !h)
        return;
    auto fn = (Fn)(void*)GetProcAddress(avrt, "AvRevertMmThreadCharacteristics");
    if (fn)
        fn(h);
}

class WasapiDevice final : public Device
{
public:
    WasapiDevice(bool capture, const StreamOptions& want, const Callbacks& cb)
        : capture_(capture), want_(want), cb_(cb)
    {
        evt_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        ctl_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }

    ~WasapiDevice() override
    {
        quit_.store(true);
        SetEvent(ctl_);
        if (thread_.joinable())
            thread_.join();
        CloseHandle(evt_);
        CloseHandle(ctl_);
    }

    // Starts the thread and waits for its first open to succeed or fail.
    bool open(std::string& error)
    {
        thread_ = std::thread([this] { run(); });
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait(lock, [this] { return ready_; });
        if (!ok_)
        {
            error = error_;
            lock.unlock();
            quit_.store(true);
            SetEvent(ctl_);
            thread_.join();
            return false;
        }
        return true;
    }

    Granted granted() const override
    {
        std::lock_guard<std::mutex> lock(mu_);
        return granted_;
    }

    void start() override
    {
        want_running_.store(true);
        SetEvent(ctl_);
    }

    void stop() override
    {
        want_running_.store(false);
        SetEvent(ctl_);
    }

    uint64_t glitches() const override { return glitches_.load(); }

private:
    const bool      capture_;
    StreamOptions   want_;
    Callbacks       cb_;
    HANDLE          evt_ = nullptr;
    HANDLE          ctl_ = nullptr;
    std::thread     thread_;

    mutable std::mutex      mu_;
    std::condition_variable cv_;
    bool                    ready_ = false;
    bool                    ok_    = false;
    std::string             error_;
    Granted                 granted_;

    std::atomic<bool>     quit_{false};
    std::atomic<bool>     want_running_{true};
    std::atomic<bool>     changed_{false};
    std::atomic<uint64_t> glitches_{0};

    // The thread's own.
    IMMDeviceEnumerator* enumr_   = nullptr;
    IMMDevice*           device_  = nullptr;
    IAudioClient*        client_  = nullptr;
    IAudioRenderClient*  render_  = nullptr;
    IAudioCaptureClient* capcl_   = nullptr;
    UINT32               frames_  = 0;      // the client's buffer
    int                  ch_      = 2;
    bool                 running_ = false;
    std::vector<float>   zeros_;

    void report(bool ok, const std::string& err)
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (ready_)
            return;
        ready_ = true;
        ok_    = ok;
        error_ = err;
        cv_.notify_all();
    }

    static std::string hr_text(const char* what, HRESULT hr)
    {
        char buf[96];
        snprintf(buf, sizeof buf, "%s failed (0x%08lx)", what, (unsigned long)hr);
        return buf;
    }

    void teardown()
    {
        if (client_ && running_)
            client_->Stop();
        running_ = false;
        release(render_);
        release(capcl_);
        release(client_);
        release(device_);
    }

    // Opens the default device's client; false with `err` set.
    bool setup(std::string& err)
    {
        HRESULT hr = enumr_->GetDefaultAudioEndpoint(capture_ ? eCapture : eRender, eConsole, &device_);
        if (FAILED(hr))
        {
            err = capture_ ? "no microphone" : "no audio output device";
            return false;
        }
        hr = device_->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&client_);
        if (FAILED(hr))
        {
            err = hr_text("IMMDevice::Activate", hr);
            return false;
        }

        WAVEFORMATEX* mix = nullptr;
        hr = client_->GetMixFormat(&mix);
        if (FAILED(hr) || !mix)
        {
            err = hr_text("GetMixFormat", hr);
            return false;
        }
        const int mix_rate = (int)mix->nSamplesPerSec;
        const int mix_ch   = mix->nChannels;
        bool mix_float = mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
            mix_float = ((WAVEFORMATEXTENSIBLE*)mix)->SubFormat == kSubtypeFloat;
        mix_float = mix_float && mix->wBitsPerSample == 32;

        const int rate = want_.sample_rate > 0 ? want_.sample_rate : mix_rate;
        ch_            = mix_ch;

        WAVEFORMATEXTENSIBLE fmt = {};
        fmt.Format.wFormatTag           = WAVE_FORMAT_EXTENSIBLE;
        fmt.Format.nChannels            = (WORD)ch_;
        fmt.Format.nSamplesPerSec       = (DWORD)rate;
        fmt.Format.wBitsPerSample       = 32;
        fmt.Format.nBlockAlign          = (WORD)(4 * ch_);
        fmt.Format.nAvgBytesPerSec      = (DWORD)(rate * 4 * ch_);
        fmt.Format.cbSize               = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
        fmt.Samples.wValidBitsPerSample = 32;
        fmt.dwChannelMask               = mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE
                                              ? ((WAVEFORMATEXTENSIBLE*)mix)->dwChannelMask
                                              : (ch_ == 1 ? SPEAKER_FRONT_CENTER : SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
        fmt.SubFormat                   = kSubtypeFloat;

        // Low latency at the engine's own format: IAudioClient3's smallest period.
        bool   done   = false;
        UINT32 period = 0;   // frames per wake-up
        if (want_.latency == Latency::Low && rate == mix_rate && mix_float)
        {
            IAudioClient3* c3 = nullptr;
            if (SUCCEEDED(client_->QueryInterface(__uuidof(IAudioClient3), (void**)&c3)))
            {
                UINT32 def = 0, fund = 0, mn = 0, mx = 0;
                const HRESULT h1 = c3->GetSharedModeEnginePeriod(mix, &def, &fund, &mn, &mx);
                const HRESULT h2 = SUCCEEDED(h1) ? c3->InitializeSharedAudioStream(AUDCLNT_STREAMFLAGS_EVENTCALLBACK, mn, mix, nullptr) : h1;
                if (getenv("DIL_AUDIO_DEBUG"))
                    fprintf(stderr, "dil.audio: IAudioClient3 periods def %u fund %u min %u max %u: 0x%08lx 0x%08lx\n",
                            def, fund, mn, mx, (unsigned long)h1, (unsigned long)h2);
                if (SUCCEEDED(h2))
                {
                    done   = true;
                    period = mn;
                }
                c3->Release();
            }
        }
        CoTaskMemFree(mix);

        if (!done)
        {
            REFERENCE_TIME dur = 0;   // the engine's minimum
            if (want_.latency == Latency::Normal)
                dur = 200000;         // 20 ms
            else if (want_.latency == Latency::PowerSaving)
                dur = 1000000;        // 100 ms
            DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_NOPERSIST;
            if (rate != mix_rate || !mix_float)
                flags |= AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
            hr = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, dur, 0, (WAVEFORMATEX*)&fmt, nullptr);
            if (FAILED(hr))
            {
                err = hr_text("IAudioClient::Initialize", hr);
                return false;
            }
        }

        hr = client_->SetEventHandle(evt_);
        if (FAILED(hr))
        {
            err = hr_text("SetEventHandle", hr);
            return false;
        }
        client_->GetBufferSize(&frames_);
        hr = capture_ ? client_->GetService(__uuidof(IAudioCaptureClient), (void**)&capcl_)
                      : client_->GetService(__uuidof(IAudioRenderClient), (void**)&render_);
        if (FAILED(hr))
        {
            err = hr_text("GetService", hr);
            return false;
        }
        zeros_.assign((size_t)frames_ * ch_ + 64, 0.0f);

        REFERENCE_TIME lat = 0;
        client_->GetStreamLatency(&lat);
        Granted g;
        g.sample_rate   = rate;
        g.channels      = ch_;
        // Frames a wake-up asks for -- the engine's period -- which is what
        // AAudio's burst is too; the whole buffer is about two of them.
        if (!period)
        {
            REFERENCE_TIME def = 0, mn = 0;
            if (SUCCEEDED(client_->GetDevicePeriod(&def, &mn)) && def > 0)
                period = (UINT32)((def * rate + 5000000) / 10000000);
        }
        g.buffer_frames = (int)(period && period < frames_ ? period : frames_);
        g.latency_ms    = lat / 10000.0 + (capture_ ? 0.0 : 1000.0 * frames_ / rate);
        {
            std::lock_guard<std::mutex> lock(mu_);
            granted_ = g;
        }

        return true;
    }

    // Output starts with a full buffer, so the first period is not a glitch.
    void prefill()
    {
        BYTE* data = nullptr;
        UINT32 pad = 0;
        if (capture_ || FAILED(client_->GetCurrentPadding(&pad)) || pad >= frames_)
            return;
        if (SUCCEEDED(render_->GetBuffer(frames_ - pad, &data)))
        {
            cb_.render(cb_.user, (float*)data, (int)(frames_ - pad), ch_);
            render_->ReleaseBuffer(frames_ - pad, 0);
        }
    }

    void set_running(bool on)
    {
        if (!client_ || on == running_)
            return;
        if (on)
        {
            prefill();
            client_->Start();
        }
        else
            client_->Stop();
        running_ = on;
    }

    // Returns false when the device went away.
    bool pump()
    {
        if (capture_)
        {
            UINT32 n = 0;
            for (;;)
            {
                HRESULT hr = capcl_->GetNextPacketSize(&n);
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED)
                    return false;
                if (FAILED(hr) || n == 0)
                    return true;
                BYTE*  data  = nullptr;
                UINT32 got   = 0;
                DWORD  flags = 0;
                hr = capcl_->GetBuffer(&data, &got, &flags, nullptr, nullptr);
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED)
                    return false;
                if (FAILED(hr))
                    return true;
                if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY)
                    glitches_.fetch_add(1);
                const float* src = (const float*)data;
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) && (size_t)got * ch_ <= zeros_.size())
                    src = zeros_.data();
                if (got)
                    cb_.capture(cb_.user, src, (int)got, ch_);
                capcl_->ReleaseBuffer(got);
            }
        }

        UINT32 pad = 0;
        HRESULT hr = client_->GetCurrentPadding(&pad);
        if (hr == AUDCLNT_E_DEVICE_INVALIDATED)
            return false;
        if (FAILED(hr))
            return true;
        if (pad == 0)
            glitches_.fetch_add(1);   // the engine had drained it: it played silence
        const UINT32 avail = frames_ - pad;
        if (avail == 0)
            return true;
        BYTE* data = nullptr;
        hr = render_->GetBuffer(avail, &data);
        if (hr == AUDCLNT_E_DEVICE_INVALIDATED)
            return false;
        if (FAILED(hr))
            return true;
        cb_.render(cb_.user, (float*)data, (int)avail, ch_);
        render_->ReleaseBuffer(avail, 0);
        return true;
    }

    void run()
    {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        HANDLE mm = mmcss_join();

        Notify* notify = nullptr;
        std::string err;
        bool ok = SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                             __uuidof(IMMDeviceEnumerator), (void**)&enumr_));
        if (!ok)
            err = "no audio service (MMDeviceEnumerator)";
        else
        {
            notify = new Notify(capture_ ? eCapture : eRender, ctl_, &changed_);
            enumr_->RegisterEndpointNotificationCallback(notify);
            ok = setup(err);
        }
        report(ok, err);

        if (ok)
        {
            set_running(want_running_.load());
            HANDLE waits[2] = {evt_, ctl_};
            while (!quit_.load())
            {
                const DWORD r = WaitForMultipleObjects(2, waits, FALSE, 2000);
                if (quit_.load())
                    break;
                bool lost = false;
                if (r == WAIT_OBJECT_0 + 1 || r == WAIT_TIMEOUT)
                {
                    if (changed_.exchange(false))
                        lost = true;
                    else if (client_)
                        set_running(want_running_.load());
                }
                else if (r == WAIT_OBJECT_0 && client_ && running_)
                    lost = !pump();

                if (lost || !client_)
                {
                    // Follow the default device: tear down, and open whatever is
                    // default now, retrying while there is none.
                    teardown();
                    std::string e;
                    if (setup(e))
                    {
                        if (cb_.moved)
                            cb_.moved(cb_.user, granted());
                        set_running(want_running_.load());
                    }
                    else
                    {
                        teardown();
                        WaitForSingleObject(ctl_, 500);
                    }
                }
            }
        }

        teardown();
        if (enumr_ && notify)
            enumr_->UnregisterEndpointNotificationCallback(notify);
        if (notify)
            notify->Release();
        release(enumr_);
        mmcss_leave(mm);
        if (SUCCEEDED(co))
            CoUninitialize();
    }
};

} // namespace

std::unique_ptr<Device> open_output(const StreamOptions& want, const Callbacks& cb, std::string& error)
{
    std::unique_ptr<WasapiDevice> d(new WasapiDevice(false, want, cb));
    if (!d->open(error))
        return nullptr;
    return d;
}

std::unique_ptr<Device> open_input(const StreamOptions& want, const Callbacks& cb, std::string& error)
{
#if DIL_AUDIO_RECORD
    std::unique_ptr<WasapiDevice> d(new WasapiDevice(true, want, cb));
    if (!d->open(error))
        return nullptr;
    return d;
#else
    (void)want;
    (void)cb;
    error = "recording is not in this build (dil_app(... AUDIO record))";
    return nullptr;
#endif
}

bool backend_available() { return true; }

} // namespace detail
} // namespace audio
} // namespace dil
