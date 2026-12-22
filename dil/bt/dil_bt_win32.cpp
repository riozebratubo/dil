// dil::bt on Windows: BLE central over WinRT -- scan with
// BluetoothLEAdvertisementWatcher, connect and talk GATT with BluetoothLEDevice.
// Classic RFCOMM stays unsupported (decision 19), as does classic discovery.
//
// The raw WinRT ABI, no C++/WinRT and no exceptions (Q7). WinRT calls its
// callbacks on thread-pool threads and its async operations complete on them, so
// each connection has a worker thread of its own that runs the operations one
// at a time, blocking on each (a small await() over an event), exactly the
// serialisation the Android backend gives; whatever a callback has to say goes
// back to the frame thread through dil::post(), and nothing DIL owns is touched
// anywhere else.

#include "dil/bt/dil_bt.h"
#include "dil/bt/dil_bt_filter.h"

#if defined(_WIN32)

#include <robuffer.h>
#include <roapi.h>
#include <windows.devices.bluetooth.advertisement.h>
#include <windows.devices.bluetooth.genericattributeprofile.h>
#include <windows.devices.bluetooth.h>
#include <windows.devices.enumeration.h>
#include <windows.devices.radios.h>
#include <windows.foundation.collections.h>
#include <windows.storage.streams.h>
#include <winstring.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_log.h"

#ifdef _MSC_VER
#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "ole32.lib")
#endif

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HString;
using Microsoft::WRL::Wrappers::HStringReference;

namespace WF   = ABI::Windows::Foundation;
namespace WFC  = ABI::Windows::Foundation::Collections;
namespace BT   = ABI::Windows::Devices::Bluetooth;
namespace ADV  = ABI::Windows::Devices::Bluetooth::Advertisement;
namespace GATT = ABI::Windows::Devices::Bluetooth::GenericAttributeProfile;
namespace STR  = ABI::Windows::Storage::Streams;
namespace RAD  = ABI::Windows::Devices::Radios;
namespace ENUM = ABI::Windows::Devices::Enumeration;

