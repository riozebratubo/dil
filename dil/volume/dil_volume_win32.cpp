// dil::volume on Windows: Core Audio's endpoint volume of the default console
// render device (see dil_volume.h).
//
// The interface is cached, and dropped when an IMMNotificationClient hears the
// default device change or a device's state change. Without that the cache
// notices only a device that has gone away, the one case where its calls start
// failing: switching the default output in Settings leaves the old device
// present and answering, and the volume would go on moving on a device nobody
// is listening to.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <objbase.h>

#include <atomic>

#include "dil/volume/dil_volume_backend.h"

#pragma comment(lib, "ole32.lib")

namespace dil {
namespace volume {
namespace detail {

namespace {

std::atomic<bool> g_stale{ false };

class Notifier final : public IMMNotificationClient
{
public:
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG left = --refs_;
        if (left == 0)
            delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override
    {
        if (!out)
            return E_POINTER;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient))
        {
            *out = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override
    {
        if (flow == eRender && role == eConsole)
            g_stale = true;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override
    {
        g_stale = true;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    std::atomic<ULONG> refs_{ 1 };
};

struct State
{
    bool                  tried      = false;
    ULONGLONG             tried_at   = 0;
    IMMDeviceEnumerator*  enumerator = nullptr;
    IAudioEndpointVolume* endpoint   = nullptr;
    Notifier*             notifier   = nullptr;
};

State g_state;

void release_endpoint()
{
    if (g_state.endpoint)
    {
        g_state.endpoint->Release();
        g_state.endpoint = nullptr;
    }
}

// The default device's volume interface, resolved again when it moved. Null
// when there is no output device.
IAudioEndpointVolume* endpoint()
{
    State& s = g_state;
    // No enumerator yet -- the first try failed (the audio service still
    // starting, at login): tried again, at most every two seconds, since a
    // caller showing the level polls.
    if (s.tried && !s.enumerator && GetTickCount64() - s.tried_at >= 2000)
        s.tried = false;
    if (!s.tried)
    {
        s.tried    = true;
        s.tried_at = GetTickCount64();
        // The frame thread has COM already (an STA, for drag and drop); a
        // thread of the app's own may not. Either way is right for Core Audio.
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        (void)co;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                    (void**)&s.enumerator)))
            s.enumerator = nullptr;
        if (s.enumerator)
        {
            s.notifier = new Notifier();
            if (FAILED(s.enumerator->RegisterEndpointNotificationCallback(s.notifier)))
            {
                s.notifier->Release();
                s.notifier = nullptr;
            }
        }
    }
    if (!s.enumerator)
        return nullptr;
    if (g_stale.exchange(false))
        release_endpoint();
    if (s.endpoint)
    {
        float v = 0;
        if (SUCCEEDED(s.endpoint->GetMasterVolumeLevelScalar(&v)))
            return s.endpoint;
        release_endpoint();
    }
    IMMDevice* device = nullptr;
    if (FAILED(s.enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) || !device)
        return nullptr;
    if (FAILED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&s.endpoint)))
        s.endpoint = nullptr;
    device->Release();
    return s.endpoint;
}

} // namespace

bool available() { return endpoint() != nullptr; }

int level()
{
    IAudioEndpointVolume* e = endpoint();
    float                 v = 0;
    if (!e || FAILED(e->GetMasterVolumeLevelScalar(&v)))
        return -1;
    return (int)(v * 100.0f + 0.5f);
}

bool set_level(int percent)
{
    IAudioEndpointVolume* e = endpoint();
    return e && SUCCEEDED(e->SetMasterVolumeLevelScalar((float)percent / 100.0f, nullptr));
}

int muted()
{
    IAudioEndpointVolume* e = endpoint();
    BOOL                  m = FALSE;
    if (!e || FAILED(e->GetMute(&m)))
        return -1;
    return m ? 1 : 0;
}

bool set_muted(bool m)
{
    IAudioEndpointVolume* e = endpoint();
    return e && SUCCEEDED(e->SetMute(m ? TRUE : FALSE, nullptr));
}

} // namespace detail
} // namespace volume
} // namespace dil
