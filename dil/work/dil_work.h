// dil::work -- work that outlives the app's process: tasks the system runs
// later, and downloads.
//
// A task is a C++ function the app registers under a name, at load time:
//
//     DIL_TASK("sync", [](dil::work::Task& t) {
//         const auto r = dil::net::send(dil::net::Request(dil::net::Method::Get, url));
//         if (!r.ok()) return dil::work::Result::Retry;
//         save(r.body);
//         return dil::work::Result::Success;
//     });
//
// and schedules by name, from C++ or a .dil handler (Work.schedule):
//
//     dil::work::Request q;
//     q.task      = "sync";
//     q.period_ms = 3600000;     // hourly
//     q.network   = true;
//     dil::work::schedule(q);
//
// The system runs it when it falls due and its conditions hold -- with the
// app open, in the background, or with its process long gone (a new one is
// started with no screen in it). A task therefore touches no screen: it has
// the files, the settings file, dil::net, dil::sql, dil::json and
// dil::notify; to hand something to a screen that may be up, dil::post().
//
// Android: JobScheduler, and a JobService (in classes.dex) that loads
// libmain.so and calls the task on a thread of its own. dil_app(...
// BACKGROUND_WORK) puts it there and in the manifest, with
// RECEIVE_BOOT_COMPLETED so a persisted task survives a reboot. A run has about
// ten minutes before the system stops it (Task::stopped(); the task comes back
// later if it answers Retry).
//
// Windows: a Task Scheduler task per request, under \DIL\<app id>\, that starts
// the exe as `--dil-task <name>`: no window, the task, and out.
//
// Downloads: system_download() hands a URL to the system's own downloader
// (DownloadManager, BITS), which keeps at it with the app closed, shows its own
// progress, and can start a task when it is done; download() runs dil::net in a
// task, for what needs the app's own headers, pins or resume, with a
// notification of its own when NOTIFICATIONS is on. dil_app(... DOWNLOADS).
//
// Without the flags, and in the preview, schedule() and the downloads answer
// false/0 and say why in the log; run() still runs a task in-process, which is
// how a test calls one.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace dil {
namespace work {

enum class Result : uint8_t
{
    Success,
    Retry,     // not now: the system tries again later, backing off
    Failure,   // do not try again (a periodic one still comes round next period)
    Pending,   // still going: the task calls Task::finish() when it is done
};

class Task
{
public:
    const std::string& name() const { return name_; }
    const std::string& data() const { return data_; }

    // The system wants it to end -- its time is up, or a condition stopped
    // holding. Finish soon (Retry, to be run again); it gets a few seconds.
    bool stopped() const;

    // Called, on the thread that runs the task, when stopped() becomes true:
    // the place to cancel a request in flight. Set from the task function.
    void on_stop(std::function<void()> fn);

    // For a task that answered Pending: done, from any thread. Only the
    // first call counts.
    void finish(Result r);

    // For the runner.
    Task(std::string name, std::string data);
    ~Task();
    struct Impl;
    Impl* impl() const { return impl_; }

private:
    std::string name_;
    std::string data_;
    Impl*       impl_ = nullptr;
    Task(const Task&)            = delete;
    Task& operator=(const Task&) = delete;
};

using TaskFn = Result (*)(Task& task);

// Registers a task under `name`, from a static initializer (DIL_TASK), before
// anything runs. At most 64 names. Returns true, for the initializer to hold.
bool register_task(const char* name, TaskFn fn);

#define DIL_TASK_CAT2(a, b) a##b
#define DIL_TASK_CAT(a, b)  DIL_TASK_CAT2(a, b)
// DIL_TASK("sync", fn): fn is a function or a captureless lambda taking Task&
// and answering Result. At namespace scope in any of the app's .cpp files.
#define DIL_TASK(name, fn) \
    static const bool DIL_TASK_CAT(dil_task_registered_, __LINE__) = ::dil::work::register_task(name, fn)

//-----------------------------------------------------------------------------
// Scheduling
//-----------------------------------------------------------------------------

struct Request
{
    std::string task;    // a registered name
    std::string data;    // handed to it as Task::data(); a few KB at most

    // Its identity: scheduling another under the same tag replaces it.
    // Empty is the task's name, so a task scheduled twice is scheduled once.
    std::string tag;

    int64_t delay_ms  = 0;   // not before this much from now
    int64_t period_ms = 0;   // again every this long; Android's floor is 15 minutes

    bool network   = false;  // only with a network
    bool unmetered = false;  // ... that is not metered (implies network)
    bool charging  = false;
    bool idle      = false;  // only while the device is idle (Android; Windows: the user is away)

    bool persisted = true;   // survives a reboot