namespace dil {
namespace bt {

namespace {

const char kUnsupported[] = "unsupported";

//-----------------------------------------------------------------------------
// Small helpers
//-----------------------------------------------------------------------------

void init_mta()
{
    // The thread's apartment: multithreaded, unless the thread already chose.
    ::RoInitialize(RO_INIT_MULTITHREADED);
}

// Runs `fn` in the multithreaded apartment and returns what it returns. The
// frame thread is never made MTA here, nor blocked inside its own apartment:
// OLE drag and drop (dil_drop_win32.cpp) makes it single-threaded, and an
// await() on an STA thread that pumps nothing sat out every timeout -- power()
// said Unsupported and no scan ever started. A thread already in the MTA (a
// connection's worker) runs `fn` itself; any other gets a short-lived helper.
//
// The process MTA is held open once (CoIncrementMTAUsage), so what a helper
// made outlives it, and a thread that never chose an apartment -- the frame
// thread before the window exists -- works in it implicitly, still free to
// take OLE's STA later.
void keep_mta()
{
    static std::once_flag once;
    std::call_once(once, [] {
        CO_MTA_USAGE_COOKIE cookie{};
        ::CoIncrementMTAUsage(&cookie);
    });
}

template <class F>
auto in_mta(F fn) -> decltype(fn())
{
    keep_mta();
    APTTYPE          type{};
    APTTYPEQUALIFIER qual{};
    if (SUCCEEDED(::CoGetApartmentType(&type, &qual)) && type == APTTYPE_MTA)
        return fn();
    decltype(fn()) out{};
    std::thread    helper([&] {
        ::RoInitialize(RO_INIT_MULTITHREADED);
        out = fn();
        ::RoUninitialize();
    });
    helper.join();
    return out;
}

std::string narrow(HSTRING h)
{
    UINT32         len = 0;
    const wchar_t* w   = ::WindowsGetStringRawBuffer(h, &len);
    if (!w || !len)
        return std::string();
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, (int)len, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(n > 0 ? n : 0), '\0');
    if (n > 0)
        ::WideCharToMultiByte(CP_UTF8, 0, w, (int)len, &s[0], n, nullptr, nullptr);
    return s;
}

std::string guid_string(const GUID& g)
{
    char b[40];
    snprintf(b, sizeof b, "%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", (unsigned long)g.Data1, g.Data2, g.Data3,
             g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return b;
}

bool parse_guid(const std::string& full, GUID& g)
{
    unsigned long d1 = 0;
    unsigned      d2 = 0, d3 = 0, b[8] = {};
    if (sscanf(full.c_str(), "%8lx-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x", &d1, &d2, &d3, &b[0], &b[1], &b[2], &b[3], &b[4],
               &b[5], &b[6], &b[7]) != 11)
        return false;
    g.Data1 = d1;
    g.Data2 = (unsigned short)d2;
    g.Data3 = (unsigned short)d3;
    for (int i = 0; i < 8; ++i)
        g.Data4[i] = (unsigned char)b[i];
    return true;
}

std::string address_string(UINT64 a)
{
    char b[24];
    snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", (unsigned)((a >> 40) & 0xFF), (unsigned)((a >> 32) & 0xFF),
             (unsigned)((a >> 24) & 0xFF), (unsigned)((a >> 16) & 0xFF), (unsigned)((a >> 8) & 0xFF), (unsigned)(a & 0xFF));
    return b;
}

bool parse_address(const std::string& s, UINT64& a)
{
    unsigned v[6] = {};
    if (sscanf(s.c_str(), "%2x:%2x:%2x:%2x:%2x:%2x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6)
        return false;
    a = 0;
    for (int i = 0; i < 6; ++i)
        a = (a << 8) | (v[i] & 0xFF);
    return true;
}

// An IBuffer's bytes.
std::string buffer_bytes(STR::IBuffer* buf)
{
    if (!buf)
        return std::string();
    UINT32 len = 0;
    buf->get_Length(&len);
    if (!len)
        return std::string();
    ComPtr<Windows::Storage::Streams::IBufferByteAccess> access;
    if (FAILED(buf->QueryInterface(IID_PPV_ARGS(access.GetAddressOf()))))
        return std::string();
    BYTE* data = nullptr;
    if (FAILED(access->Buffer(&data)) || !data)
        return std::string();
    return std::string((const char*)data, len);
}

// An IBuffer holding `bytes`.
ComPtr<STR::IBuffer> make_buffer(const std::string& bytes)
{
    ComPtr<STR::IBufferFactory> factory;
    if (FAILED(::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Storage_Streams_Buffer).Get(),
                                        IID_PPV_ARGS(factory.GetAddressOf()))))
        return nullptr;
    ComPtr<STR::IBuffer> buf;
    if (FAILED(factory->Create((UINT32)(bytes.size() ? bytes.size() : 1), buf.GetAddressOf())))
        return nullptr;
    ComPtr<Windows::Storage::Streams::IBufferByteAccess> access;
    BYTE*                                                data = nullptr;
    if (SUCCEEDED(buf.As(&access)) && SUCCEEDED(access->Buffer(&data)) && data)
        memcpy(data, bytes.data(), bytes.size());
    buf->put_Length((UINT32)bytes.size());
    return buf;
}

// The event an await() blocks on. On the heap and reference-counted, because
// WinRT invokes the Completed handler exactly once whatever happens -- after a
// timeout here, Cancel() only hurries it -- and that may be after await() has
// returned. The handler holds its own reference, so neither side ever touches
// a closed (or reused) handle.
struct AwaitEvent
{
    HANDLE h;
    AwaitEvent() : h(::CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~AwaitEvent()
    {
        if (h)
            ::CloseHandle(h);
    }
};

// Blocks on an async operation. `T` is the operation's result type as the ABI
// writes it (a runtime class pointer); `Out` the interface GetResults() gives.
template <class T, class Out>
HRESULT await(WF::IAsyncOperation<T>* op, Out** out, DWORD timeout_ms)
{
    if (!op)
        return E_POINTER;
    auto done = std::make_shared<AwaitEvent>();
    if (!done->h)
        return E_OUTOFMEMORY;
    auto h = Callback<WF::IAsyncOperationCompletedHandler<T>>(
        [done](WF::IAsyncOperation<T>*, WF::AsyncStatus) -> HRESULT {
            ::SetEvent(done->h);
            return S_OK;
        });
    HRESULT hr = op->put_Completed(h.Get());
    if (FAILED(hr))
        return hr;
    if (::WaitForSingleObject(done->h, timeout_ms) != WAIT_OBJECT_0)
    {
        ComPtr<WF::IAsyncInfo> info;
        if (SUCCEEDED(op->QueryInterface(IID_PPV_ARGS(info.GetAddressOf()))))
            info->Cancel();
        return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    }
    return op->GetResults(out);
}

// The same for an operation whose result is a plain value (an enum), not an object.
template <class T>
HRESULT await_value(WF::IAsyncOperation<T>* op, T* out, DWORD timeout_ms)
{
    if (!op)
        return E_POINTER;
    auto done = std::make_shared<AwaitEvent>();
    if (!done->h)
        return E_OUTOFMEMORY;
    auto h = Callback<WF::IAsyncOperationCompletedHandler<T>>(
        [done](WF::IAsyncOperation<T>*, WF::AsyncStatus) -> HRESULT {
            ::SetEvent(done->h);
            return S_OK;
        });
    HRESULT hr = op->put_Completed(h.Get());
    if (FAILED(hr))
        return hr;
    if (::WaitForSingleObject(done->h, timeout_ms) != WAIT_OBJECT_0)
    {
        ComPtr<WF::IAsyncInfo> info;
        if (SUCCEEDED(op->QueryInterface(IID_PPV_ARGS(info.GetAddressOf()))))
            info->Cancel();
        return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    }
    return op->GetResults(out);
}

std::string status_text(GATT::GattCommunicationStatus s, const char* what)
{
    switch (s)
    {
    case GATT::GattCommunicationStatus_Unreachable:   return std::string(what) + ": device unreachable";
    case GATT::GattCommunicationStatus_ProtocolError: return std::string(what) + ": GATT protocol error";
    case GATT::GattCommunicationStatus_AccessDenied:  return std::string(what) + ": access denied";
    default: break;
    }
    return std::string(what) + ": failed";
}

//-----------------------------------------------------------------------------
// Power: the Bluetooth radio
//-----------------------------------------------------------------------------

// In the MTA only (see in_mta): the radio it returns is used right there.
ComPtr<RAD::IRadio> bluetooth_radio()
{
    ComPtr<RAD::IRadioStatics> radios;
    if (FAILED(::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Devices_Radios_Radio).Get(),
                                        IID_PPV_ARGS(radios.GetAddressOf()))))
        return nullptr;
    ComPtr<WF::IAsyncOperation<WFC::IVectorView<RAD::Radio*>*>> op;
    if (FAILED(radios->GetRadiosAsync(op.GetAddressOf())))
        return nullptr;
    ComPtr<WFC::IVectorView<RAD::Radio*>> list;
    if (FAILED(await(op.Get(), list.GetAddressOf(), 3000)))
        return nullptr;
    UINT32 n = 0;
    list->get_Size(&n);
    for (UINT32 i = 0; i < n; ++i)
    {
        ComPtr<RAD::IRadio> r;
        if (FAILED(list->GetAt(i, r.GetAddressOf())))
            continue;
        RAD::RadioKind kind{};
        if (SUCCEEDED(r->get_Kind(&kind)) && kind == RAD::RadioKind_Bluetooth)
            return r;
    }
    return nullptr;
}

std::function<void(Power)> g_power_cb;
Power                      g_power_seen = Power::Unsupported;
TimerHandle                g_power_timer;

// The radio the power watch polls, kept while it watches. Finding it is a
// WinRT enumeration on a helper thread, 5 to 11 ms the frame thread waited
// for at every tick; reading the state of one found is under 0.1 ms, and a
// Radio is agile, so the frame thread reads it itself. Found again when there
// was none (a dongle plugged in) or it no longer knows its state.
ComPtr<RAD::IRadio> g_watched_radio;

Power watched_power()
{
    if (!g_watched_radio)
    {
        g_watched_radio = in_mta([] { return bluetooth_radio(); });
        if (!g_watched_radio)
            return Power::Unsupported;
    }
    RAD::RadioState st{};
    if (FAILED(g_watched_radio->get_State(&st)) || st == RAD::RadioState_Unknown)
    {
        g_watched_radio.Reset();
        return Power::Unsupported;
    }
    return st == RAD::RadioState_On ? Power::On : Power::Off;
}

} // namespace

