// dil::work on Linux (D92 stage 4): a systemd user timer per request
// (dil_user_timers), as Task Scheduler is on Windows. A request for the mains only
// is the service's ConditionACPower; one for a network is looked at when it runs
// (systemd has no such condition): with none it is a retry. `idle` is not kept: the
// user manager has no idle trigger. No system downloader: download() runs one in
// the app.
//
// rdil: rdil-work's linux.rs.

#include "dil/work/dil_work_backend.h"
#include "dil/work/dil_work_linux.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/linux/dil_user_timers.h"

#include <chrono>
#include <fstream>
#include <sstream>
#include <string>

#define LOGE(...) ::dil::log_error("dil.work", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.work", __VA_ARGS__)

namespace dil {
namespace work {
namespace {

std::string app_id()
{
    const std::string id = dil::platform::app_id();
    return id.empty() ? std::string("app") : id;
}

int64_t now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

bool register_task(const Request& r, const std::string& tag)
{
    linux_timers::Start s;
    s.tag  = tag;
    s.argv = { linux_timers::program(), "--dil-task", r.task, "--dil-task-data", dil::base64_encode(r.data),
               "--dil-task-tag", tag };
    if (r.period_ms <= 0)
        s.argv.push_back("--dil-task-once");
    if (r.network || r.unmetered)
        s.argv.push_back("--dil-task-net");
    s.at_unix_ms  = now_ms() + (r.delay_ms > 0 ? r.delay_ms : 0);
    s.period_ms   = r.period_ms > 0 ? r.period_ms : 0;
    s.on_mains    = r.charging;
    s.persisted   = r.persisted;
    s.description = "dil::work " + r.task + " (" + app_id() + ")";
    std::string err;
    if (!linux_timers::set(app_id(), s, err))
    {
        LOGE("schedule '%s': %s", tag.c_str(), err.c_str());
        return false;
    }
    return true;
}

// Whether the machine has a way out: a default route, IPv4's or IPv6's.
bool networked()
{
    std::ifstream v4("/proc/net/route");
    std::string   line;
    std::getline(v4, line);   // the heading
    while (std::getline(v4, line))
    {
        std::istringstream in(line);
        std::string        iface, dest;
        if (in >> iface >> dest && dest == "00000000")
            return true;
    }
    std::ifstream v6("/proc/net/ipv6_route");
    while (std::getline(v6, line))
    {
        while (!line.empty() && (line.back() == ' ' || line.back() == '\n'))
            line.pop_back();
        if (line.compare(0, 35, "00000000000000000000000000000000 00") == 0 &&
            !(line.size() >= 3 && line.compare(line.size() - 3, 3, " lo") == 0))
            return true;
    }
    return false;
}

} // namespace

namespace backend {

const char* unavailable_reason()
{
    static const bool there = linux_timers::available();
    return there ? nullptr : "no systemd user manager to start the app later (systemctl --user)";
}

bool schedule(const Request& r, const std::string& tag) { return register_task(r, tag); }

void cancel(const std::string& tag)
{
    linux_timers::remove(app_id(), tag);
    linux_timers::remove(app_id(), tag + " retry");
}

bool scheduled(const std::string& tag)
{
    return linux_timers::exists(app_id(), tag) || linux_timers::exists(app_id(), tag + " retry");
}

int64_t system_download(const SystemDownload&)
{
    LOGE("system_download: Linux has no system downloader; download() runs one in the app");
    return 0;
}

DownloadStatus system_status(int64_t id)
{
    DownloadStatus s;
    s.id = id;
    return s;
}

void system_cancel(int64_t) {}

} // namespace backend

namespace linux_work {

bool register_exec(const std::string& tag, const std::vector<std::string>& args, int64_t at_unix_ms,
                   const std::string& description)
{
    linux_timers::Start s;
    s.tag  = tag;
    s.argv = { linux_timers::program() };
    s.argv.insert(s.argv.end(), args.begin(), args.end());
    s.at_unix_ms  = at_unix_ms;
    s.persisted   = true;
    s.description = description;
    std::string err;
    if (!linux_timers::set(app_id(), s, err))
    {
        LOGE("register '%s': %s", tag.c_str(), err.c_str());
        return false;
    }
    return true;
}

void delete_exec(const std::string& tag) { linux_timers::remove(app_id(), tag); }
bool exec_exists(const std::string& tag) { return linux_timers::exists(app_id(), tag); }

int run_task_command(const std::string& name, const std::string& data_base64, const std::string& tag, bool once,
                     bool net)
{
    const std::string data = dil::base64_decode(data_base64);
    Result            r;
    if (net && !networked())
    {
        LOGI("task '%s': no network; later", name.c_str());
        r = Result::Retry;
    }
    else
        r = run(name, data);
    if (once && !tag.empty())
        linux_timers::remove(app_id(), tag);   // a one-shot that ran is not scheduled any more
    if (r == Result::Retry)
    {
        Request again;
        again.task     = name;
        again.data     = data;
        again.delay_ms = 5 * 60 * 1000;
        again.network  = net;
        std::string base = tag.empty() ? name : tag;
        if (base.size() > 6 && base.compare(base.size() - 6, 6, " retry") == 0)
            base.resize(base.size() - 6);
        register_task(again, base + " retry");
        return 1;
    }
    return r == Result::Failure ? 2 : 0;
}

} // namespace linux_work
} // namespace work
} // namespace dil
