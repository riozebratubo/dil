// dil::work -- the task registry, the runner, and scheduling's front. See
// dil_work.h; the platforms are behind dil_work_backend.h, the downloads in
// dil_work_download.cpp.

#include "dil/work/dil_work.h"
#include "dil/work/dil_work_backend.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#define LOGE(...) ::dil::log_error("dil.work", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.work", __VA_ARGS__)

namespace dil {
namespace work {

//-----------------------------------------------------------------------------
// The registry
//-----------------------------------------------------------------------------
//
// Filled by static initializers, in whatever order the linker put them, so it
// must exist before any of them runs: plain arrays, zero-initialized, no
// constructor.

namespace {

constexpr int kMaxTasks = 64;

struct Entry
{
    const char* name;
    TaskFn      fn;
};
Entry g_tasks[kMaxTasks];
int   g_task_count;

TaskFn find(const std::string& name)
{
    for (int i = 0; i < g_task_count; ++i)
        if (name == g_tasks[i].name)
            return g_tasks[i].fn;
    return nullptr;
}

} // namespace

bool register_task(const char* name, TaskFn fn)
{
    if (!name || !fn)
        return false;
    for (int i = 0; i < g_task_count; ++i)
        if (strcmp(g_tasks[i].name, name) == 0)
        {
            g_tasks[i].fn = fn;   // the last one wins, as a redefinition would
            return true;
        }
    if (g_task_count >= kMaxTasks)
        return false;   // no log: this may run before the log is up
    g_tasks[g_task_count++] = Entry{ name, fn };
    return true;
}

//-----------------------------------------------------------------------------
// Task
//-----------------------------------------------------------------------------

struct Task::Impl
{
    std::atomic<bool>     finished{ false };
    std::atomic<int>      result{ -1 };   // -1 until finish(); then a Result
    const volatile bool*  stop = nullptr;
    std::atomic<bool>     stop_seen{ false };
    std::function<void()> on_stop;
};

namespace {
// The runner's sleep: woken by a finish(), by dil::wake_host() in a process
// with no host (the runner installs itself as the wake hook there), or after
// kPumpMs regardless.
std::mutex              g_run_lock;
std::condition_variable g_run_cv;
constexpr int           kPumpMs = 20;

void runner_wake() { g_run_cv.notify_all(); }
} // namespace

Task::Task(std::string name, std::string data)
    : name_(std::move(name))
    , data_(std::move(data))
    , impl_(new Impl)
{
}

Task::~Task() { delete impl_; }

bool Task::stopped() const
{
    return impl_->stop_seen.load(std::memory_order_acquire) || (impl_->stop && *impl_->stop);
}

void Task::on_stop(std::function<void()> fn) { impl_->on_stop = std::move(fn); }

void Task::finish(Result r)
{
    if (r == Result::Pending)
        r = Result::Success;
    // The result settles first and `finished` is raised after it, so the
    // runner -- which leaves its loop the moment it sees `finished` -- can
    // never catch the default in between and call a Retry a Success. The CAS
    // on the result is also what makes only the first call count.
    int none = -1;
    if (!impl_->result.compare_exchange_strong(none, (int)r, std::memory_order_release,
                                               std::memory_order_relaxed))
        return;
    impl_->finished.store(true, std::memory_order_release);
    runner_wake();
}

//-----------------------------------------------------------------------------
// The runner
//-----------------------------------------------------------------------------

Result run(const std::string& name, const std::string& data, const volatile bool* stop)
{
    const TaskFn fn = find(name);
    if (!fn)
    {
        LOGE("no task named '%s' in this build (DIL_TASK)", name.c_str());
        return Result::Failure;
    }

    // On the heap: a task abandoned after a stop it ignored keeps its object,
    // since whatever it left in flight may still name it.
    Task* const t = new Task(name, data);
    t->impl()->stop = stop;
    LOGI("task '%s' starts", name.c_str());

    Result r = fn(*t);
    if (r != Result::Pending)
    {
        delete t;
        LOGI("task '%s' done (%d)", name.c_str(), (int)r);
        return r;
    }

    // A process with no host (a job's own): make dil::wake_host() wake this
    // loop, so a dil::net answer is taken at once rather than at the next tick.
    if (!dil::host_wakes())
        dil::set_wake_hook(&runner_wake);

    using clock = std::chrono::steady_clock;
    clock::time_point give_up{};
    while (!t->impl()->finished.load(std::memory_order_acquire))
    {
        // While a host draws frames it runs the frame tasks itself -- a job in
        // the process of an app that is on screen -- and the task's callbacks
        // come on its frame thread.
        if (!dil::host_pumping())
            dil::run_frame_tasks();

        if (stop && *stop && !t->impl()->stop_seen.exchange(true))
        {
            LOGI("task '%s' asked to stop", name.c_str());
            if (t->impl()->on_stop)
                t->impl()->on_stop();
            give_up = clock::now() + std::chrono::seconds(5);
        }
        if (give_up != clock::time_point{} && clock::now() > give_up)
        {
            LOGE("task '%s' did not finish after being stopped; left running", name.c_str());
            return Result::Retry;   // `t` is leaked on purpose (see above)
        }

        std::unique_lock<std::mutex> hold(g_run_lock);
        g_run_cv.wait_for(hold, std::chrono::milliseconds(kPumpMs));
    }
    r = (Result)t->impl()->result.load(std::memory_order_acquire);
    delete t;
    LOGI("task '%s' done (%d)", name.c_str(), (int)r);
    return r;
}

//-----------------------------------------------------------------------------
// Scheduling
//-----------------------------------------------------------------------------

bool schedule(const Request& r)
{
    if (r.task.empty())
    {
        LOGE("schedule: no task named");
        return false;
    }
    if (!find(r.task))
    {
        LOGE("schedule: no task named '%s' in this build (DIL_TASK)", r.task.c_str());
        return false;
    }
    const char* why = backend::unavailable_reason();
    if (why && *why)
    {
        LOGE("schedule '%s': %s", r.task.c_str(), why);
        return false;
    }
    return backend::schedule(r, r.tag.empty() ? r.task : r.tag);
}

// A .dil's real as whole milliseconds: the plain cast is undefined for NaN
// and past int64's range (an Infinity a division by zero made). NaN is 0, the
// rest clamped (review 2026-11-04h).
static int64_t whole_ms(double v)
{
    if (!(v == v))
        return 0;
    if (v >= 9.2e18)
        return (int64_t)9.2e18;
    if (v <= -9.2e18)
        return -(int64_t)9.2e18;
    return (int64_t)v;
}

bool schedule_simple(const std::string& task, const std::string& data, double delay_ms, double period_ms)
{
    Request r;
    r.task      = task;
    r.data      = data;
    r.delay_ms  = whole_ms(delay_ms);
    r.period_ms = whole_ms(period_ms);
    return schedule(r);
}

void cancel(const std::string& tag) { backend::cancel(tag); }

bool scheduled(const std::string& tag) { return backend::scheduled(tag); }

//-----------------------------------------------------------------------------
// Files
//-----------------------------------------------------------------------------

namespace detail {

std::string state_dir()
{
    const std::string files = dil::platform::files_dir();
    if (files.empty())
        return files;
#ifdef _WIN32
    const std::string dir = files + "\\dil_work";
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, dir.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n : 0, L'\0');
    if (n > 0)
    {
        ::MultiByteToWideChar(CP_UTF8, 0, dir.c_str(), -1, &w[0], n);
        ::CreateDirectoryW(w.c_str(), nullptr);
    }
#else
    const std::string dir = files + "/dil_work";
    ::mkdir(dir.c_str(), 0700);
#endif
    return dir;
}

} // namespace detail
} // namespace work
} // namespace dil