Power power()
{
    return in_mta([] {
        ComPtr<RAD::IRadio> r = bluetooth_radio();
        if (!r)
            return Power::Unsupported;
        RAD::RadioState st{};
        if (FAILED(r->get_State(&st)))
            return Power::Unsupported;
        return st == RAD::RadioState_On ? Power::On : Power::Off;
    });
}

namespace {
// "bluetooth is off" while the radio is -- the words dil_bt.h and the other backends use
// for a link the radio took down or a scan it refused -- else what the call said
// (2026-12-12: a link closed with "" and a scan with "the scan could not start").
std::string off_or(const std::string& why)
{
    return power() == Power::Off ? std::string("bluetooth is off") : why;
}
} // namespace

void on_power_changed(std::function<void(Power)> fn)
{
    g_power_cb = std::move(fn);
    g_power_timer.cancel();   // a handle going out of scope stops nothing: the old poll went on
    if (!g_power_cb)
    {
        g_watched_radio.Reset();
        return;
    }
    g_power_seen = watched_power();
    // There is no cheap event for the radio from a plain process; two seconds is
    // fast enough to follow a switch in Settings.
    g_power_timer = dil::every(2000, [] {
        const Power now = watched_power();
        if (now != g_power_seen)
        {
            g_power_seen = now;
            if (g_power_cb)
                g_power_cb(now);
        }
    });
}

bool request_power_on()
{
    return in_mta([] {
        ComPtr<RAD::IRadio> r = bluetooth_radio();
        if (!r)
            return false;
        ComPtr<WF::IAsyncOperation<RAD::RadioAccessStatus>> op;
        ComPtr<RAD::IRadioStatics>                            statics;
        if (SUCCEEDED(::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Devices_Radios_Radio).Get(),
                                               IID_PPV_ARGS(statics.GetAddressOf()))))
        {
            ComPtr<WF::IAsyncOperation<RAD::RadioAccessStatus>> access;
            if (SUCCEEDED(statics->RequestAccessAsync(access.GetAddressOf())))
            {
                RAD::RadioAccessStatus status{};
                if (FAILED(await_value(access.Get(), &status, 5000)) || status != RAD::RadioAccessStatus_Allowed)
                    return false;
            }
        }
        ComPtr<WF::IAsyncOperation<RAD::RadioAccessStatus>> set;
        if (FAILED(r->SetStateAsync(RAD::RadioState_On, set.GetAddressOf())))
            return false;
        return true;
    });
}

std::vector<std::string> access_permissions() { return {}; }
bool                     has_access() { return true; }

void request_access(std::function<void(bool)> done)
{
    if (done)
        dil::after(0, [done] { done(true); });
}

bool scan_needs_location_on() { return false; }

std::vector<Device> paired()
{
    return in_mta([] {
        std::vector<Device> out;
        ComPtr<ENUM::IDeviceInformationStatics> info;
        ComPtr<BT::IBluetoothLEDeviceStatics>   le;
        if (FAILED(::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Devices_Enumeration_DeviceInformation).Get(),
                                            IID_PPV_ARGS(info.GetAddressOf()))) ||
            FAILED(::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Devices_Bluetooth_BluetoothLEDevice).Get(),
                                            IID_PPV_ARGS(le.GetAddressOf()))))
            return out;
        ComPtr<BT::IBluetoothLEDeviceStatics2> le2;
        if (FAILED(le.As(&le2)))
            return out;
        HString selector;
        if (FAILED(le2->GetDeviceSelectorFromPairingState(TRUE, selector.GetAddressOf())))
            return out;
        ComPtr<WF::IAsyncOperation<ENUM::DeviceInformationCollection*>> op;
        if (FAILED(info->FindAllAsyncAqsFilter(selector.Get(), op.GetAddressOf())))
            return out;
        ComPtr<WFC::IVectorView<ENUM::DeviceInformation*>> list;
        if (FAILED(await(op.Get(), list.GetAddressOf(), 5000)))
            return out;
        UINT32 n = 0;
        list->get_Size(&n);
        for (UINT32 i = 0; i < n; ++i)
        {
            ComPtr<ENUM::IDeviceInformation> d;
            if (FAILED(list->GetAt(i, d.GetAddressOf())))
                continue;
            HString id, name;
            d->get_Id(id.GetAddressOf());
            d->get_Name(name.GetAddressOf());
            // "BluetoothLE#BluetoothLE<adapter>-aa:bb:cc:dd:ee:ff": the address is the tail.
            const std::string sid = narrow(id.Get());
            Device            dev;
            dev.address = sid.size() >= 17 ? sid.substr(sid.size() - 17) : sid;
            for (char& c : dev.address)
                if (c >= 'a' && c <= 'f')
                    c = (char)(c - 'a' + 'A');
            dev.name = narrow(name.Get());
            dev.kind = Kind::Le;
            out.push_back(dev);
        }
        return out;
    });
}

//-----------------------------------------------------------------------------
// Scanning
//-----------------------------------------------------------------------------

