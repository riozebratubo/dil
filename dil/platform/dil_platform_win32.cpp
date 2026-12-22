#include "dil/platform/dil_platform_win32.h"

#if defined(_WIN32)

#include <roapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <windows.applicationmodel.datatransfer.h>
#include <windows.foundation.collections.h>
#include <windows.storage.h>
#include <winstring.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <algorithm>
#include <atomic>
#include <cwchar>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "dil/platform/dil_platform.h"
#if DIL_INBOUND
#include "dil/platform/dil_inbound.h"
#endif
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_pick.h"
#include "dil/runtime/dil_screen.h"

#ifdef _MSC_VER
#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "mf.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#endif

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::WinRtClassicComMix;
using Microsoft::WRL::Wrappers::HStringReference;

namespace ABI_DT = ABI::Windows::ApplicationModel::DataTransfer;
namespace ABI_ST = ABI::Windows::Storage;
namespace ABI_FN = ABI::Windows::Foundation;

namespace dil {
namespace platform {
namespace win32 {

namespace {

void log_hr(const char* what, HRESULT hr)
{
    ::dil::log_warning("dil", "%s failed (0x%08lx)", what, (unsigned long)hr);
}

std::wstring widen(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const wchar_t* w)
{
    if (!w)
        return std::string();
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1)
        return std::string();
    std::string s((size_t)(n - 1), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}

//-----------------------------------------------------------------------------
// The share UI: DataTransferManager for a window, over the raw WinRT ABI
//-----------------------------------------------------------------------------
//
// No C++/WinRT and no exceptions: activation factories, HSTRINGs
// and WRL callbacks. The flow is the documented one for a desktop window --
// IDataTransferManagerInterop::GetForWindow, a DataRequested handler, and
// ShowShareUIForWindow -- with text as text and each file as a StorageFile,
// which takes an async lookup by path, so the handler holds a deferral until
// it has them all.

HWND g_hwnd = nullptr;

struct PendingShare
{
    std::wstring              text;
    std::vector<std::wstring> paths;
    std::wstring              title;
};
PendingShare g_share;

ComPtr<ABI_DT::IDataTransferManager> g_dtm;
EventRegistrationToken               g_dtm_token{};

using StorageItems = std::vector<ComPtr<ABI_ST::IStorageItem>>;

// An IIterable<IStorageItem*> over a list: SetStorageItems wants an iterable,
// and the SDK offers no way to make one but to write one.
class ItemIterator : public RuntimeClass<RuntimeClassFlags<WinRtClassicComMix>,
                                         ABI_FN::Collections::IIterator<ABI_ST::IStorageItem*>>
{
    InspectableClass(L"Dil.ItemIterator", BaseTrust)

public:
    explicit ItemIterator(std::shared_ptr<const StorageItems> items) : items_(std::move(items)) {}

    IFACEMETHODIMP get_Current(ABI_ST::IStorageItem** value) override
    {
        if (at_ >= items_->size())
            return E_BOUNDS;
        (*items_)[at_].CopyTo(value);
        return S_OK;
    }
    IFACEMETHODIMP get_HasCurrent(boolean* value) override
    {
        *value = at_ < items_->size();
        return S_OK;
    }
    IFACEMETHODIMP MoveNext(boolean* value) override
    {
        if (at_ < items_->size())
            ++at_;
        *value = at_ < items_->size();
        return S_OK;
    }
    IFACEMETHODIMP GetMany(unsigned capacity, ABI_ST::IStorageItem** items, unsigned* actual) override
    {
        unsigned n = 0;
        while (n < capacity && at_ < items_->size())
            (*items_)[at_++].CopyTo(&items[n++]);
        *actual = n;
        return S_OK;
    }

private:
    std::shared_ptr<const StorageItems> items_;
    size_t                              at_ = 0;
};

class ItemIterable : public RuntimeClass<RuntimeClassFlags<WinRtClassicComMix>,
                                         ABI_FN::Collections::IIterable<ABI_ST::IStorageItem*>>
{
    InspectableClass(L"Dil.ItemIterable", BaseTrust)

public:
    explicit ItemIterable(std::shared_ptr<const StorageItems> items) : items_(std::move(items)) {}

    IFACEMETHODIMP First(ABI_FN::Collections::IIterator<ABI_ST::IStorageItem*>** iterator) override
    {
        ComPtr<ItemIterator> it = Microsoft::WRL::Make<ItemIterator>(items_);
        return it.CopyTo(iterator);
    }

private:
    std::shared_ptr<const StorageItems> items_;
};

// The files being looked up for one request: each lookup fills its slot, and
// the last to finish hands them all over and completes the deferral.
struct FileLookups
{
    std::mutex                           lock;
    StorageItems                         slots;
    size_t                               left = 0;
    ComPtr<ABI_DT::IDataPackage>         data;
    ComPtr<ABI_DT::IDataRequestDeferral> deferral;

