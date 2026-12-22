// dil::notify on Windows: WinRT toasts, through the
// raw ABI with WRL's smart pointers -- no C++/WinRT and no exceptions, as
// dil_bt_win32.cpp.
//
// An unpackaged exe raises toasts under an AppUserModelID it registers itself
// (HKCU\Software\Classes\AppUserModelId\DIL.<id>, the display name the manifest
// gives), and a toast's tap is a protocol launch -- "dil-<id>:tap?id=..&p=.."
// -- registered beside it, which the host forwards to the running instance
// (dil_notify_win32.h). A scheduled one is a ScheduledToastNotification: the
// shell raises it at its time with the app closed; one that repeats is queued
// as its next occurrences (kRepeatAhead of them) and topped up each time the
// app schedules or starts.

#include "dil/notify/dil_notify_backend.h"
#include "dil/runtime/dil_ascii.h"
#include "dil/runtime/dil_local_path.h"
#include "dil/notify/dil_notify_win32.h"

#include "dil/alarm/dil_alarm.h"
#include "dil/runtime/dil_log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bcrypt.h>
#ifdef _MSC_VER
#pragma comment(lib, "bcrypt")   // BCryptGenRandom, for tap_key()
#endif
#include <roapi.h>
#include <shellapi.h>
#include <windows.data.xml.dom.h>
#include <windows.foundation.collections.h>
#include <windows.ui.notifications.h>
#include <winstring.h>
#include <wrl.h>
#include <wrl/wrappers/corewrappers.h>

#include <mutex>
#include <set>
#include <string>

#define LOGE(...) ::dil::log_error("dil.notify", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.notify", __VA_ARGS__)

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HString;
using Microsoft::WRL::Wrappers::HStringReference;

namespace WF  = ABI::Windows::Foundation;
namespace WFC = ABI::Windows::Foundation::Collections;
namespace WUN = ABI::Windows::UI::Notifications;
namespace XML = ABI::Windows::Data::Xml::Dom;