namespace {

struct ScanState
{
    std::function<void(const Advert&)>       on_found;
    std::function<void(const std::string&)> on_stopped;
    std::atomic<bool>                        live{ true };
    // stop() was called: set even when the scan had already failed to start
    // (live false), so that failure's posted on_stopped stays unsaid -- its
    // owner may be gone by the next frame (a Link destroyed with the screen).
    std::atomic<bool>                        cancelled{ false };
    ComPtr<ADV::IBluetoothLEAdvertisementWatcher> watcher;
    EventRegistrationToken                   received{}, stopped{};
    TimerHandle                              timer;
    AdvertFilter                             filter;   // asked on the watcher's threads
};

class WinScan : public Scan
{
public:
    explicit WinScan(std::shared_ptr<ScanState> s) : st_(std::move(s)) {}
    ~WinScan() override { stop(); }
    bool running() const override { return st_->live.load(); }
    void stop() override
    {
        st_->cancelled = true;
        if (!st_->live.exchange(false))
            return;
        st_->timer.cancel();
        if (st_->watcher)
        {
            st_->watcher->remove_Received(st_->received);
            st_->watcher->remove_Stopped(st_->stopped);
            st_->watcher->Stop();
        }
    }

private:
    std::shared_ptr<ScanState> st_;
};

} // namespace

std::shared_ptr<Scan> Scan::start(const ScanOptions& options, std::function<void(const Advert&)> on_found,
                                  std::function<void(const std::string&)> on_stopped)
{
    // The watcher is agile: it is made and driven from the caller's thread,
    // whatever apartment that is, and calls back on thread-pool threads.
    keep_mta();
    auto st        = std::make_shared<ScanState>();
    st->on_found   = std::move(on_found);
    st->on_stopped = std::move(on_stopped);
    st->filter.set_every(options.every_advert);
    auto scan      = std::make_shared<WinScan>(st);

    auto fail = [&](const std::string& why) {
        st->live = false;
        dil::after(0, [st, why] {
            // "No callback of it runs again" after stop() (dil_bt.h), this
            // one included.
            if (!st->cancelled && st->on_stopped)
                st->on_stopped(why);
        });
        return scan;
    };

    ComPtr<IInspectable> insp;
    if (FAILED(::RoActivateInstance(
            HStringReference(RuntimeClass_Windows_Devices_Bluetooth_Advertisement_BluetoothLEAdvertisementWatcher).Get(),
            insp.GetAddressOf())) ||
        FAILED(insp.As(&st->watcher)))
        return fail("bluetooth is not available");

    st->watcher->put_ScanningMode(options.mode == ScanOptions::Mode::LowPower ? ADV::BluetoothLEScanningMode_Passive
                                                                                : ADV::BluetoothLEScanningMode_Active);

    // Only devices advertising one of the services: the filter takes the UUIDs.
    if (!options.services.empty())
    {
        ComPtr<ADV::IBluetoothLEAdvertisementFilter> filter;
        ComPtr<ADV::IBluetoothLEAdvertisement>       adv;
        ComPtr<WFC::IVector<GUID>>                   uuids;
        if (SUCCEEDED(st->watcher->get_AdvertisementFilter(filter.GetAddressOf())) &&
            SUCCEEDED(filter->get_Advertisement(adv.GetAddressOf())) &&
            SUCCEEDED(adv->get_ServiceUuids(uuids.GetAddressOf())))
            for (const std::string& u : options.services)
            {
                GUID g{};
                if (parse_guid(uuid(u), g))
                    uuids->Append(g);
            }
    }

    std::weak_ptr<ScanState> weak = st;
    auto received = Callback<WF::ITypedEventHandler<ADV::BluetoothLEAdvertisementWatcher*,
                                                    ADV::BluetoothLEAdvertisementReceivedEventArgs*>>(
        [weak](ADV::IBluetoothLEAdvertisementWatcher*, ADV::IBluetoothLEAdvertisementReceivedEventArgs* args) -> HRESULT {
            Advert a;
            UINT64 addr = 0;
            INT16  rssi = 0;
            args->get_BluetoothAddress(&addr);
            args->get_RawSignalStrengthInDBm(&rssi);
            a.address = address_string(addr);
            a.rssi    = rssi;
            ADV::BluetoothLEAdvertisementType type{};
            if (SUCCEEDED(args->get_AdvertisementType(&type)))
                a.connectable = type == ADV::BluetoothLEAdvertisementType_ConnectableUndirected ||
                                type == ADV::BluetoothLEAdvertisementType_ConnectableDirected ||
                                type == ADV::BluetoothLEAdvertisementType_ScanResponse;
            ComPtr<ADV::IBluetoothLEAdvertisement> adv;
            if (SUCCEEDED(args->get_Advertisement(adv.GetAddressOf())))
            {
                HString name;
                if (SUCCEEDED(adv->get_LocalName(name.GetAddressOf())))
                    a.name = narrow(name.Get());
                ComPtr<WFC::IVector<GUID>> uuids;
                if (SUCCEEDED(adv->get_ServiceUuids(uuids.GetAddressOf())))
                {
                    UINT32 n = 0;
                    uuids->get_Size(&n);
                    for (UINT32 i = 0; i < n; ++i)
                    {
                        GUID g{};
                        if (SUCCEEDED(uuids->GetAt(i, &g)))
                            a.services.push_back(guid_string(g));
                    }
                }
                ComPtr<WFC::IVector<ADV::BluetoothLEManufacturerData*>> man;
                if (SUCCEEDED(adv->get_ManufacturerData(man.GetAddressOf())))
                {
                    UINT32 n = 0;
                    man->get_Size(&n);
                    if (n > 0)
                    {
                        ComPtr<ADV::IBluetoothLEManufacturerData> m;
                        if (SUCCEEDED(man->GetAt(0, m.GetAddressOf())))
                        {
                            UINT16 id = 0;
                            m->get_CompanyId(&id);
                            a.manufacturer_id = id;
                            ComPtr<STR::IBuffer> data;
                            if (SUCCEEDED(m->get_Data(data.GetAddressOf())))
                                a.manufacturer_data = buffer_bytes(data.Get());
                        }
                    }
                }
            }
            // Nothing new from this address: no frame for it.
            if (auto s = weak.lock())
                if (!s->filter.pass(a))
                    return S_OK;
            dil::post([weak, a] {
                if (auto s = weak.lock())
                    if (s->live.load() && s->on_found)
                        s->on_found(a);
            });
            return S_OK;
        });
    auto stopped = Callback<WF::ITypedEventHandler<ADV::BluetoothLEAdvertisementWatcher*,
                                                   ADV::BluetoothLEAdvertisementWatcherStoppedEventArgs*>>(
        [weak](ADV::IBluetoothLEAdvertisementWatcher*, ADV::IBluetoothLEAdvertisementWatcherStoppedEventArgs* args) -> HRESULT {
            BT::BluetoothError err = BT::BluetoothError_Success;
            if (args)
                args->get_Error(&err);
            ::dil::log_info("dil", "bluetooth scan stopped, error %d", (int)err);
            std::string why;
            switch (err)
            {
            case BT::BluetoothError_Success:           break;
            case BT::BluetoothError_RadioNotAvailable: why = "bluetooth is off"; break;
            case BT::BluetoothError_DisabledByUser:
            case BT::BluetoothError_DisabledByPolicy:  why = "bluetooth is disabled"; break;
            case BT::BluetoothError_NotSupported:      why = "bluetooth LE is not supported"; break;
            default:                                   why = "scan failed"; break;
            }
            dil::post([weak, why] {
                if (auto s = weak.lock())
                    if (s->live.exchange(false) && s->on_stopped)
                        s->on_stopped(why);
            });
            return S_OK;
        });
    st->watcher->add_Received(received.Get(), &st->received);
    st->watcher->add_Stopped(stopped.Get(), &st->stopped);

    const HRESULT started = st->watcher->Start();
    ::dil::log_info("dil", "bluetooth scan %s (0x%08lx)", SUCCEEDED(started) ? "started" : "did not start", (unsigned long)started);
    if (FAILED(started))
        return fail(off_or("the scan could not start"));

    if (options.duration_ms > 0)
    {
        std::weak_ptr<WinScan> wscan = scan;
        st->timer = dil::after(options.duration_ms, [weak, wscan] {
            auto s = weak.lock();
            if (!s || !s->live.load())
                return;
            if (auto sc = wscan.lock())
                sc->stop();
            if (s->on_stopped)
                s->on_stopped("");
        });
    }
    return scan;
}