    void one_done()
    {
        std::lock_guard<std::mutex> hold(lock);
        if (--left > 0)
            return;
        auto items = std::make_shared<StorageItems>();
        for (auto& s : slots)
            if (s)
                items->push_back(s);
        if (!items->empty())
        {
            ComPtr<ItemIterable> iterable = Microsoft::WRL::Make<ItemIterable>(items);
            data->SetStorageItems(iterable.Get(), TRUE);
        }
        if (deferral)
            deferral->Complete();
    }
};

HRESULT on_data_requested(ABI_DT::IDataTransferManager*, ABI_DT::IDataRequestedEventArgs* args)
{
    ComPtr<ABI_DT::IDataRequest> request;
    HRESULT hr = args->get_Request(request.GetAddressOf());
    if (FAILED(hr))
        return hr;
    ComPtr<ABI_DT::IDataPackage> data;
    hr = request->get_Data(data.GetAddressOf());
    if (FAILED(hr))
        return hr;

    ComPtr<ABI_DT::IDataPackagePropertySet> props;
    if (SUCCEEDED(data->get_Properties(props.GetAddressOf())))
        props->put_Title(HStringReference(g_share.title.c_str()).Get());

    if (!g_share.text.empty())
        data->SetText(HStringReference(g_share.text.c_str()).Get());
    if (g_share.paths.empty())
        return S_OK;

    // The files, by path, asynchronously: the request waits on a deferral.
    auto lookups  = std::make_shared<FileLookups>();
    lookups->data = data;
    lookups->slots.resize(g_share.paths.size());
    lookups->left = g_share.paths.size();
    request->GetDeferral(lookups->deferral.GetAddressOf());

    ComPtr<ABI_ST::IStorageFileStatics> files;
    hr = ::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_Storage_StorageFile).Get(),
                                  IID_PPV_ARGS(files.GetAddressOf()));
    for (size_t i = 0; i < g_share.paths.size(); ++i)
    {
        ComPtr<ABI_FN::IAsyncOperation<ABI_ST::StorageFile*>> op;
        HRESULT                                               got = hr;
        if (SUCCEEDED(got))
            got = files->GetFileFromPathAsync(HStringReference(g_share.paths[i].c_str()).Get(), op.GetAddressOf());
        if (FAILED(got))
        {
            log_hr("the share UI could not open a file", got);
            lookups->one_done();
            continue;
        }
        auto done = Callback<ABI_FN::IAsyncOperationCompletedHandler<ABI_ST::StorageFile*>>(
            [lookups, i](ABI_FN::IAsyncOperation<ABI_ST::StorageFile*>* async, ABI_FN::AsyncStatus status) -> HRESULT {
                ComPtr<ABI_ST::IStorageFile> file;
                if (status == ABI_FN::AsyncStatus::Completed && SUCCEEDED(async->GetResults(file.GetAddressOf())))
                {
                    ComPtr<ABI_ST::IStorageItem> item;
                    if (SUCCEEDED(file.As(&item)))
                    {
                        std::lock_guard<std::mutex> hold(lookups->lock);
                        lookups->slots[i] = item;
                    }
                }
                lookups->one_done();
                return S_OK;
            });
        op->put_Completed(done.Get());
    }
    return S_OK;
}

bool share_items_hook(const std::string& text, const std::vector<std::string>& absolute_paths, const std::string&,
                      const std::string& title)
{
    if (!g_hwnd || (text.empty() && absolute_paths.empty()))
        return false;
    // The apartment WinRT wants; already there is fine, another kind is not ours to change.
    const HRESULT init = ::RoInitialize(RO_INIT_SINGLETHREADED);
    (void)init;

    g_share.text = widen(text);
    g_share.paths.clear();
    for (const std::string& p : absolute_paths)
        g_share.paths.push_back(widen(p));
    g_share.title = widen(title.empty() ? std::string("Share") : title);

    if (!g_dtm)
    {
        ComPtr<IDataTransferManagerInterop> interop;
        HRESULT hr = ::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_ApplicationModel_DataTransfer_DataTransferManager).Get(),
                                              IID_PPV_ARGS(interop.GetAddressOf()));
        if (SUCCEEDED(hr))
            hr = interop->GetForWindow(g_hwnd, IID_PPV_ARGS(g_dtm.GetAddressOf()));
        if (FAILED(hr))
        {
            log_hr("DataTransferManager for the window", hr);
            return false;
        }
        auto handler = Callback<ABI_FN::ITypedEventHandler<ABI_DT::DataTransferManager*, ABI_DT::DataRequestedEventArgs*>>(
            &on_data_requested);
        hr = g_dtm->add_DataRequested(handler.Get(), &g_dtm_token);
        if (FAILED(hr))
        {
            log_hr("DataRequested", hr);
            g_dtm.Reset();
            return false;
        }
    }