namespace dil {
namespace notify {
namespace {

constexpr int kRepeatAhead = 32;

std::mutex   g_lock;
std::string  g_app_id   = "app";
std::string  g_app_name = "DIL app";
std::wstring g_aumid;
std::wstring g_scheme;
bool         g_registered = false;
std::set<int> g_shown;   // ids shown by this process: an update does not pop up again
int          g_next_id = 0x7ff00000;

std::wstring widen(const std::string& s)
{
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const std::wstring& w)
{
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(n > 0 ? n : 0), '\0');
    if (n > 0)
        ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

// Text for an attribute or an element of the toast's XML. What XML 1.0 has no
// place for -- C0 controls other than tab, LF and CR, and U+FFFE / U+FFFF -- is
// left out: one of them in a title made the whole toast fail to load, so the
// notification was never seen (review 2026-11-02i).
std::string xml_escape(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i)
    {
        const char c = s[i];
        const unsigned char u = (unsigned char)c;
        if (u < 0x20 && c != '\t' && c != '\n' && c != '\r')
            continue;
        if (u == 0xEF && i + 2 < s.size() && (unsigned char)s[i + 1] == 0xBF &&
            ((unsigned char)s[i + 2] == 0xBE || (unsigned char)s[i + 2] == 0xBF))
        {
            i += 2;
            continue;
        }
        switch (c)
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out += c;
        }
    }
    return out;
}

std::string pct_encode(const std::string& s)
{
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s)
    {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~')
            out += (char)c;
        else
        {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string pct_decode(const std::string& s)
{
    return dil::percent_decoded(s);   // checked escapes (review 2026-11-08)
}

// The protocol a tap launches is a URL protocol, and any web page can open
// one: "dil-<id>:tap?id=1&p=<anything>" from a link reached the app as a
// tap on its notification (dilc review 2026-11-04h). Every URI a toast names
// therefore carries this install's key, 128 random bits kept beside the
// protocol's registration, and a URI without it is dropped. A page does not
// know the key; a program running as the user can read it, and could launch
// the exe with any arguments anyway.
const wchar_t* const kKeyValue = L"DilTapKey";

std::mutex  g_key_lock;
std::string g_key;   // under g_key_lock

std::string read_key()
{
    wchar_t buf[64] = {};
    DWORD   size    = sizeof buf;
    const std::wstring sub = L"Software\\Classes\\" + g_scheme;
    if (::RegGetValueW(HKEY_CURRENT_USER, sub.c_str(), kKeyValue, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return std::string();
    return narrow(buf);
}

// This install's key: read, or made and kept the first time. Empty only when
// the system gave no random bytes and the registry took nothing.
std::string tap_key()
{
    std::lock_guard<std::mutex> hold(g_key_lock);
    if (!g_key.empty())
        return g_key;
    g_key = read_key();
    if (!g_key.empty())
        return g_key;
    unsigned char raw[16];
    if (::BCryptGenRandom(nullptr, raw, sizeof raw, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        return std::string();
    static const char* hex = "0123456789abcdef";
    std::string k;
    for (unsigned char b : raw)
    {
        k += hex[b >> 4];
        k += hex[b & 15];
    }
    HKEY h = nullptr;
    const std::wstring sub = L"Software\\Classes\\" + g_scheme;
    if (::RegCreateKeyExW(HKEY_CURRENT_USER, sub.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &h, nullptr) !=
        ERROR_SUCCESS)
        return std::string();
    const std::wstring wk = widen(k);
    const LONG r = ::RegSetValueExW(h, kKeyValue, 0, REG_SZ, (const BYTE*)wk.c_str(), (DWORD)((wk.size() + 1) * sizeof(wchar_t)));
    ::RegCloseKey(h);
    if (r != ERROR_SUCCESS)
        return std::string();
    g_key = k;
    return g_key;
}

std::string tap_uri_of(int id, const std::string& payload)
{
    return narrow(g_scheme) + ":tap?id=" + std::to_string(id) + "&p=" + pct_encode(payload) + "&k=" + tap_key();
}

void init_apartment() { ::RoInitialize(RO_INIT_MULTITHREADED); }   // or the thread's own, if it chose

bool set_value(HKEY root, const std::wstring& sub, const wchar_t* name, const std::wstring& value)
{
    HKEY k = nullptr;
    if (::RegCreateKeyExW(root, sub.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    const LONG r = ::RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)value.c_str(),
                                    (DWORD)((value.size() + 1) * sizeof(wchar_t)));
    ::RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

// Once per process: the AUMID the shell shows toasts under, and the protocol a
// tap comes back through.
void ensure_registered()
{
    if (g_registered)
        return;
    g_registered = true;
    wchar_t exe[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, exe, MAX_PATH);

    const std::wstring aumid_key = L"Software\\Classes\\AppUserModelId\\" + g_aumid;
    set_value(HKEY_CURRENT_USER, aumid_key, L"DisplayName", widen(g_app_name));

    const std::wstring proto = L"Software\\Classes\\" + g_scheme;
    set_value(HKEY_CURRENT_USER, proto, nullptr, L"URL:" + widen(g_app_name) + L" notification");
    set_value(HKEY_CURRENT_USER, proto, L"URL Protocol", L"");
    set_value(HKEY_CURRENT_USER, proto + L"\\shell\\open\\command", nullptr,
              L"\"" + std::wstring(exe) + L"\" --dil-notify-tap \"%1\"");
}

ComPtr<WUN::IToastNotificationManagerStatics> manager()
{
    init_apartment();
    ComPtr<WUN::IToastNotificationManagerStatics> m;
    if (FAILED(::RoGetActivationFactory(
            HStringReference(RuntimeClass_Windows_UI_Notifications_ToastNotificationManager).Get(), IID_PPV_ARGS(&m))))
        return nullptr;
    return m;
}

ComPtr<WUN::IToastNotifier> notifier()
{
    ensure_registered();
    ComPtr<WUN::IToastNotificationManagerStatics> m = manager();
    ComPtr<WUN::IToastNotifier>                   n;
    if (!m || FAILED(m->CreateToastNotifierWithId(HStringReference(g_aumid.c_str()).Get(), &n)))
        return nullptr;
    return n;
}

ComPtr<XML::IXmlDocument> make_xml(const std::string& text)
{
    ComPtr<IInspectable> inst;
    if (FAILED(::RoActivateInstance(HStringReference(RuntimeClass_Windows_Data_Xml_Dom_XmlDocument).Get(), &inst)))
        return nullptr;
    ComPtr<XML::IXmlDocumentIO> io;
    ComPtr<XML::IXmlDocument>   doc;
    if (FAILED(inst.As(&io)) || FAILED(inst.As(&doc)))
        return nullptr;
    const std::wstring w = widen(text);
    if (FAILED(io->LoadXml(HStringReference(w.c_str(), (unsigned)w.size()).Get())))
    {
        LOGE("toast XML did not load");
        return nullptr;
    }
    return doc;
}

std::string toast_xml(const Notification& n, int id)
{
    const std::string launch = tap_uri_of(id, n.payload);
    std::string x = "<toast launch=\"" + xml_escape(launch) + "\" activationType=\"protocol\">"
                    "<visual><binding template=\"ToastGeneric\">";
    x += "<text>" + xml_escape(n.title) + "</text>";
    if (!n.body.empty())
        x += "<text>" + xml_escape(n.body) + "</text>";
    if (n.progress >= 0 || n.progress == -2)
    {
        const double v = n.progress == -2 ? -1.0
                                          : (double)n.progress / (double)(n.progress_max > 0 ? n.progress_max : 1);
        x += "<progress value=\"" + (n.progress == -2 ? std::string("indeterminate") : std::to_string(v)) +
             "\" status=\"\"/>";
    }
    x += "</binding></visual>";
    if (n.silent || n.progress >= 0 || n.progress == -2)
        x += "<audio silent=\"true\"/>";
    if (n.ongoing)
        x = x.substr(0, 6) + " scenario=\"reminder\"" + x.substr(6);   // stays until acted on
    x += "</toast>";
    return x;
}

// 100 ns ticks since 1601, UTC.
WF::DateTime date_time(int64_t unix_ms)
{
    WF::DateTime t;
    t.UniversalTime = unix_ms * 10000 + 116444736000000000LL;
    return t;
}

void remove_scheduled(WUN::IToastNotifier* nt, const std::wstring& id)
{
    ComPtr<WFC::IVectorView<WUN::ScheduledToastNotification*>> list;
    if (FAILED(nt->GetScheduledToastNotifications(&list)) || !list)
        return;
    unsigned count = 0;
    list->get_Size(&count);
    for (unsigned i = 0; i < count; ++i)
    {
        ComPtr<WUN::IScheduledToastNotification> s;
        if (FAILED(list->GetAt(i, &s)))
            continue;
        HString have;
        s->get_Id(have.GetAddressOf());
        UINT32         len = 0;
        const wchar_t* raw = ::WindowsGetStringRawBuffer(have.Get(), &len);
        if (id.empty() || (raw && std::wstring(raw, len) == id))
            nt->RemoveFromSchedule(s.Get());
    }
}

} // namespace

namespace win32 {

void configure(const std::string& app_id, const std::string& app_name)
{
    std::lock_guard<std::mutex> hold(g_lock);
    g_app_id   = app_id.empty() ? "app" : app_id;
    g_app_name = app_name.empty() ? g_app_id : app_name;
    g_aumid    = L"DIL." + widen(g_app_id);
    std::string scheme = "dil-";
    for (char c : g_app_id)
    {
        const char l = (char)dil::ascii::lower((unsigned char)c);
        scheme += ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9') || l == '-' || l == '.') ? l : '-';
    }
    g_scheme = widen(scheme);
}

void deliver_tap_uri(const std::string& uri)
{
    // "<scheme>:tap?id=<n>&p=<payload>" -- a tap on a toast;
    // "<scheme>:act?id=<n>&a=<action>&p=<payload>" -- a button of a dil::alarm toast.
    const size_t q = uri.find('?');
    if (q == std::string::npos)
        return;
    const size_t      colon = uri.find(':');
    const std::string kind  = colon != std::string::npos && colon < q ? uri.substr(colon + 1, q - colon - 1) : "tap";
    std::string rest = uri.substr(q + 1);
    // A shell may hand the URI with a trailing slash.
    while (!rest.empty() && (rest.back() == '/' || rest.back() == '"'))
        rest.pop_back();
    int         id = 0;
    std::string payload, action, key;
    size_t at = 0;
    while (at <= rest.size())
    {
        size_t amp = rest.find('&', at);
        if (amp == std::string::npos)
            amp = rest.size();
        const std::string kv = rest.substr(at, amp - at);
        if (kv.compare(0, 3, "id=") == 0)
            id = atoi(kv.c_str() + 3);
        else if (kv.compare(0, 2, "p=") == 0)
            payload = pct_decode(kv.substr(2));
        else if (kv.compare(0, 2, "a=") == 0)
            action = pct_decode(kv.substr(2));
        else if (kv.compare(0, 2, "k=") == 0)
            key = kv.substr(2);
        at = amp + 1;
    }
    // Not this install's key: not a toast of ours (a link on a web page,
    // say), however it is spelled. See tap_key().
    const std::string mine = tap_key();
    if (mine.empty() || key != mine)
    {
        LOGE("a %s URI without this install's key was ignored", kind.c_str());
        return;
    }
    if (kind == "act")
    {
        LOGI("alarm toast %d: button '%s'", id, action.c_str());
        dil::alarm::Acted acted;
        acted.id      = id;
        acted.action  = action;
        acted.payload = payload;
        dil::alarm::deliver_acted(acted);
        return;
    }
    LOGI("toast %d tapped", id);
    Tap t;
    t.id      = id;
    t.payload = payload;
    deliver_tap(t);
}

std::string tap_uri(int id, const std::string& payload) { return tap_uri_of(id, payload); }

std::string action_uri(int id, const std::string& action, const std::string& payload)
{
    return narrow(g_scheme) + ":act?id=" + std::to_string(id) + "&a=" + pct_encode(action) + "&p=" + pct_encode(payload) +
           "&k=" + tap_key();
}

std::string escape_xml(const std::string& s) { return xml_escape(s); }

bool show_toast_xml(const std::string& xml, const std::string& tag, const std::string& group, bool quiet)
{
    std::lock_guard<std::mutex> hold(g_lock);
    ComPtr<WUN::IToastNotifier>            nt  = notifier();
    ComPtr<XML::IXmlDocument>              doc = make_xml(xml);
    ComPtr<WUN::IToastNotificationFactory> f;
    ComPtr<WUN::IToastNotification>        toast;
    if (!nt || !doc ||
        FAILED(::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_UI_Notifications_ToastNotification).Get(),
                                        IID_PPV_ARGS(&f))) ||
        FAILED(f->CreateToastNotification(doc.Get(), &toast)))
    {
        LOGE("show_toast_xml: no toast");
        return false;
    }
    ComPtr<WUN::IToastNotification2> t2;
    if (SUCCEEDED(toast.As(&t2)))
    {
        const std::wstring wtag = widen(tag), wgroup = widen(group);
        t2->put_Tag(HStringReference(wtag.c_str()).Get());
        t2->put_Group(HStringReference(wgroup.c_str()).Get());
        if (quiet)
            t2->put_SuppressPopup(true);
    }
    if (FAILED(nt->Show(toast.Get())))
    {
        LOGE("show_toast_xml: the notifier refused it");
        return false;
    }
    return true;
}

void remove_toast(const std::string& tag, const std::string& group)
{
    std::lock_guard<std::mutex> hold(g_lock);
    ComPtr<WUN::IToastNotificationManagerStatics2> m2;
    ComPtr<WUN::IToastNotificationHistory>         h;
    ComPtr<WUN::IToastNotificationManagerStatics>  m = manager();
    const std::wstring wtag = widen(tag), wgroup = widen(group);
    if (m && SUCCEEDED(m.As(&m2)) && SUCCEEDED(m2->get_History(&h)))
        h->RemoveGroupedTagWithId(HStringReference(wtag.c_str()).Get(), HStringReference(wgroup.c_str()).Get(),
                                  HStringReference(g_aumid.c_str()).Get());
}

void unregister()
{
    ::RegDeleteTreeW(HKEY_CURRENT_USER, (L"Software\\Classes\\AppUserModelId\\" + g_aumid).c_str());
    ::RegDeleteTreeW(HKEY_CURRENT_USER, (L"Software\\Classes\\" + g_scheme).c_str());
}

} // namespace win32

namespace backend {

bool available() { return !g_aumid.empty(); }

void create_channel(const Channel&) {}   // Windows has none

int show(const Notification& n)
{
    std::lock_guard<std::mutex> hold(g_lock);
    ComPtr<WUN::IToastNotifier> nt = notifier();
    const int id = n.id ? n.id : --g_next_id;
    ComPtr<XML::IXmlDocument> doc = make_xml(toast_xml(n, id));
    ComPtr<WUN::IToastNotificationFactory> f;
    ComPtr<WUN::IToastNotification>        toast;
    if (!nt || !doc ||
        FAILED(::RoGetActivationFactory(HStringReference(RuntimeClass_Windows_UI_Notifications_ToastNotification).Get(),
                                        IID_PPV_ARGS(&f))) ||
        FAILED(f->CreateToastNotification(doc.Get(), &toast)))
    {
        LOGE("show: no toast");
        return 0;
    }
    ComPtr<WUN::IToastNotification2> t2;
    if (SUCCEEDED(toast.As(&t2)))
    {
        const std::wstring tag = std::to_wstring(id);
        t2->put_Tag(HStringReference(tag.c_str()).Get());
        t2->put_Group(HStringReference(L"dil").Get());
        // An update of one already up replaces it quietly.
        if (g_shown.count(id))
            t2->put_SuppressPopup(true);
    }
    if (FAILED(nt->Show(toast.Get())))
    {
        LOGE("show: the notifier refused it");
        return 0;
    }
    g_shown.insert(id);
    return id;
}

int schedule(const Notification& n, int64_t at_unix_ms, int64_t repeat_ms)
{
    std::lock_guard<std::mutex> hold(g_lock);
    ComPtr<WUN::IToastNotifier> nt = notifier();
    ComPtr<WUN::IScheduledToastNotificationFactory> f;
    if (!nt || FAILED(::RoGetActivationFactory(
                   HStringReference(RuntimeClass_Windows_UI_Notifications_ScheduledToastNotification).Get(),
                   IID_PPV_ARGS(&f))))
        return 0;
    const int id = n.id ? n.id : --g_next_id;
    const std::wstring wid = std::to_wstring(id);
    remove_scheduled(nt.Get(), wid);

    if (repeat_ms > 0 && repeat_ms < 60000)
        repeat_ms = 60000;
    FILETIME ft;
    ::GetSystemTimeAsFileTime(&ft);
    const int64_t now_ms = ((((int64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime) - 116444736000000000LL) / 10000;
    int64_t at = at_unix_ms < now_ms + 1000 ? now_ms + 1000 : at_unix_ms;

    ComPtr<XML::IXmlDocument> doc = make_xml(toast_xml(n, id));
    if (!doc)
        return 0;
    const int count = repeat_ms > 0 ? kRepeatAhead : 1;
    for (int i = 0; i < count; ++i, at += repeat_ms)
    {
        ComPtr<WUN::IScheduledToastNotification> s;
        if (FAILED(f->CreateScheduledToastNotification(doc.Get(), date_time(at), &s)))
            return 0;
        s->put_Id(HStringReference(wid.c_str()).Get());
        ComPtr<WUN::IScheduledToastNotification2> s2;
        if (SUCCEEDED(s.As(&s2)))
        {
            s2->put_Tag(HStringReference(wid.c_str()).Get());
            s2->put_Group(HStringReference(L"dil").Get());
        }
        if (FAILED(nt->AddToSchedule(s.Get())))
        {
            LOGE("schedule: refused");
            return 0;
        }
    }
    return id;
}

void cancel(int id)
{
    std::lock_guard<std::mutex> hold(g_lock);
    const std::wstring wid = std::to_wstring(id);
    if (ComPtr<WUN::IToastNotifier> nt = notifier())
        remove_scheduled(nt.Get(), wid);
    ComPtr<WUN::IToastNotificationManagerStatics2> m2;
    ComPtr<WUN::IToastNotificationHistory>         h;
    ComPtr<WUN::IToastNotificationManagerStatics>  m = manager();
    if (m && SUCCEEDED(m.As(&m2)) && SUCCEEDED(m2->get_History(&h)))
        h->RemoveGroupedTagWithId(HStringReference(wid.c_str()).Get(), HStringReference(L"dil").Get(),
                                  HStringReference(g_aumid.c_str()).Get());
    g_shown.erase(id);
}

void cancel_all()
{
    std::lock_guard<std::mutex> hold(g_lock);
    if (ComPtr<WUN::IToastNotifier> nt = notifier())
        remove_scheduled(nt.Get(), L"");
    ComPtr<WUN::IToastNotificationManagerStatics2> m2;
    ComPtr<WUN::IToastNotificationHistory>         h;
    ComPtr<WUN::IToastNotificationManagerStatics>  m = manager();
    if (m && SUCCEEDED(m.As(&m2)) && SUCCEEDED(m2->get_History(&h)))
        h->ClearWithId(HStringReference(g_aumid.c_str()).Get());
    g_shown.clear();
}

// The shell's own switches: the global one and the app's, both on unless a
// value says otherwise. What the notifier cannot answer for an app the shell
// has not listed yet (it lists one after its first toast).
bool switches_allow()
{
    const auto dword = [](const std::wstring& sub, const wchar_t* name, DWORD dflt) {
        DWORD v = dflt, n = sizeof v;
        if (::RegGetValueW(HKEY_CURRENT_USER, sub.c_str(), name, RRF_RT_REG_DWORD, nullptr, &v, &n) != ERROR_SUCCESS)
            return dflt;
        return v;
    };
    const std::wstring base = L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings";
    if (dword(base, L"NOC_GLOBAL_SETTING_TOASTS_ENABLED", 1) == 0)
        return false;
    return dword(base + L"\\" + g_aumid, L"Enabled", 1) != 0;
}

bool permitted()
{
    std::lock_guard<std::mutex> hold(g_lock);
    ComPtr<WUN::IToastNotifier> nt = notifier();
    if (!nt)
        return false;
    WUN::NotificationSetting s = WUN::NotificationSetting_Enabled;
    if (SUCCEEDED(nt->get_Setting(&s)) && s != WUN::NotificationSetting_Enabled &&
        s != WUN::NotificationSetting_DisabledForApplication)
        return false;   // the user's global switch, or policy
    // The per-app answer is "disabled" for an app the shell has never listed
    // too: its own switch under Settings is what counts.
    return switches_allow();
}

void request_permission(std::function<void(bool)> done)
{
    // Nothing to ask on Windows: the person's switch is in Settings, which
    // opens on the notifications page when they are off.
    const bool ok = permitted();
    if (!ok)
        ::ShellExecuteW(nullptr, L"open", L"ms-settings:notifications", nullptr, nullptr, SW_SHOWNORMAL);
    if (done)
        done(ok);
}

bool can_schedule_exact() { return true; }
void open_exact_alarm_settings() {}

void start_taps() {}   // the host delivers them (deliver_tap_uri)

} // namespace backend
} // namespace notify
} // namespace dil
