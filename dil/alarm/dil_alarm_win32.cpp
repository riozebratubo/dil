// dil::alarm on Windows: Task Scheduler starts the exe at the
// alarm's time (dil_work_win32's helper; it wakes the machine), the toast is
// WinRT's with the buttons as protocol activations (dil_notify_win32's), and
// the ring is the app's own task in the app's own process -- the running one,
// or a launch of the app with no window. See dil_alarm_win32.h for the flow.
//
// The record under <files>\dil_alarm\<id>.txt is what the launch reads back:
// "key<TAB>value" lines -- at, task, payload, title, body, and one
// "action<TAB>id<TAB>label" per button. set() with the same record again (the
// app re-arming the same alarm on resume) touches nothing.

#include "dil/alarm/dil_alarm_backend.h"
#include "dil/alarm/dil_alarm_record.h"
#include "dil/alarm/dil_alarm_win32.h"

#include "dil/notify/dil_notify_win32.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_log.h"
#include "dil/work/dil_work.h"
#include "dil/work/dil_work_win32.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#define LOGE(...) ::dil::log_error("dil.alarm", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.alarm", __VA_ARGS__)

namespace dil {
namespace alarm {
namespace {

using record::parse;
using record::serialize;

// The toasts' group; the tag is the alarm's id.
const char* const kGroup = "dil.alarm";

void (*g_task_over)() = nullptr;

std::wstring widen(const std::string& s)
{
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

// The Task Scheduler task's name.
std::string tag_of(int id) { return "alarm " + std::to_string(id); }

std::string records_dir() { return dil::platform::files_dir() + "\\dil_alarm"; }
std::string record_path(int id) { return records_dir() + "\\" + std::to_string(id) + ".txt"; }

bool read_file(const std::string& path, std::string& out)
{
    out.clear();
    FILE* f = ::_wfopen(widen(path).c_str(), L"rb");
    if (!f)
        return false;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        out.append(buf, n);
    fclose(f);
    return true;
}

bool write_file(const std::string& path, const std::string& text)
{
    ::CreateDirectoryW(widen(records_dir()).c_str(), nullptr);
    const std::wstring tmp = widen(path + ".tmp");
    FILE* f = ::_wfopen(tmp.c_str(), L"wb");
    if (!f)
        return false;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    return ok && ::MoveFileExW(tmp.c_str(), widen(path).c_str(), MOVEFILE_REPLACE_EXISTING);
}

bool load(int id, Alarm& a)
{
    std::string text;
    if (!read_file(record_path(id), text) || !parse(text, a))
        return false;
    a.id = id;
    return true;
}

std::vector<int> record_ids()
{
    std::vector<int> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = ::FindFirstFileW(widen(records_dir() + "\\*.txt").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return out;
    do
    {
        const int id = _wtoi(fd.cFileName);
        if (id)
            out.push_back(id);
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
    return out;
}

// The alarm's toast: scenario "alarm" keeps it on screen until acted on;
// silent, since the app's task rings; the buttons launch the exe through the
// app's protocol, which the host hands to the running instance.
std::string toast_xml(const Alarm& a)
{
    using dil::notify::win32::escape_xml;
    std::string x = "<toast launch=\"" + escape_xml(dil::notify::win32::tap_uri(a.id, a.payload)) +
                    "\" activationType=\"protocol\" scenario=\"alarm\">"
                    "<visual><binding template=\"ToastGeneric\">";
    x += "<text>" + escape_xml(a.title.empty() ? std::string("Alarm") : a.title) + "</text>";
    if (!a.body.empty())
        x += "<text>" + escape_xml(a.body) + "</text>";
    x += "</binding></visual><audio silent=\"true\"/>";
    if (!a.actions.empty())
    {
        x += "<actions>";
        for (size_t i = 0; i < a.actions.size() && i < 3; ++i)
            x += "<action content=\"" + escape_xml(a.actions[i].label) + "\" arguments=\"" +
                 escape_xml(dil::notify::win32::action_uri(a.id, a.actions[i].id, a.payload)) +
                 "\" activationType=\"protocol\"/>";
        x += "</actions>";
    }
    x += "</toast>";
    return x;
}

void remove_toast(int id) { dil::notify::win32::remove_toast(std::to_string(id), kGroup); }

} // namespace

//-----------------------------------------------------------------------------
// What the host calls
//-----------------------------------------------------------------------------

namespace win32 {

void set_task_over_hook(void (*hook)()) { g_task_over = hook; }

void start_in_app(int id)
{
    Alarm a;
    if (!load(id, a))
    {
        LOGE("alarm %d: no record; nothing to ring", id);
        remove_toast(id);
        if (g_task_over)
            g_task_over();
        return;
    }
    Fired f;
    f.id      = id;
    f.payload = a.payload;
    deliver_fired(f);
    LOGI("alarm %d fell due: task '%s'", id, a.task.c_str());
    std::thread([a] {
        const dil::work::Result r = dil::work::run(a.task, a.payload);
        LOGI("alarm %d: task '%s' over (%d)", a.id, a.task.c_str(), (int)r);
        if (g_task_over)
            g_task_over();
    }).detach();
}

bool fire_command(int id, const wchar_t* window_class)
{
    Alarm a;
    if (!load(id, a))
    {
        LOGI("alarm %d: no record (cancelled meanwhile); nothing to do", id);
        return true;
    }
    if (!dil::notify::win32::show_toast_xml(toast_xml(a), std::to_string(id), kGroup, false))
        LOGE("alarm %d: the toast could not be shown", id);
    if (HWND first = ::FindWindowW(window_class, nullptr))
    {
        const std::string text = std::to_string(id);
        COPYDATASTRUCT    cds{};
        cds.dwData = kCopyDataFire;
        cds.cbData = (DWORD)text.size() + 1;
        cds.lpData = (PVOID)text.c_str();
        ::SendMessageW(first, WM_COPYDATA, (WPARAM) nullptr, (LPARAM)&cds);
        LOGI("alarm %d: handed to the running instance", id);
        return true;
    }
    LOGI("alarm %d: no instance running; this launch rings it", id);
    return false;
}

void on_copydata_fire(const char* text, size_t len)
{
    const int id = atoi(std::string(text, len).c_str());
    if (id)
        start_in_app(id);
}

void unregister() { backend::cancel_all(); }

} // namespace win32

//-----------------------------------------------------------------------------
// The backend
//-----------------------------------------------------------------------------

namespace backend {

#if DIL_FEATURE_ALARMS
bool available() { return true; }
#else
// The host has no --dil-alarm entry without dil_app(... ALARMS): nothing
// would ring. The front says so and the app falls back.
bool available() { return false; }
#endif

bool set(const Alarm& a)
{
    if (a.id == 0 || a.task.empty())
    {
        LOGE("set: an id and a task are needed");
        return false;
    }
    const std::string text = serialize(a);
    std::string       have;
    if (read_file(record_path(a.id), have) && have == text && dil::work::win32::exec_exists(tag_of(a.id)))
        return true;   // the same alarm again: nothing to redo
    if (!write_file(record_path(a.id), text))
    {
        LOGE("set: cannot write %s", record_path(a.id).c_str());
        return false;
    }
    const std::string args = "--dil-alarm " + std::to_string(a.id) + " --log";
    if (!dil::work::win32::register_exec(tag_of(a.id), args, a.at_unix_ms, true,
                                         "dil::alarm " + std::to_string(a.id) + " of " + dil::platform::app_id()))
    {
        ::DeleteFileW(widen(record_path(a.id)).c_str());
        return false;
    }
    LOGI("set %d at %lld (%s)", a.id, (long long)a.at_unix_ms, a.payload.c_str());
    return true;
}

void cancel(int id)
{
    dil::work::win32::delete_exec(tag_of(id));
    ::DeleteFileW(widen(record_path(id)).c_str());
    remove_toast(id);
    LOGI("cancel %d", id);
}

void cancel_all()
{
    for (int id : record_ids())
        cancel(id);
}

bool can_use_full_screen() { return true; }
void open_full_screen_settings() {}
void show_over_lock_screen(bool) {}
void dismiss_notification(int id) { remove_toast(id); }

} // namespace backend
} // namespace alarm
} // namespace dil