    ComPtr<IDataTransferManagerInterop> interop;
    HRESULT hr = ::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_ApplicationModel_DataTransfer_DataTransferManager).Get(),
                                          IID_PPV_ARGS(interop.GetAddressOf()));
    if (SUCCEEDED(hr))
        hr = interop->ShowShareUIForWindow(g_hwnd);
    if (FAILED(hr))
    {
        log_hr("ShowShareUIForWindow", hr);
        return false;
    }
    return true;
}

bool share_hook(const std::string& absolute_path, const std::string& mime, const std::string& title)
{
    return share_items_hook(std::string(), { absolute_path }, mime, title);
}

//-----------------------------------------------------------------------------
// The Known Folders
//-----------------------------------------------------------------------------

std::vector<std::string> known_folder(int kind)
{
    // StandardLocation numbers, as dil_screen.cpp lists them.
    const KNOWNFOLDERID* id = nullptr;
    switch (kind)
    {
    case 0:  id = &FOLDERID_Desktop;   break;
    case 1:  id = &FOLDERID_Documents; break;
    case 4:  id = &FOLDERID_Music;     break;
    case 5:  id = &FOLDERID_Videos;    break;
    case 6:  id = &FOLDERID_Pictures;  break;
    case 8:  id = &FOLDERID_Profile;   break;
    case 14: id = &FOLDERID_Downloads; break;
    default: return {};
    }
    PWSTR path = nullptr;
    std::vector<std::string> out;
    if (SUCCEEDED(::SHGetKnownFolderPath(*id, KF_FLAG_DEFAULT, nullptr, &path)))
        out.push_back(narrow(path));
    if (path)
        ::CoTaskMemFree(path);
    return out;
}

//-----------------------------------------------------------------------------
// A camera: one frame, through Media Foundation
//-----------------------------------------------------------------------------
//
// CameraCaptureUI does not run in a plain desktop process (it needs a packaged
// app's window), so the picture is taken the way a program without a viewfinder
// takes one: the first camera, a second of frames for its exposure to settle,
// then the next frame, written as a JPEG. A screen that wants a viewfinder draws
// its own; this is "take a picture".

