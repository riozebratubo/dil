// dil::work on Windows: Task Scheduler 2.0 for
// tasks, BITS for the system's downloads. See dil_work_win32.h for the
// command lines both start the exe with.
//
// Tasks are registered per user, interactive token, least privilege -- nothing
// needs elevation -- in \DIL\<app id>\, one per tag. A one-shot task deletes
// itself after it runs (the run knows it is one: --dil-task-once).
//
// BITS jobs are remembered in <files>\dil_work\bits.tsv -- "id TAB guid TAB path
// TAB on-done task TAB final state" -- since a job that has been completed is
// gone from BITS and its id must still answer download_status().

#include "dil/work/dil_work_backend.h"
#include "dil/runtime/dil_ascii.h"
#include "dil/work/dil_work_win32.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <bits.h>
#include <bits2_0.h>
#include <bits5_0.h>
#include <comdef.h>
#include <shlobj.h>
#include <taskschd.h>
#include <wrl/client.h>

#include <cstdio>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

#define LOGE(...) ::dil::log_error("dil.work", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.work", __VA_ARGS__)

using Microsoft::WRL::ComPtr;

namespace dil {
namespace work {
namespace {

std::wstring widen(const std::string& s)
{
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const wchar_t* w)
{
    if (!w)
        return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(n > 1 ? n - 1 : 0), '\0');
    if (n > 1)
        ::WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}

// A BSTR for the length of one call.
struct Bstr
{
    BSTR b;
    explicit Bstr(const std::wstring& s)
        : b(::SysAllocString(s.c_str()))
    {
    }
    ~Bstr() { ::SysFreeString(b); }
    operator BSTR() const { return b; }
};

void init_com() { ::CoInitializeEx(nullptr, COINIT_MULTITHREADED); }   // or the thread's own

std::wstring exe_path()
{
    wchar_t exe[MAX_PATH] = {};
    ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
    return exe;
}

std::wstring app_id_w() { return widen(dil::platform::app_id()); }

// The name tasks had before task_name() told tags apart: the tag with every
// character Task Scheduler might not take made '_'.
std::wstring plain_task_name(const std::string& tag)
{
    std::wstring out;
    for (wchar_t c : widen(tag))
        out += (iswalnum(c) || c == L'.' || c == L'-' || c == L'_' || c == L' ') ? c : L'_';
    return out.empty() ? L"task" : out;
}

// A task name Task Scheduler takes: no backslash, nothing odd. A tag that had
// to be changed for that (or the empty one) gets its own hash after '~', which
// no plain name holds: "a/b" and "a:b" were both "a_b", so scheduling one
// replaced the other and cancelling one cancelled both.
std::wstring task_name(const std::string& tag)
{
    std::wstring out = plain_task_name(tag);
    if (!tag.empty() && out == widen(tag))
        return out;
    uint32_t h = 2166136261u;   // FNV-1a over the tag's bytes
    for (unsigned char c : tag)
        h = (h ^ c) * 16777619u;
    wchar_t buf[16];
    swprintf(buf, 16, L"~%08x", (unsigned)h);
    return out + buf;
}

// One command-line argument, quoted the way CommandLineToArgvW reads it back:
// a tag may carry the app's own text, and a quote in it must not cut the
// argument (or smuggle others in).
std::string quoted_arg(const std::string& s)
{
    std::string out = "\"";
    size_t      bs  = 0;
    for (char c : s)
    {
        if (c == '\\')
        {
            ++bs;
            out += c;
        }
        else if (c == '"')
        {
            out.append(bs, '\\');   // doubled: they precede a quote now
            out += "\\\"";
            bs = 0;
        }
        else
        {
            out += c;
            bs = 0;
        }
    }
    out.append(bs, '\\');   // likewise before the closing quote
    out += '"';
    return out;
}

//-----------------------------------------------------------------------------
// Task Scheduler
//-----------------------------------------------------------------------------

// A task this app registered for `tag` under its plain name, before task
// names told tags apart: deleted, so rescheduling or cancelling the tag is
// not left with it. Only when its own command line names the tag -- the
// plain name may as well be another tag's task now.
void drop_plain_named(ITaskFolder* folder, const std::string& tag)
{
    const std::wstring plain = plain_task_name(tag);
    if (!folder || plain == task_name(tag))
        return;
    ComPtr<IRegisteredTask>   t;
    ComPtr<ITaskDefinition>   def;
    ComPtr<IActionCollection> actions;
    ComPtr<IAction>           action;
    ComPtr<IExecAction>       exec;
    if (FAILED(folder->GetTask(Bstr(plain), &t)) || FAILED(t->get_Definition(&def)) ||
        FAILED(def->get_Actions(&actions)) || FAILED(actions->get_Item(1, &action)) || FAILED(action.As(&exec)))
        return;
    BSTR args = nullptr;
    if (FAILED(exec->get_Arguments(&args)) || !args)
        return;
    const std::string have = narrow(args);
    ::SysFreeString(args);
    const std::string mark = "--dil-task-tag " + quoted_arg(tag);
    const size_t      at   = have.find(mark);
    if (at != std::string::npos && (at + mark.size() == have.size() || have[at + mark.size()] == ' '))
        folder->DeleteTask(Bstr(plain), 0);
}

ComPtr<ITaskService> task_service()
{
    init_com();
    ComPtr<ITaskService> svc;
    if (FAILED(::CoCreateInstance(__uuidof(TaskScheduler), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&svc))))
        return nullptr;
    VARIANT none;
    ::VariantInit(&none);
    if (FAILED(svc->Connect(none, none, none, none)))
        return nullptr;
    return svc;
}

// \DIL\<app id>, made on first ask.
ComPtr<ITaskFolder> app_folder(ITaskService* svc, bool create)
{
    const std::wstring path = L"\\DIL\\" + app_id_w();
    ComPtr<ITaskFolder> f;
    if (SUCCEEDED(svc->GetFolder(Bstr(path), &f)))
        return f;
    if (!create)
        return nullptr;
    ComPtr<ITaskFolder> root, dil;
    if (FAILED(svc->GetFolder(Bstr(L"\\"), &root)))
        return nullptr;
    VARIANT none;
    ::VariantInit(&none);
    if (FAILED(root->GetFolder(Bstr(L"\\DIL"), &dil)) && FAILED(root->CreateFolder(Bstr(L"DIL"), none, &dil)))
        return nullptr;
    if (FAILED(dil->CreateFolder(Bstr(app_id_w()), none, &f)))
        return nullptr;
    return f;
}

// Local time as Task Scheduler writes it: "2026-09-30T14:05:00".
std::wstring local_stamp(std::time_t t)
{
    std::tm lt{};
    localtime_s(&lt, &t);
    wchar_t buf[32];
    swprintf(buf, 32, L"%04d-%02d-%02dT%02d:%02d:%02d", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour,
             lt.tm_min, lt.tm_sec);
    return buf;
}

std::wstring boundary(int64_t delay_ms)
{
    return local_stamp(std::time(nullptr) + (std::time_t)((delay_ms + 999) / 1000));
}

std::wstring boundary_at(int64_t unix_ms) { return local_stamp((std::time_t)(unix_ms / 1000)); }

int64_t now_unix_ms()
{
    FILETIME ft;
    ::GetSystemTimeAsFileTime(&ft);
    return ((((int64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime) - 116444736000000000LL) / 10000;
}

// A task as Task Scheduler takes it: the exe with `args`, once at `start`
// (local time) or every period_ms after it.
struct Exec
{
    std::string  tag, args, description;
    std::wstring start;
    int64_t      period_ms = 0;
    bool         charging  = false;
    bool         network   = false;
    bool         idle      = false;
    bool         wake      = false;   // wake the machine for it (an alarm clock's)
    bool         unlimited = false;   // no execution time limit (a ring lasts as long as it lasts)
    bool         run_now   = false;   // its time is already here: start it at once as well
};

bool register_definition(const Exec& e)
{
    ComPtr<ITaskService> svc = task_service();
    ComPtr<ITaskFolder>  folder = svc ? app_folder(svc.Get(), true) : nullptr;
    ComPtr<ITaskDefinition> def;
    if (!folder || FAILED(svc->NewTask(0, &def)))
    {
        LOGE("Task Scheduler is not available");
        return false;
    }

    ComPtr<IRegistrationInfo> info;
    if (SUCCEEDED(def->get_RegistrationInfo(&info)))
    {
        info->put_Author(Bstr(L"DIL"));
        info->put_Description(Bstr(widen(e.description)));
    }
    ComPtr<IPrincipal> principal;
    if (SUCCEEDED(def->get_Principal(&principal)))
    {
        principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN);
        principal->put_RunLevel(TASK_RUNLEVEL_LUA);
    }
    ComPtr<ITaskSettings> settings;
    if (SUCCEEDED(def->get_Settings(&settings)))
    {
        settings->put_StartWhenAvailable(VARIANT_TRUE);   // a run missed while off happens on the next boot
        settings->put_DisallowStartIfOnBatteries(e.charging ? VARIANT_TRUE : VARIANT_FALSE);
        settings->put_StopIfGoingOnBatteries(e.charging ? VARIANT_TRUE : VARIANT_FALSE);
        settings->put_RunOnlyIfNetworkAvailable(e.network ? VARIANT_TRUE : VARIANT_FALSE);
        settings->put_RunOnlyIfIdle(e.idle ? VARIANT_TRUE : VARIANT_FALSE);
        settings->put_ExecutionTimeLimit(Bstr(e.unlimited ? L"PT0S" : L"PT1H"));   // PT0S: no limit
        settings->put_MultipleInstances(TASK_INSTANCES_IGNORE_NEW);
        settings->put_AllowDemandStart(VARIANT_TRUE);
        if (e.wake)
        {
            settings->put_WakeToRun(VARIANT_TRUE);
            settings->put_Priority(5);   // the normal class, not a background task's
        }
    }

    ComPtr<ITriggerCollection> triggers;
    ComPtr<ITrigger>           trigger;
    ComPtr<ITimeTrigger>       time;
    if (FAILED(def->get_Triggers(&triggers)) || FAILED(triggers->Create(TASK_TRIGGER_TIME, &trigger)) ||
        FAILED(trigger.As(&time)))
        return false;
    time->put_StartBoundary(Bstr(e.start));
    if (e.period_ms > 0)
    {
        ComPtr<IRepetitionPattern> rep;
        if (SUCCEEDED(time->get_Repetition(&rep)))
        {
            const int64_t minutes = e.period_ms / 60000 < 1 ? 1 : e.period_ms / 60000;
            rep->put_Interval(Bstr(L"PT" + std::to_wstring(minutes) + L"M"));
        }
    }

    ComPtr<IActionCollection> actions;
    ComPtr<IAction>           action;
    ComPtr<IExecAction>       exec;
    if (FAILED(def->get_Actions(&actions)) || FAILED(actions->Create(TASK_ACTION_EXEC, &action)) ||
        FAILED(action.As(&exec)))
        return false;
    exec->put_Path(Bstr(exe_path()));
    exec->put_Arguments(Bstr(widen(e.args)));

    VARIANT none;
    ::VariantInit(&none);
    drop_plain_named(folder.Get(), e.tag);
    ComPtr<IRegisteredTask> done;
    const HRESULT hr = folder->RegisterTaskDefinition(Bstr(task_name(e.tag)), def.Get(), TASK_CREATE_OR_UPDATE, none,
                                                      none, TASK_LOGON_INTERACTIVE_TOKEN, none, &done);
    if (FAILED(hr))
    {
        LOGE("Task Scheduler refused '%s' (0x%08lx)", e.tag.c_str(), (unsigned long)hr);
        return false;
    }
    // A time trigger at "now" is already in the past by the time it is
    // registered, and a missed start waits for the service's next look. What
    // is due at once is started at once (the conditions still hold it back).
    if (e.run_now && done)
    {
        ComPtr<IRunningTask> running;
        done->Run(none, &running);
    }
    return true;
}

bool register_task(const Request& r, const std::string& tag)
{
    Exec e;
    e.tag         = tag;
    e.description = "dil::work task '" + r.task + "' of " + dil::platform::app_id();
    e.start       = boundary(r.delay_ms);
    e.period_ms   = r.period_ms;
    e.charging    = r.charging;
    e.network     = r.network || r.unmetered;
    e.idle        = r.idle;
    e.run_now     = r.delay_ms <= 2000;
    e.args        = "--dil-task " + quoted_arg(r.task) + " --dil-task-data \"" + dil::base64_encode(r.data) +
                    "\" --dil-task-tag " + quoted_arg(tag);
    if (r.period_ms <= 0)
        e.args += " --dil-task-once";
    if (!register_definition(e))
        return false;
    LOGI("scheduled '%s' as '%s'", r.task.c_str(), tag.c_str());
    return true;
}

void delete_task(const std::string& tag)
{
    ComPtr<ITaskService> svc    = task_service();
    ComPtr<ITaskFolder>  folder = svc ? app_folder(svc.Get(), false) : nullptr;
    if (folder)
    {
        folder->DeleteTask(Bstr(task_name(tag)), 0);
        drop_plain_named(folder.Get(), tag);
    }
}

bool task_exists(const std::string& tag)
{
    ComPtr<ITaskService>    svc    = task_service();
    ComPtr<ITaskFolder>     folder = svc ? app_folder(svc.Get(), false) : nullptr;
    ComPtr<IRegisteredTask> t;
    return folder && SUCCEEDED(folder->GetTask(Bstr(task_name(tag)), &t));
}

//-----------------------------------------------------------------------------
// BITS, and what is remembered of its jobs
//-----------------------------------------------------------------------------

struct Record
{
    int64_t     id = 0;
    std::string guid, path, on_done;
    int         final_state = 0;   // 0 still BITS's; else a DownloadState
};

std::string bits_file() { return detail::state_dir() + "\\bits.tsv"; }

// bits.tsv is read, changed and written whole by the app and by the process
// BITS starts when a job ends (--dil-download-done): a lock of this process's
// own let a download started meanwhile be written over, and its id was then
// unknown. A named mutex, one per state file, holds across both.
struct BitsLock
{
    HANDLE h = nullptr;
    BitsLock()
    {
        uint32_t hash = 2166136261u;   // FNV-1a over the file's path: a mutex name takes no '\'
        for (unsigned char c : bits_file())
            hash = (hash ^ c) * 16777619u;
        wchar_t name[64];
        swprintf(name, 64, L"Local\\dil.work.bits.%08x", (unsigned)hash);
        h = ::CreateMutexW(nullptr, FALSE, name);
        // Abandoned (its holder died) is held all the same; a holder stuck
        // past ten seconds is gone ahead of rather than waited on for good.
        if (h)
            ::WaitForSingleObject(h, 10000);
    }
    ~BitsLock()
    {
        if (h)
        {
            ::ReleaseMutex(h);
            ::CloseHandle(h);
        }
    }
    BitsLock(const BitsLock&)            = delete;
    BitsLock& operator=(const BitsLock&) = delete;
};

std::vector<Record> read_records()
{
    std::vector<Record> out;
    FILE* f = ::_wfopen(widen(bits_file()).c_str(), L"rb");
    if (!f)
        return out;
    char line[4096];
    while (fgets(line, sizeof line, f))
    {
        std::vector<std::string> p;
        std::string              cur;
        for (char* c = line; *c && *c != '\n' && *c != '\r'; ++c)
        {
            if (*c == '\t')
            {
                p.push_back(cur);
                cur.clear();
            }
            else
                cur += *c;
        }
        p.push_back(cur);
        if (p.size() < 5)
            continue;
        Record r;
        r.id          = _strtoi64(p[0].c_str(), nullptr, 10);
        r.guid        = p[1];
        r.path        = p[2];
        r.on_done     = p[3];
        r.final_state = atoi(p[4].c_str());
        out.push_back(r);
    }
    fclose(f);
    return out;
}

void write_records(const std::vector<Record>& rs)
{
    const std::wstring tmp = widen(bits_file() + ".tmp");
    FILE* f = ::_wfopen(tmp.c_str(), L"wb");
    if (!f)
        return;
    for (const Record& r : rs)
        fprintf(f, "%lld\t%s\t%s\t%s\t%d\n", (long long)r.id, r.guid.c_str(), r.path.c_str(), r.on_done.c_str(),
                r.final_state);
    fclose(f);
    ::MoveFileExW(tmp.c_str(), widen(bits_file()).c_str(), MOVEFILE_REPLACE_EXISTING);
}

ComPtr<IBackgroundCopyManager> bits()
{
    init_com();
    ComPtr<IBackgroundCopyManager> m;
    if (FAILED(::CoCreateInstance(__uuidof(BackgroundCopyManager), nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&m))))
        return nullptr;
    return m;
}

std::string guid_string(const GUID& g)
{
    wchar_t buf[64];
    ::StringFromGUID2(g, buf, 64);
    return narrow(buf);
}

bool parse_guid(const std::string& s, GUID& g) { return SUCCEEDED(::CLSIDFromString(widen(s).c_str(), &g)); }

// What BITS says of a job, settling it when it has ended: a transferred job is
// Complete()d (the file moves into place), a failed one Cancel()led.
DownloadStatus settle(Record& r, bool& changed)
{
    DownloadStatus s;
    s.id   = r.id;
    s.path = r.path;
    changed = false;
    if (r.final_state)
    {
        s.state = (DownloadState)r.final_state;
        return s;
    }
    ComPtr<IBackgroundCopyManager> m = bits();
    GUID                           g{};
    ComPtr<IBackgroundCopyJob>     job;
    if (!m || !parse_guid(r.guid, g) || FAILED(m->GetJob(g, &job)))
    {
        s.state = DownloadState::Failed;
        s.error = "the BITS job is gone";
        r.final_state = (int)DownloadState::Failed;
        changed       = true;
        return s;
    }
    BG_JOB_PROGRESS p{};
    job->GetProgress(&p);
    s.received = (int64_t)p.BytesTransferred;
    s.total    = p.BytesTotal == BG_SIZE_UNKNOWN ? -1 : (int64_t)p.BytesTotal;
    BG_JOB_STATE st = BG_JOB_STATE_ERROR;
    job->GetState(&st);
    switch (st)
    {
    case BG_JOB_STATE_QUEUED:
    case BG_JOB_STATE_CONNECTING: s.state = DownloadState::Queued; break;
    case BG_JOB_STATE_TRANSFERRING: s.state = DownloadState::Running; break;
    case BG_JOB_STATE_SUSPENDED:
    case BG_JOB_STATE_TRANSIENT_ERROR: s.state = DownloadState::Paused; break;
    case BG_JOB_STATE_TRANSFERRED:
        job->Complete();
        s.state       = DownloadState::Done;
        r.final_state = (int)DownloadState::Done;
        changed       = true;
        break;
    case BG_JOB_STATE_ACKNOWLEDGED:
        s.state       = DownloadState::Done;
        r.final_state = (int)DownloadState::Done;
        changed       = true;
        break;
    default:
    {
        ComPtr<IBackgroundCopyError> e;
        LPWSTR                       text = nullptr;
        if (SUCCEEDED(job->GetError(&e)) && SUCCEEDED(e->GetErrorDescription(LANGIDFROMLCID(GetThreadLocale()), &text)))
        {
            s.error = narrow(text);
            ::CoTaskMemFree(text);
        }
        job->Cancel();
        s.state       = DownloadState::Failed;
        r.final_state = (int)DownloadState::Failed;
        changed       = true;
    }
    }
    return s;
}

void run_done_task(const Record& r, bool ok)
{
    if (r.on_done.empty())
        return;
    run(r.on_done, std::to_string(r.id) + "\n" + (ok ? "done" : "failed") + "\n" + r.path);
}

} // namespace