std::shared_ptr<Discovery> Discovery::start(std::function<void(const Device&)>,
                                            std::function<void(const std::string&)> on_finished)
{
    // Classic inquiry is deferred: the same answer the preview gives.
    struct D : Discovery
    {
        bool live = true;
        bool running() const override { return live; }
        void stop() override { live = false; }
    };
    auto d = std::make_shared<D>();
    std::weak_ptr<D> w = d;
    dil::after(0, [w, on_finished] {
        auto p = w.lock();
        if (!p || !p->live)
            return;
        p->live = false;
        if (on_finished)
            on_finished(kUnsupported);
    });
    return d;
}

std::shared_ptr<Rfcomm> Rfcomm::connect(const std::string&, const RfcommOptions&, StreamEvents events)
{
    struct R : Rfcomm
    {
        State state() const override { return State::Closed; }
        bool  send(const std::string&) override { return false; }
        void  close() override { token.reset(); }
        std::shared_ptr<bool> token = std::make_shared<bool>(true);
    };
    auto r = std::make_shared<R>();
    std::weak_ptr<bool> alive = r->token;
    auto on_closed = events.on_closed;
    dil::after(0, [alive, on_closed] {
        if (alive.lock() && on_closed)
            on_closed(kUnsupported);
    });
    return r;
}

//-----------------------------------------------------------------------------
// GATT
//-----------------------------------------------------------------------------

namespace {

// Everything the worker thread and the callbacks share with the frame thread's
// object. Held by shared_ptr so a closed Gatt's late callbacks find it gone.
struct GattCore
{
    std::mutex                        mu;
    std::condition_variable           cv;
    std::deque<std::function<void()>> ops;
    bool                              stop = false;
    std::atomic<bool>                 live{ true };   // false once closed or the link is gone
    // close(): no callback of it runs again. Only `live` false -- the device
    // dropped the link, or it never came -- and every operation asked still
    // gets its one answer, "disconnected" (dil_bt.h), as the other backends
    // give it.
    std::atomic<bool>                 app_closed{ false };
    std::atomic<bool>                 connected{ false };   // services discovered, on_ready run

    // Frame thread: the Gatt object takes what the worker found.
    std::function<void(std::vector<Service>, int)> on_ready_adopt;

    GattOptions options;
    GattEvents  events;
    UINT64      address = 0;

    // Owned by the worker.
    ComPtr<BT::IBluetoothLEDevice>                                      device;
    ComPtr<GATT::IGattSession>                                          session;
    std::map<std::string, ComPtr<GATT::IGattCharacteristic>>            chars;   // "svc|chr"
    std::map<std::string, EventRegistrationToken>                       tokens;
    EventRegistrationToken                                              status_token{};
    int                                                                 mtu = 23;
};

std::string key_of(const std::string& svc, const std::string& chr) { return uuid(svc) + "|" + uuid(chr); }

class WinGatt : public Gatt
{
public:
    WinGatt(const std::string& address, const GattOptions& o, GattEvents ev) : address_(address)
    {
        core_          = std::make_shared<GattCore>();
        core_->options = o;
        core_->events  = std::move(ev);
        UINT64 a = 0;
        parse_address(address, a);
        core_->address = a;
    }

    ~WinGatt() override { close(); }

    // The connection attempt is the worker's first job; the frame thread learns
    // the outcome through on_ready / on_closed.
    void run()
    {
        auto core = core_;
        worker_ = std::thread([core] { work(core); });
    }

    // What the worker found, adopted on the frame thread before on_ready.
    void adopt(std::vector<Service> services, int mtu)
    {
        services_ = std::move(services);
        mtu_      = mtu;
        if (core_)
            core_->connected.store(true);
    }

    State state() const override
    {
        if (!core_ || !core_->live.load())
            return State::Closed;
        return core_->connected.load() ? State::Connected : State::Connecting;
    }
    const std::string&          address() const override { return address_; }
    const std::vector<Service>& services() const override { return services_; }
    int                         mtu() const override { return mtu_; }