    // Android: run when any of these content:// URIs changes -- a photo taken
    // is "content://media/external/images/media" (dil::media::watch_uris()).
    // JobScheduler's content trigger: the run comes once, `content_delay_ms`
    // after the changes stop (and at most `content_max_delay_ms` after the
    // first), and the task schedules itself again to keep watching. Such a
    // request is neither periodic nor persisted (Android refuses both), so a
    // periodic request beside it is what survives a reboot. Elsewhere the
    // URIs are ignored and the request is an ordinary one.
    std::vector<std::string> content_uris;
    bool    content_descendants  = true;   // changes under a URI count too
    int64_t content_delay_ms     = 0;      // 0 = the system's default
    int64_t content_max_delay_ms = 0;      // 0 = none
};

// False when the platform has no scheduler for the app (no BACKGROUND_WORK,
// the preview) or refused it; the log says which.
bool schedule(const Request& r);

// Takes a scheduled one out, by tag (or task name). Harmless when there is none.
void cancel(const std::string& tag);

// Whether one is scheduled under the tag.
bool scheduled(const std::string& tag);

// Runs a registered task now, on the calling thread, pumping DIL's frame tasks
// while it is Pending so dil::net answers it. What the platform's runner calls;
// also what a test or a "sync now" button uses. `stop`, when given, is watched
// for the system wanting it to end. Failure for a name nobody registered.
Result run(const std::string& task, const std::string& data, const volatile bool* stop = nullptr);

//-----------------------------------------------------------------------------
// Downloads
//-----------------------------------------------------------------------------

enum class DownloadState : uint8_t
{
    Unknown,    // no such id
    Queued,
    Running,
    Paused,     // waiting for a network, or retrying
    Done,
    Failed,
};

struct DownloadStatus
{
    int64_t       id = 0;
    DownloadState state = DownloadState::Unknown;
    int64_t       received = 0;
    int64_t       total    = -1;   // -1 when the server did not say
    std::string   path;            // where the file is (or will be)
    std::string   error;           // why, when Failed
};

// The system's downloader. `path` is where the file ends up:
//   Android  relative: under the app's external files dir (no permission
//            needed); "Download/<name>" puts it in the public Downloads folder
//   Windows  relative: under dil::platform::files_dir(); or absolute
struct SystemDownload
{
    std::string url;
    std::string path;
    std::string title;          // on the system's progress notification
    std::vector<std::pair<std::string, std::string>> headers;
    bool        unmetered_only = false;
    bool        show_progress  = true;    // Android: the system's own notification
    // A task to run when it finishes, even if the app is closed then; its data
    // is "<id>\n<done|failed>\n<path>".
    std::string on_done_task;
};

// Its id (> 0), or 0 when it could not be queued.
int64_t system_download(const SystemDownload& d);

// Downloads through dil::net, in a task (the built-in "dil.download"): the
// app's own headers, cookies-free, TLS pins, a resume from where a stopped run
// left off (Range), and a notification with a bar while it runs when the app
// has NOTIFICATIONS.
struct Download
{
    std::string url;
    std::string path;           // absolute, or relative to dil::platform::files_dir()
    std::string title;          // the notification's; empty: none
    std::vector<std::pair<std::string, std::string>> headers;
    std::vector<std::string> pins;   // "sha256/..." as dil::net::Tls::pins
    bool        unmetered_only = false;
    std::string on_done_task;   // as SystemDownload's
};

// Its id (> 0), or 0 when it could not be scheduled.
int64_t download(const Download& d);

// Either kind, by id. Any thread; reads what the system (or the task) last
// said.
DownloadStatus download_status(int64_t id);

// Stops one and removes its partial file.
void cancel_download(int64_t id);

// Called on the frame thread when a download the app started reaches Done or
// Failed while the app runs -- or on the first frame after, for one that
// finished while it was away. Setting it starts a once-a-second look while any
// is outstanding.
void set_download_hook(void (*hook)(const DownloadStatus& s));

//-----------------------------------------------------------------------------
// What the .dil builtins compile to (Work.*)
//-----------------------------------------------------------------------------

// A delay (period 0) or a period (delay 0), in milliseconds; tag = task name.
bool   schedule_simple(const std::string& task, const std::string& data, double delay_ms, double period_ms);
// The id as an int, which is what a .dil keeps it in (its `real` is a float,
// which holds no id exactly): dil::work's own ids are numbered to fit one,
// and a system downloader's are small. One that somehow did not fit is
// answered as 0, "not started", rather than as some other download's id.
int download_simple(const std::string& url, const std::string& path, const std::string& title);
int system_download_simple(const std::string& url, const std::string& path, const std::string& title);

} // namespace work
} // namespace dil