//-----------------------------------------------------------------------------
// The backend
//-----------------------------------------------------------------------------

namespace backend {

// dil_support is built with the app's definitions: an exe whose host was not
// given BACKGROUND_WORK has no --dil-task entry, and a task started for it
// would open the app's window instead.
#if DIL_FEATURE_WORK
const char* unavailable_reason() { return ""; }
#else
const char* unavailable_reason() { return "the app was built without dil_app(... BACKGROUND_WORK)"; }
#endif

bool schedule(const Request& r, const std::string& tag) { return register_task(r, tag); }

void cancel(const std::string& tag)
{
    delete_task(tag);
    delete_task(tag + " retry");
}

bool scheduled(const std::string& tag) { return task_exists(tag) || task_exists(tag + " retry"); }

int64_t system_download(const SystemDownload& d)
{
    std::string path = d.path;
    if (path.size() < 2 || (path[1] != ':' && path[0] != '\\'))
        path = dil::platform::files_dir() + "\\" + path;
    for (char& c : path)
        if (c == '/')
            c = '\\';
    {
        const size_t slash = path.find_last_of('\\');
        if (slash != std::string::npos)
            ::SHCreateDirectoryExW(nullptr, widen(path.substr(0, slash)).c_str(), nullptr);
    }

    ComPtr<IBackgroundCopyManager> m = bits();
    ComPtr<IBackgroundCopyJob>     job;
    GUID                           g{};
    const std::wstring name = widen(dil::platform::app_id() + ": " + (d.title.empty() ? d.url : d.title));
    if (!m || FAILED(m->CreateJob(name.c_str(), BG_JOB_TYPE_DOWNLOAD, &g, &job)))
    {
        LOGE("system_download: BITS is not available");
        return 0;
    }
    if (FAILED(job->AddFile(widen(d.url).c_str(), widen(path).c_str())))
    {
        LOGE("system_download: BITS refused %s", d.url.c_str());
        job->Cancel();
        return 0;
    }
    if (!d.headers.empty())
    {
        ComPtr<IBackgroundCopyJobHttpOptions> http;
        if (SUCCEEDED(job.As(&http)))
        {
            std::wstring h;
            for (const auto& kv : d.headers)
                h += widen(kv.first) + L": " + widen(kv.second) + L"\r\n";
            http->SetCustomHeaders(h.c_str());
        }
    }
    if (d.unmetered_only)
    {
        ComPtr<IBackgroundCopyJob5> j5;
        if (SUCCEEDED(job.As(&j5)))
        {
            BITS_JOB_PROPERTY_VALUE v;
            v.Dword = BITS_COST_STATE_UNRESTRICTED;
            j5->SetProperty(BITS_JOB_PROPERTY_ID_COST_FLAGS, v);
        }
    }
    job->SetPriority(BG_JOB_PRIORITY_FOREGROUND);
    job->SetNotifyFlags(BG_NOTIFY_JOB_TRANSFERRED | BG_NOTIFY_JOB_ERROR);
    ComPtr<IBackgroundCopyJob2> j2;
    const std::string gs = guid_string(g);
    if (SUCCEEDED(job.As(&j2)))
    {
        const std::wstring exe  = exe_path();
        const std::wstring args = L"\"" + exe + L"\" --dil-download-done " + widen(gs);
        j2->SetNotifyCmdLine(exe.c_str(), args.c_str());
    }

    // The record goes down before the job starts, both under the lock: a small
    // file can be through before this is written, and the process BITS then
    // starts (--dil-download-done) finds no record of it -- its on-done task
    // never runs. That process waits on this lock.
    BitsLock hold;
    std::vector<Record> rs = read_records();
    int64_t id = 1;
    for (const Record& r : rs)
        if (r.id >= id)
            id = r.id + 1;
    Record r;
    r.id      = id;
    r.guid    = gs;
    r.path    = path;
    r.on_done = d.on_done_task;
    rs.push_back(r);
    write_records(rs);
    if (FAILED(job->Resume()))
    {
        LOGE("system_download: BITS would not start %s", d.url.c_str());
        job->Cancel();
        rs.pop_back();
        write_records(rs);
        return 0;
    }
    LOGI("BITS job %s is download #%lld", gs.c_str(), (long long)id);
    return id;
}

DownloadStatus system_status(int64_t id)
{
    BitsLock hold;
    std::vector<Record> rs = read_records();
    for (Record& r : rs)
        if (r.id == id)
        {
            bool changed = false;
            const DownloadStatus s = settle(r, changed);
            if (changed)
                write_records(rs);
            return s;
        }
    DownloadStatus none;
    none.id = id;
    return none;
}

void system_cancel(int64_t id)
{
    BitsLock hold;
    std::vector<Record> rs = read_records();
    for (Record& r : rs)
        if (r.id == id && !r.final_state)
        {
            ComPtr<IBackgroundCopyManager> m = bits();
            GUID                           g{};
            ComPtr<IBackgroundCopyJob>     job;
            if (m && parse_guid(r.guid, g) && SUCCEEDED(m->GetJob(g, &job)))
                job->Cancel();
            r.final_state = (int)DownloadState::Failed;
        }
    write_records(rs);
}

} // namespace backend