    const Characteristic* find(const std::string& service, const std::string& characteristic) const override
    {
        const std::string s = uuid(service), c = uuid(characteristic);
        for (const Service& sv : services_)
            if (sv.uuid == s)
                for (const Characteristic& ch : sv.characteristics)
                    if (ch.uuid == c)
                        return &ch;
        return nullptr;
    }

    void read(const std::string& service, const std::string& characteristic, Done done) override
    {
        const std::string k = key_of(service, characteristic);
        enqueue([k, done](GattCore& c, std::function<void(Result)> reply) {
            Result r;
            auto   it = c.chars.find(k);
            if (it == c.chars.end())
            {
                r.error = "no such characteristic";
                return reply(r);
            }
            ComPtr<WF::IAsyncOperation<GATT::GattReadResult*>> op;
            if (FAILED(it->second->ReadValueWithCacheModeAsync(BT::BluetoothCacheMode_Uncached, op.GetAddressOf())))
            {
                r.error = "read failed";
                return reply(r);
            }
            ComPtr<GATT::IGattReadResult> res;
            if (FAILED(await(op.Get(), res.GetAddressOf(), (DWORD)c.options.op_timeout_ms)))
            {
                r.error = "timed out";
                return reply(r);
            }
            GATT::GattCommunicationStatus st{};
            res->get_Status(&st);
            if (st != GATT::GattCommunicationStatus_Success)
            {
                r.error = status_text(st, "read");
                return reply(r);
            }
            ComPtr<STR::IBuffer> buf;
            res->get_Value(buf.GetAddressOf());
            r.ok    = true;
            r.value = buffer_bytes(buf.Get());
            reply(r);
        }, done);
    }

    void write(const std::string& service, const std::string& characteristic, const std::string& value, WriteType type,
               Done done) override
    {
        const std::string k        = key_of(service, characteristic);
        const Characteristic* known = find(service, characteristic);
        const bool has_write        = known && known->has(kWrite);
        const bool no_response      = type == WriteType::NoResponse || (type == WriteType::Default && !has_write);
        enqueue([k, value, no_response](GattCore& c, std::function<void(Result)> reply) {
            Result r;
            auto   it = c.chars.find(k);
            if (it == c.chars.end())
            {
                r.error = "no such characteristic";
                return reply(r);
            }
            ComPtr<GATT::IGattCharacteristic3> ch3;
            if (FAILED(it->second.As(&ch3)))
            {
                r.error = "write is not supported by this Windows";
                return reply(r);
            }
            ComPtr<STR::IBuffer> buf = make_buffer(value);
            ComPtr<WF::IAsyncOperation<GATT::GattWriteResult*>> op;
            if (!buf || FAILED(ch3->WriteValueWithResultAndOptionAsync(
                            buf.Get(), no_response ? GATT::GattWriteOption_WriteWithoutResponse
                                                   : GATT::GattWriteOption_WriteWithResponse,
                            op.GetAddressOf())))
            {
                r.error = "write failed";
                return reply(r);
            }
            ComPtr<GATT::IGattWriteResult> res;
            if (FAILED(await(op.Get(), res.GetAddressOf(), (DWORD)c.options.op_timeout_ms)))
            {
                r.error = "timed out";
                return reply(r);
            }
            GATT::GattCommunicationStatus st{};
            res->get_Status(&st);
            if (st != GATT::GattCommunicationStatus_Success)
            {
                r.error = status_text(st, "write");
                return reply(r);
            }
            r.ok = true;
            reply(r);
        }, done);
    }

    void subscribe(const std::string& service, const std::string& characteristic, bool on, Done done) override
    {
        const std::string     k     = key_of(service, characteristic);
        const std::string     svc   = uuid(service), chr = uuid(characteristic);
        const Characteristic* known = find(service, characteristic);
        const bool            notify = known && known->has(kNotify);
        std::weak_ptr<GattCore> weak = core_;
        enqueue([k, svc, chr, on, notify, weak](GattCore& c, std::function<void(Result)> reply) {
            Result r;
            auto   it = c.chars.find(k);
            if (it == c.chars.end())
            {
                r.error = "no such characteristic";
                return reply(r);
            }
            if (on && !c.tokens.count(k))
            {
                EventRegistrationToken token{};
                auto handler = Callback<WF::ITypedEventHandler<GATT::GattCharacteristic*, GATT::GattValueChangedEventArgs*>>(
                    [weak, svc, chr](GATT::IGattCharacteristic*, GATT::IGattValueChangedEventArgs* args) -> HRESULT {
                        ComPtr<STR::IBuffer> buf;
                        args->get_CharacteristicValue(buf.GetAddressOf());
                        std::string bytes = buffer_bytes(buf.Get());
                        dil::post([weak, svc, chr, bytes] {
                            if (auto core = weak.lock())
                                if (core->live.load() && core->events.on_notify)
                                    core->events.on_notify(svc, chr, bytes);
                        });
                        return S_OK;
                    });
                if (SUCCEEDED(it->second->add_ValueChanged(handler.Get(), &token)))
                    c.tokens[k] = token;
            }
            ComPtr<GATT::IGattCharacteristic3> ch3;
            if (FAILED(it->second.As(&ch3)))
            {
                r.error = "subscribe is not supported by this Windows";
                return reply(r);
            }
            ComPtr<WF::IAsyncOperation<GATT::GattWriteResult*>> op;
            const GATT::GattClientCharacteristicConfigurationDescriptorValue v =
                !on ? GATT::GattClientCharacteristicConfigurationDescriptorValue_None
                    : notify ? GATT::GattClientCharacteristicConfigurationDescriptorValue_Notify
                             : GATT::GattClientCharacteristicConfigurationDescriptorValue_Indicate;
            if (FAILED(ch3->WriteClientCharacteristicConfigurationDescriptorWithResultAsync(v, op.GetAddressOf())))
            {
                r.error = "subscribe failed";
                return reply(r);
            }
            ComPtr<GATT::IGattWriteResult> res;
            if (FAILED(await(op.Get(), res.GetAddressOf(), (DWORD)c.options.op_timeout_ms)))
            {
                r.error = "timed out";
                return reply(r);
            }
            GATT::GattCommunicationStatus st{};
            res->get_Status(&st);
            if (st != GATT::GattCommunicationStatus_Success)
            {
                r.error = status_text(st, "subscribe");
                return reply(r);
            }
            if (!on)
            {
                auto t = c.tokens.find(k);
                if (t != c.tokens.end())
                {
                    it->second->remove_ValueChanged(t->second);
                    c.tokens.erase(t);
                }
            }
            r.ok = true;
            reply(r);
        }, done);
    }