bool capture_frame(std::vector<uint8_t>& rgba, int& w, int& h, std::string& error)
{
    const HRESULT co = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool own_co = SUCCEEDED(co);
    HRESULT hr = ::MFStartup(MF_VERSION, MFSTARTUP_LITE);
    if (FAILED(hr))
    {
        error = "Media Foundation would not start";
        if (own_co)
            ::CoUninitialize();
        return false;
    }

    bool ok = false;
    ComPtr<IMFAttributes> attrs;
    IMFActivate**         devices = nullptr;
    UINT32                count   = 0;
    if (SUCCEEDED(::MFCreateAttributes(attrs.GetAddressOf(), 1)) &&
        SUCCEEDED(attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID)) &&
        SUCCEEDED(::MFEnumDeviceSources(attrs.Get(), &devices, &count)) && count > 0)
    {
        // The first camera that is not an infrared one (Windows Hello's sensor is
        // listed beside the webcam and gives a dark picture).
        UINT32 pick = 0;
        for (UINT32 i = 0; i < count; ++i)
        {
            WCHAR* name = nullptr;
            UINT32 len  = 0;
            bool   ir   = false;
            if (SUCCEEDED(devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &len)) && name)
            {
                const std::wstring n = name;
                ir = n.find(L"IR ") != std::wstring::npos || n.find(L"Infrared") != std::wstring::npos ||
                     n.find(L" IR") != std::wstring::npos;
                ::dil::log_info("dil", "camera %u: %s%s", (unsigned)i, narrow(name).c_str(), ir ? " (infrared, skipped)" : "");
                ::CoTaskMemFree(name);
            }
            if (!ir)
            {
                pick = i;
                break;
            }
        }
        ComPtr<IMFMediaSource> source;
        hr = devices[pick]->ActivateObject(IID_PPV_ARGS(source.GetAddressOf()));
        ComPtr<IMFSourceReader> reader;
        if (SUCCEEDED(hr))
        {
            ComPtr<IMFAttributes> ra;
            ::MFCreateAttributes(ra.GetAddressOf(), 1);
            ra->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);   // any format -> RGB32
            hr = ::MFCreateSourceReaderFromMediaSource(source.Get(), ra.Get(), reader.GetAddressOf());
        }
        if (SUCCEEDED(hr))
        {
            ComPtr<IMFMediaType> type;
            ::MFCreateMediaType(type.GetAddressOf());
            type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            hr = reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type.Get());
        }
        if (SUCCEEDED(hr))
        {
            ComPtr<IMFMediaType> now;
            UINT32 fw = 0, fh = 0;
            if (SUCCEEDED(reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, now.GetAddressOf())))
                ::MFGetAttributeSize(now.Get(), MF_MT_FRAME_SIZE, &fw, &fh);
            LONG stride = 0;
            {
                UINT32 s = 0;
                if (now && SUCCEEDED(now->GetUINT32(MF_MT_DEFAULT_STRIDE, &s)))
                    stride = (LONG)s;
                else
                    stride = (LONG)fw * 4;
            }
            // A second of frames, or twenty, for the exposure to settle; the last is the picture.
            const ULONGLONG t0 = ::GetTickCount64();
            ComPtr<IMFSample> last;
            for (int n = 0; n < 60 && ::GetTickCount64() - t0 < 4000; ++n)
            {
                DWORD flags = 0;
                ComPtr<IMFSample> sample;
                hr = reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, nullptr,
                                        sample.GetAddressOf());
                if (FAILED(hr) || (flags & MF_SOURCE_READERF_ERROR))
                    break;
                if (sample)
                    last = sample;
                if (last && ::GetTickCount64() - t0 > 900)
                    break;
            }
            if (last && fw && fh)
            {
                ComPtr<IMFMediaBuffer> buf;
                if (SUCCEEDED(last->ConvertToContiguousBuffer(buf.GetAddressOf())))
                {
                    BYTE* data = nullptr;
                    DWORD len  = 0;
                    // What the buffer holds, against what the copy below reads: a
                    // stride narrower than a row of pixels, or a buffer shorter
                    // than its rows, was read past its end (review 2026-11-05f).
                    const long long row_ = stride < 0 ? -(long long)stride : (long long)stride;
                    const bool locked = SUCCEEDED(buf->Lock(&data, nullptr, &len)) && data;
                    const bool fits   = locked && row_ >= (long long)fw * 4 &&
                                      (unsigned long long)row_ * fh <= (unsigned long long)len;
                    if (locked && !fits)
                    {
                        buf->Unlock();
                        error = "the camera's picture is smaller than its format says";
                    }
                    else if (fits)
                    {
                        w = (int)fw;
                        h = (int)fh;
                        rgba.resize((size_t)w * (size_t)h * 4);
                        // RGB32 is BGRX; a positive stride is top-down, a negative bottom-up.
                        const bool up = stride < 0;
                        const LONG row = up ? -stride : stride;
                        for (int y = 0; y < h; ++y)
                        {
                            const BYTE* src = up ? data + (size_t)(h - 1 - y) * (size_t)row : data + (size_t)y * (size_t)row;
                            uint8_t*    dst = &rgba[(size_t)y * (size_t)w * 4];
                            for (int x = 0; x < w; ++x)
                            {
                                dst[x * 4 + 0] = src[x * 4 + 2];
                                dst[x * 4 + 1] = src[x * 4 + 1];
                                dst[x * 4 + 2] = src[x * 4 + 0];
                                dst[x * 4 + 3] = 255;
                            }
                        }
                        buf->Unlock();
                        ok = true;
                    }
                }
            }
            if (!ok && error.empty())
                error = "the camera gave no picture";
        }
        else
            error = "the camera could not be opened (is it in use, or blocked in Settings > Privacy > Camera?)";
        if (source)
            source->Shutdown();
    }
    else
        error = "there is no camera";

    if (devices)
    {
        for (UINT32 i = 0; i < count; ++i)
            devices[i]->Release();
        ::CoTaskMemFree(devices);
    }
    ::MFShutdown();
    if (own_co)
        ::CoUninitialize();
    return ok;
}

