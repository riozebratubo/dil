// dil::work on the Mac (D92 stage 4): a LaunchAgent per request
// (dil_launch_agents), as Task Scheduler is on Windows and a systemd user timer on
// Linux. launchd has no condition on the mains or the network: both are looked at
// when it runs, and an unmet one is a retry. `idle` is not kept. No system
// downloader: download() runs one in the app.
//
// rdil: rdil-work's macos.rs.

#include "dil/work/dil_work_backend.h"
#include "dil/work/dil_work_macos.h"

#include "dil/net/dil_net.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/macos/dil_launch_agents.h"

#include <chrono>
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
    launch_agents::Start s;
    s.tag  = tag;
    s.argv = { launch_agents::program(), "--dil-task", r.task, "--dil-task-data", dil::base64_encode(r.data),
               "--dil-task-tag", tag };
    if (r.period_ms <= 0)
        s.argv.push_back("--dil-task-once");
    if (r.network || r.unmetered)
        s.argv.push_back("--dil-task-net");
    if (r.charging)
        s.argv.push_back("--dil-task-ac");
    s.at_unix_ms = now_ms() + (r.delay_ms > 0 ? r.delay_ms : 0);
    s.period_ms  = r.period_ms > 0 ? r.period_ms : 0;
    s.persisted  = r.persisted;
    std::string err;
    if (!launch_agents::set(app_id(), s, err))
    {
        LOGE("schedule '%s': %s", tag.c_str(), err.c_str());
        return false;
    }
    return true;
}

} // namespace

namespace backend {

const char* unavailable_reason()
{
    return launch_agents::available() ? nullptr : "no launchctl to start the app later";
}

bool schedule(const Request& r, const std::string& tag) { return register_task(r, tag); }

void cancel(const std::string& tag)
{
    launch_agents::remove(app_id(), tag);
    launch_agents::remove(app_id(), tag + " retry");
}

bool scheduled(const std::string& tag)
{
    return launch_agents::exists(app_id(), tag) || launch_agents::exists(app_id(), tag + " retry");
}

int64_t system_download(const SystemDownload&)
{
    LOGE("system_download: the Mac has no system downloader for an app; download() runs one in the app");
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

namespace macos {

bool register_exec(const std::string& tag, const std::vector<std::string>& args, int64_t at_unix_ms, bool interactive)
{
    launch_agents::Start s;
    s.tag  = tag;
    s.argv = { launch_agents::program() };
    s.argv.insert(s.argv.end(), args.begin(), args.end());
    s.at_unix_ms  = at_unix_ms;
    s.persisted   = true;
    s.interactive = interactive;
    std::string err;
    if (!launch_agents::set(app_id(), s, err))
    {
        LOGE("register '%s': %s", tag.c_str(), err.c_str());
        return false;
    }
    return true;
}

void delete_exec(const std::string& tag) { launch_agents::remove(app_id(), tag); }
bool exec_exists(const std::string& tag) { return launch_agents::exists(app_id(), tag); }

int run_task_command(const std::string& name, const std::string& data_base64, const std::string& tag, bool once,
                     bool net, bool ac)
{
    const std::string     data = dil::base64_decode(data_base64);
    Result r;
    // Asked of the platform now (status_now): this is a task's own process,
    // off any frame thread, with no watcher. Only an answer the platform gave
    // counts (`known`): a guess is "online", and the task runs.
    const dil::net::Reachability reach = net ? dil::net::status_now() : dil::net::Reachability{};
    if (net && reach.known && !reach.online)
    {
        LOGI("task '%s': no network; later", name.c_str());
        r = Result::Retry;
    }
    else if (ac && !launch_agents::on_mains())
    {
        LOGI("task '%s': on battery; later", name.c_str());
        r = Result::Retry;
    }
    else
        r = run(name, data);
    if (once && !tag.empty())
        launch_agents::remove(app_id(), tag);   // its calendar would match again next year
    if (r == Result::Retry)
    {
        Request again;
        again.task     = name;
        again.data     = data;
        again.delay_ms = 5 * 60 * 1000;
        again.network  = net;
        again.charging = ac;
        std::string base = tag.empty() ? name : tag;
        if (base.size() > 6 && base.compare(base.size() - 6, 6, " retry") == 0)
            base.resize(base.size() - 6);
        register_task(again, base + " retry");
        return 1;
    }
    return r == Result::Failure ? 2 : 0;
}

} // namespace macos
} // namespace work
} // namespace dil