    void request_mtu(int, Done done) override
    {
        // The MTU is negotiated by Windows; there is nothing to ask for. The
        // answer is what it settled on.
        const int m = mtu_;
        if (done)
            dil::after(0, [done, m] {
                Result r;
                r.ok     = true;
                r.number = m;
                done(r);
            });
    }

    void read_rssi(Done done) override
    {
        if (done)
            dil::after(0, [done] {
                Result r;
                r.error = "the signal strength of a connection is not available on Windows";
                done(r);
            });
    }

    void close() override
    {
        if (!core_)
            return;
        core_->app_closed.store(true);
        core_->live.store(false);
        {
            std::lock_guard<std::mutex> hold(core_->mu);
            core_->stop = true;
            // What is queued dies with the link: no `done` runs after close().
            core_->ops.clear();
        }
        core_->cv.notify_all();
        if (worker_.joinable())
        {
            // The worker may be inside an operation; it wakes at its timeout at worst.
            worker_.detach();
        }
        core_.reset();
    }

    std::shared_ptr<GattCore> core() { return core_; }

private:
    using OpFn = std::function<void(GattCore&, std::function<void(Result)>)>;

    void enqueue(OpFn fn, Done done)
    {
        if (!core_ || core_->app_closed.load())
            return;
        std::weak_ptr<GattCore> weak = core_;
        // The answer, on the frame thread, unless the app closed it meanwhile.
        // An answer that comes after the device dropped the link is still the
        // call's one answer.
        auto reply = [weak, done](Result r) {
            dil::post([weak, done, r] {
                if (auto c = weak.lock())
                    if (!c->app_closed.load() && done)
                        done(r);
            });
        };
        if (!core_->live.load())
        {
            Result r;
            r.error = "disconnected";
            reply(r);
            return;
        }
        auto job = [weak, fn, reply]() {
            auto core = weak.lock();
            if (!core || core->app_closed.load())
                return;
            if (!core->live.load())
            {
                Result r;
                r.error = "disconnected";
                return reply(r);
            }
            fn(*core, reply);
        };
        {
            std::lock_guard<std::mutex> hold(core_->mu);
            core_->ops.push_back(std::move(job));
        }
        core_->cv.notify_one();
    }

    static void work(std::shared_ptr<GattCore> core);