std::atomic<bool> g_capturing{ false };

bool photo_hook(const std::string& path_under_files_dir, PickDone done)
{
    if (path_under_files_dir.empty() || path_under_files_dir.find("..") != std::string::npos ||
        g_capturing.exchange(true))
        return false;
    std::string full = files_dir() + "\\" + path_under_files_dir;
    for (char& c : full)
        if (c == '/')
            c = '\\';
    // Worker thread: the camera takes a second, and a frame does not wait for it.
    std::thread([full, done]() {
        std::vector<uint8_t> rgba;
        int                  w = 0, h = 0;
        std::string          error;
        bool                 ok = capture_frame(rgba, w, h, error);
        if (ok)
        {
            // The folder, then the JPEG.
            const size_t cut = full.find_last_of('\\');
            if (cut != std::string::npos)
                ::SHCreateDirectoryExW(nullptr, widen(full.substr(0, cut)).c_str(), nullptr);
            ok = ::dil::write_image_file(full, rgba.data(), w, h, 90);
            if (!ok)
                error = "the picture could not be written";
        }
        dil::post([done, ok, full, error]() {
            PickResult r;
            r.ok    = ok;
            r.path  = ok ? full : std::string();
            r.name  = ok ? full.substr(full.find_last_of('\\') + 1) : std::string();
            r.error = ok ? std::string() : error;
            g_capturing.store(false);
            done(r);
        });
    }).detach();
    return true;
}

} // namespace

void install(HWND hwnd)
{
    g_hwnd = hwnd;
    // The share UI and the camera are opt-in (dil_app(... SHARE / CAMERA),
    // dil/cmake/dil_windows_optin.cmake): unnamed here, the linker leaves them
    // and what they pull in (WinRT, Media Foundation) out of the app.
#if DIL_SHARE
    dil::platform::set_share_hook(&share_hook);
    dil::platform::set_share_items_hook(&share_items_hook);
#endif
    dil::platform::set_standard_locations_hook(&known_folder);
#if DIL_CAMERA
    dil::platform::set_photo_hook(&photo_hook);
#endif
}

//-----------------------------------------------------------------------------
// Single instance
//-----------------------------------------------------------------------------

bool Instance::acquire(const wchar_t* window_class, const std::string& app_id, const std::string& file)
{
    const std::wstring name = L"Local\\dilapp-" + widen(app_id);
    // Held for the life of the process; the first to make it is the instance.
    ::CreateMutexW(nullptr, FALSE, name.c_str());
    if (::GetLastError() != ERROR_ALREADY_EXISTS)
        return true;

    // A second launch: find the first one's window (it may still be starting),
    // hand it the file, and bring it forward.
    HWND first = nullptr;
    for (int i = 0; i < 50 && !first; ++i)
    {
        first = ::FindWindowW(window_class, nullptr);
        if (!first)
            ::Sleep(100);
    }
    if (!first)
        return true;   // the mutex outlived a crash: run

    if (!file.empty())
    {
        COPYDATASTRUCT cds{};
        cds.dwData = 0x44494C46;   // 'DILF'
        cds.cbData = (DWORD)file.size() + 1;
        cds.lpData = (PVOID)file.c_str();
        ::SendMessageW(first, WM_COPYDATA, (WPARAM)nullptr, (LPARAM)&cds);
    }
    if (!::IsWindowVisible(first))
        ::ShowWindow(first, SW_SHOW);   // an alarm's launch with no window (dil::alarm): now the app
    if (::IsIconic(first))
        ::ShowWindow(first, SW_RESTORE);
    // The system allows a foreground change to the process that was just launched by the user.
    ::AllowSetForegroundWindow(ASFW_ANY);
    ::SetForegroundWindow(first);
    return false;
}