//-----------------------------------------------------------------------------
// The host's command lines
//-----------------------------------------------------------------------------

namespace win32 {

bool register_exec(const std::string& tag, const std::string& args, int64_t at_unix_ms, bool wake,
                   const std::string& description)
{
    Exec e;
    e.tag         = tag;
    e.args        = args;
    e.description = description;
    e.start       = boundary_at(at_unix_ms);
    e.wake        = wake;
    e.unlimited   = true;
    e.run_now     = at_unix_ms <= now_unix_ms() + 2000;
    if (!register_definition(e))
        return false;
    LOGI("scheduled '%s' at %lld", tag.c_str(), (long long)at_unix_ms);
    return true;
}

void delete_exec(const std::string& tag) { delete_task(tag); }

bool exec_exists(const std::string& tag) { return task_exists(tag); }

int run_task_command(const std::string& name, const std::string& data_base64, const std::string& tag, bool once)
{
    const Result r = run(name, dil::base64_decode(data_base64));
    if (once && !tag.empty())
    {
        // A one-shot that ran is not scheduled any more; its retry task (if this
        // was one) goes too.
        delete_task(tag);
    }
    if (r == Result::Retry)
    {
        Request again;
        again.task      = name;
        again.data      = dil::base64_decode(data_base64);
        again.delay_ms  = 5 * 60 * 1000;
        again.network   = true;
        std::string base = tag.empty() ? name : tag;
        if (base.size() > 6 && base.compare(base.size() - 6, 6, " retry") == 0)
            base.resize(base.size() - 6);
        register_task(again, base + " retry");
        return 1;
    }
    return r == Result::Failure ? 2 : 0;
}

int download_done_command(const std::string& guid)
{
    Record done;
    bool   found = false, ok = false;
    {
        BitsLock hold;
        std::vector<Record> rs = read_records();
        for (Record& r : rs)
            if (dil::ascii::equal_nocase(r.guid.c_str(), guid.c_str()))
            {
                bool changed = false;
                const DownloadStatus s = settle(r, changed);
                if (changed)
                    write_records(rs);
                ok    = s.state == DownloadState::Done;
                found = s.state == DownloadState::Done || s.state == DownloadState::Failed;
                done  = r;
                break;
            }
    }
    if (found)
        run_done_task(done, ok);
    return found ? 0 : 2;
}

} // namespace win32
} // namespace work
} // namespace dil