    std::string               address_;
    std::shared_ptr<GattCore> core_;
    std::thread               worker_;
    std::vector<Service>      services_;
    int                       mtu_ = 23;
};

// The worker: connect, discover, then run operations until closed.
void WinGatt::work(std::shared_ptr<GattCore> core)
{
    init_mta();
    std::weak_ptr<GattCore> weak = core;

    // The worker returns after this, so nothing runs what was asked before
    // on_ready: each of those is answered "disconnected" here, on the frame
    // thread, where enqueue() runs too -- nothing slips in between.
    auto give_up = [&](const std::string& why) {
        dil::post([weak, why] {
            if (auto c = weak.lock())
            {
                // Drained even when the link-drop handler ended it first (a
                // drop during discovery): this worker runs nothing more.
                const bool first = c->live.exchange(false);
                std::deque<std::function<void()>> left;
                {
                    std::lock_guard<std::mutex> hold(c->mu);
                    left.swap(c->ops);
                }
                for (auto& job : left)
                    job();   // live is false: each posts its "disconnected"
                if (first && c->events.on_closed)
                    c->events.on_closed(off_or(why));
            }
        });
    };

    ComPtr<BT::IBluetoothLEDeviceStatics> statics;
    if (FAILED(::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Devices_Bluetooth_BluetoothLEDevice).Get(),
                                        IID_PPV_ARGS(statics.GetAddressOf()))))
        return give_up("bluetooth is not available");

    const DWORD connect_ms = (DWORD)(core->options.connect_timeout_ms > 0 ? core->options.connect_timeout_ms : 20000);
    const int   attempts   = 1 + (core->options.retries > 0 ? core->options.retries : 0);
    HRESULT     hr         = E_FAIL;
    for (int attempt = 0; attempt < attempts && core->live.load(); ++attempt)
    {
        ComPtr<WF::IAsyncOperation<BT::BluetoothLEDevice*>> op;
        hr = statics->FromBluetoothAddressAsync(core->address, op.GetAddressOf());
        if (SUCCEEDED(hr))
            hr = await(op.Get(), core->device.GetAddressOf(), connect_ms);
        if (SUCCEEDED(hr) && core->device)
            break;
        core->device.Reset();
    }
    if (!core->device)
        return give_up("the device could not be reached");

    // The link dropping.
    {
        auto changed = Callback<WF::ITypedEventHandler<BT::BluetoothLEDevice*, IInspectable*>>(
            [weak](BT::IBluetoothLEDevice* dev, IInspectable*) -> HRESULT {
                BT::BluetoothConnectionStatus st{};
                if (dev && SUCCEEDED(dev->get_ConnectionStatus(&st)) && st == BT::BluetoothConnectionStatus_Disconnected)
                    dil::post([weak] {
                        if (auto c = weak.lock())
                            if (c->live.exchange(false) && c->events.on_closed)
                                c->events.on_closed(off_or(""));
                    });
                return S_OK;
            });
        core->device->add_ConnectionStatusChanged(changed.Get(), &core->status_token);
    }

    // Services, then each one's characteristics.
    ComPtr<BT::IBluetoothLEDevice3> dev3;
    if (FAILED(core->device.As(&dev3)))
        return give_up("this Windows cannot discover GATT services");
    ComPtr<WF::IAsyncOperation<GATT::GattDeviceServicesResult*>> sop;
    ComPtr<GATT::IGattDeviceServicesResult>                        sres;
    hr = dev3->GetGattServicesWithCacheModeAsync(BT::BluetoothCacheMode_Uncached, sop.GetAddressOf());
    if (SUCCEEDED(hr))
        hr = await(sop.Get(), sres.GetAddressOf(), connect_ms);
    GATT::GattCommunicationStatus sstatus{};
    if (FAILED(hr) || !sres || FAILED(sres->get_Status(&sstatus)) || sstatus != GATT::GattCommunicationStatus_Success)
        return give_up(FAILED(hr) ? "timed out discovering services" : status_text(sstatus, "discovery"));

    std::vector<Service> services;
    ComPtr<WFC::IVectorView<GATT::GattDeviceService*>> list;
    sres->get_Services(list.GetAddressOf());
    UINT32 ns = 0;
    if (list)
        list->get_Size(&ns);
    for (UINT32 i = 0; i < ns && core->live.load(); ++i)
    {
        ComPtr<GATT::IGattDeviceService> svc;
        if (FAILED(list->GetAt(i, svc.GetAddressOf())))
            continue;
        GUID sg{};
        svc->get_Uuid(&sg);
        Service out;
        out.uuid = guid_string(sg);

        ComPtr<GATT::IGattDeviceService3> svc3;
        if (FAILED(svc.As(&svc3)))
            continue;
        ComPtr<WF::IAsyncOperation<GATT::GattCharacteristicsResult*>> cop;
        ComPtr<GATT::IGattCharacteristicsResult>                        cres;
        if (FAILED(svc3->GetCharacteristicsWithCacheModeAsync(BT::BluetoothCacheMode_Uncached, cop.GetAddressOf())) ||
            FAILED(await(cop.Get(), cres.GetAddressOf(), connect_ms)))
            continue;
        ComPtr<WFC::IVectorView<GATT::GattCharacteristic*>> chars;
        cres->get_Characteristics(chars.GetAddressOf());
        UINT32 nc = 0;
        if (chars)
            chars->get_Size(&nc);
        for (UINT32 k = 0; k < nc; ++k)
        {
            ComPtr<GATT::IGattCharacteristic> ch;
            if (FAILED(chars->GetAt(k, ch.GetAddressOf())))
                continue;
            GUID cg{};
            ch->get_Uuid(&cg);
            GATT::GattCharacteristicProperties props{};
            ch->get_CharacteristicProperties(&props);
            Characteristic c;
            c.uuid       = guid_string(cg);
            c.properties = (int)props & 0xFF;
            out.characteristics.push_back(c);
            core->chars[out.uuid + "|" + c.uuid] = ch;
        }
        services.push_back(std::move(out));
    }

    // The MTU Windows settled on, and a session that keeps the link up.
    int mtu = 23;
    {
        ComPtr<BT::IBluetoothDeviceId> id;
        ComPtr<BT::IBluetoothDeviceIdStatics> ids;
        ComPtr<GATT::IGattSessionStatics> sess;
        HString dev_id;
        if (SUCCEEDED(core->device->get_DeviceId(dev_id.GetAddressOf())) &&
            SUCCEEDED(::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Devices_Bluetooth_BluetoothDeviceId).Get(),
                                               IID_PPV_ARGS(ids.GetAddressOf()))) &&
            SUCCEEDED(ids->FromId(dev_id.Get(), id.GetAddressOf())) &&
            SUCCEEDED(::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Devices_Bluetooth_GenericAttributeProfile_GattSession).Get(),
                                               IID_PPV_ARGS(sess.GetAddressOf()))))
        {
            ComPtr<WF::IAsyncOperation<GATT::GattSession*>> gop;
            if (SUCCEEDED(sess->FromDeviceIdAsync(id.Get(), gop.GetAddressOf())) &&
                SUCCEEDED(await(gop.Get(), core->session.GetAddressOf(), 5000)) && core->session)
            {
                UINT16 pdu = 0;
                core->session->put_MaintainConnection(TRUE);
                if (SUCCEEDED(core->session->get_MaxPduSize(&pdu)) && pdu >= 23)
                    mtu = pdu;
            }
        }
    }
    core->mtu = mtu;

    // Hand the result to the frame thread, where the Gatt object lives.
    dil::post([weak, services = std::move(services), mtu]() mutable {
        auto c = weak.lock();
        if (!c || !c->live.load())
            return;
        if (c->on_ready_adopt)
            c->on_ready_adopt(std::move(services), mtu);
        if (c->events.on_ready)
            c->events.on_ready();
    });

    // Operations, one at a time.
    for (;;)
    {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(core->mu);
            core->cv.wait(lock, [&] { return core->stop || !core->ops.empty(); });
            if (core->stop)
                break;
            job = std::move(core->ops.front());
            core->ops.pop_front();
        }
        job();
    }

    // Closing: let go of the notifications and the link.
    for (auto& kv : core->tokens)
    {
        auto it = core->chars.find(kv.first);
        if (it != core->chars.end())
            it->second->remove_ValueChanged(kv.second);
    }
    if (core->device)
        core->device->remove_ConnectionStatusChanged(core->status_token);
    core->chars.clear();
    core->session.Reset();
    core->device.Reset();
}

} // namespace

std::shared_ptr<Gatt> Gatt::connect(const std::string& address, const GattOptions& options, GattEvents events)
{
    auto g    = std::make_shared<WinGatt>(address, options, std::move(events));
    auto core = g->core();
    std::weak_ptr<WinGatt> weak = g;
    // The worker learns the Gatt through this, to hand it its services on the frame thread.
    core->on_ready_adopt = [weak](std::vector<Service> s, int mtu) {
        if (auto p = weak.lock())
            p->adopt(std::move(s), mtu);
    };
    g->run();
    return g;
}

} // namespace bt
} // namespace dil

#endif // _WIN32