bool on_copydata(LPARAM lp)
{
    const COPYDATASTRUCT* cds = (const COPYDATASTRUCT*)lp;
    if (!cds || cds->dwData != 0x44494C46 || !cds->lpData || cds->cbData == 0)
        return false;
    const std::string path((const char*)cds->lpData, (size_t)cds->cbData - 1);
#if DIL_INBOUND
    if (dil::platform::is_link(path))
    {
        dil::platform::deliver_link(path, false);
        return true;
    }
#endif
    if (!path.empty())
        dil::platform::deliver_open_file(path);
    return true;
}

#if DIL_INBOUND
bool forward_link(const wchar_t* window_class, const std::string& url)
{
    HWND const first = ::FindWindowW(window_class, nullptr);
    if (!first)
        return false;
    COPYDATASTRUCT cds{};
    cds.dwData = 0x44494C46;   // 'DILF': on_copydata() tells a link from a file
    cds.cbData = (DWORD)url.size() + 1;
    cds.lpData = (PVOID)url.c_str();
    ::SendMessageW(first, WM_COPYDATA, (WPARAM)nullptr, (LPARAM)&cds);
    if (!::IsWindowVisible(first))
        ::ShowWindow(first, SW_SHOW);
    if (::IsIconic(first))
        ::ShowWindow(first, SW_RESTORE);
    ::AllowSetForegroundWindow(ASFW_ANY);
    ::SetForegroundWindow(first);
    return true;
}
#endif

//-----------------------------------------------------------------------------
// File associations
//-----------------------------------------------------------------------------

namespace {

bool set_value(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& value)
{
    HKEY k = nullptr;
    if (::RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    const LSTATUS r = ::RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)value.c_str(),
                                       (DWORD)((value.size() + 1) * sizeof(wchar_t)));
    ::RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

bool has_default(HKEY root, const std::wstring& key)
{
    wchar_t buf[260] = {};
    DWORD   size     = sizeof buf;
    return ::RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS &&
           buf[0] != 0;
}

const wchar_t* const kClasses = L"Software\\Classes\\";

} // namespace

void register_associations(const std::string& app_id, const std::string& app_name, const Association* list, int count,
                           const std::wstring& exe_path)
{
    const std::wstring id   = widen(app_id);
    const std::wstring name = widen(app_name);
    for (int i = 0; i < count; ++i)
    {
        const std::wstring ext    = widen(list[i].extension);
        const std::wstring progid = id + L"." + ext.substr(1);
        const std::wstring prog   = std::wstring(kClasses) + progid;

        set_value(HKEY_CURRENT_USER, prog, nullptr, widen(list[i].name));
        set_value(HKEY_CURRENT_USER, prog + L"\\DefaultIcon", nullptr, L"\"" + exe_path + L"\",0");
        set_value(HKEY_CURRENT_USER, prog + L"\\shell\\open", nullptr, L"Open with " + name);
        set_value(HKEY_CURRENT_USER, prog + L"\\shell\\open\\command", nullptr, L"\"" + exe_path + L"\" \"%1\"");

        // Listed under "Open with" for the type; the default only if the type has none.
        const std::wstring extkey = std::wstring(kClasses) + ext;
        HKEY k = nullptr;
        if (::RegCreateKeyExW(HKEY_CURRENT_USER, (extkey + L"\\OpenWithProgids").c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                              &k, nullptr) == ERROR_SUCCESS)
        {
            ::RegSetValueExW(k, progid.c_str(), 0, REG_NONE, nullptr, 0);
            ::RegCloseKey(k);
        }
        // HKEY_CLASSES_ROOT is the merged view: a default the person set in
        // their own hive and one an installer set machine-wide alike.
        if (!has_default(HKEY_CLASSES_ROOT, ext))
            set_value(HKEY_CURRENT_USER, extkey, nullptr, progid);
        if (list[i].mime && *list[i].mime)
            set_value(HKEY_CURRENT_USER, extkey, L"Content Type", widen(list[i].mime));
    }
    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

#if DIL_INBOUND
// A scheme is a key of its own under Classes, "URL Protocol" marking it one;
// "DilApp" says whose it is, so unregistering leaves another app's alone.
void register_schemes(const std::string& app_id, const std::string& app_name, const std::wstring& exe_path)
{
    const std::wstring id   = widen(app_id);
    const std::wstring name = widen(app_name);
    for (const std::string& s : dil::platform::link_schemes())
    {
        const std::wstring key = std::wstring(kClasses) + widen(s);
        set_value(HKEY_CURRENT_USER, key, nullptr, L"URL:" + name);
        set_value(HKEY_CURRENT_USER, key, L"URL Protocol", L"");
        set_value(HKEY_CURRENT_USER, key, L"DilApp", id);
        set_value(HKEY_CURRENT_USER, key + L"\\DefaultIcon", nullptr, L"\"" + exe_path + L"\",0");
        set_value(HKEY_CURRENT_USER, key + L"\\shell\\open\\command", nullptr, L"\"" + exe_path + L"\" \"%1\"");
    }
}

void unregister_schemes(const std::string& app_id)
{
    const std::wstring id = widen(app_id);
    for (const std::string& s : dil::platform::link_schemes())
    {
        const std::wstring key = std::wstring(kClasses) + widen(s);
        wchar_t buf[260] = {};
        DWORD   size     = sizeof buf;
        if (::RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"DilApp", RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS &&
            id == buf)
            ::RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
    }
}
#endif

void unregister_associations(const std::string& app_id, const Association* list, int count)
{
    const std::wstring id = widen(app_id);
    for (int i = 0; i < count; ++i)
    {
        const std::wstring ext    = widen(list[i].extension);
        const std::wstring progid = id + L"." + ext.substr(1);
        ::RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(kClasses) + progid).c_str());
        HKEY k = nullptr;
        if (::RegOpenKeyExW(HKEY_CURRENT_USER, (std::wstring(kClasses) + ext + L"\\OpenWithProgids").c_str(), 0,
                            KEY_WRITE, &k) == ERROR_SUCCESS)
        {
            ::RegDeleteValueW(k, progid.c_str());
            ::RegCloseKey(k);
        }
        // Our default, if that is what it is.
        wchar_t buf[260] = {};
        DWORD   size     = sizeof buf;
        const std::wstring extkey = std::wstring(kClasses) + ext;
        if (::RegGetValueW(HKEY_CURRENT_USER, extkey.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS &&
            progid == buf)
            ::RegDeleteKeyValueW(HKEY_CURRENT_USER, extkey.c_str(), nullptr);
    }
    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

} // namespace win32

//-----------------------------------------------------------------------------
// The screen under the pointer, and a word before there is a window
//-----------------------------------------------------------------------------

namespace {

BOOL CALLBACK find_app_window(HWND h, LPARAM lp)
{
    DWORD pid = 0;
    ::GetWindowThreadProcessId(h, &pid);
    if (pid != ::GetCurrentProcessId() || ::GetWindow(h, GW_OWNER))
        return TRUE;
    wchar_t cls[64];
    if (::GetClassNameW(h, cls, 64) && std::wcsncmp(cls, L"DilApp.", 7) == 0)
    {
        *(HWND*)lp = h;
        return FALSE;
    }
    return TRUE;
}

std::wstring wide_of(const std::string& s)
{
    if (s.empty())
        return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

} // namespace

bool pointer_screen(ScreenRect& out)
{
    POINT pt{};
    if (!::GetCursorPos(&pt))
        return false;
    MONITORINFO mi{ sizeof mi };
    if (!::GetMonitorInfoW(::MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi))
        return false;
    out.x = mi.rcMonitor.left;
    out.y = mi.rcMonitor.top;
    out.w = mi.rcMonitor.right - mi.rcMonitor.left;
    out.h = mi.rcMonitor.bottom - mi.rcMonitor.top;
    return true;
}

void start_on_screen(const ScreenRect& m)
{
    // The window exists, not yet shown: moved there (centred, no larger), full
    // screen then takes that monitor.
    HWND h = nullptr;
    ::EnumWindows(find_app_window, (LPARAM)&h);
    if (!h)
        return;
    RECT wr{};
    ::GetWindowRect(h, &wr);
    const int w = (std::min<int>)(wr.right - wr.left, m.w), hh = (std::min<int>)(wr.bottom - wr.top, m.h);
    ::SetWindowPos(h, nullptr, m.x + (m.w - w) / 2, m.y + (m.h - hh) / 2, w, hh,
                   SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void message_box(const std::string& title, const std::string& text)
{
    ::MessageBoxW(nullptr, wide_of(text).c_str(), wide_of(title).c_str(), MB_OK | MB_ICONINFORMATION);
}

} // namespace platform
} // namespace dil

#endif // _WIN32
