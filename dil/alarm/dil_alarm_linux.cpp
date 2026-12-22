// dil::alarm on Linux (D92 stage 4): as on Windows, an alarm is a record in
// <files>/dil_alarm/<id>.txt (dil_alarm_record.h) and something that starts the
// program with --dil-alarm <id> at its time -- here a systemd user timer
// (dil_work_linux's register_exec), which does not wake a sleeping machine. That
// launch puts the alarm's notification up (critical, its buttons heard as
// ActionInvoked) and hands the alarm to the instance running (dil_notify_linux's
// Fire); with none, it is the app, its window hidden until a tap shows it, and it
// quits when the ring is over.
//
// rdil: rdil-alarm's linux.rs.

#include "dil/alarm/dil_alarm_backend.h"
#include "dil/alarm/dil_alarm_linux.h"
#include "dil/alarm/dil_alarm_record.h"

#include "dil/notify/dil_notify_linux.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_app_window.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_signal.h"
#include "dil/support/linux/dil_user_timers.h"
#include "dil/work/dil_work.h"
#include "dil/work/dil_work_linux.h"

#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#define LOGE(...) ::dil::log_error("dil.alarm", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.alarm", __VA_ARGS__)

namespace dil {
namespace alarm {
namespace {

using record::parse;
using record::serialize;

std::string tag_of(int id) { return "alarm " + std::to_string(id); }
std::string records_dir() { return dil::platform::files_dir() + "/dil_alarm"; }
std::string record_path(int id) { return records_dir() + "/" + std::to_string(id) + ".txt"; }

bool read_file(const std::string& path, std::string& out)
{
    out.clear();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char   buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        out.append(buf, n);
    fclose(f);
    return true;
}

bool write_file(const std::string& path, const std::string& text)
{
    mkdir(records_dir().c_str(), 0700);
    const std::string tmp = path + ".tmp";
    FILE*             f   = fopen(tmp.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    return ok && rename(tmp.c_str(), path.c_str()) == 0;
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
    if (DIR* d = opendir(records_dir().c_str()))
    {
        while (dirent* e = readdir(d))
            if (const int id = atoi(e->d_name))
                out.push_back(id);
        closedir(d);
    }
    return out;
}

void remove_notification(int id) { dil::notify::linux_notify::close_kind("alarm", id); }

void show(const Alarm& a)
{
    dil::notify::linux_notify::Out o;
    o.id   = a.id;
    o.kind = "alarm";
    o.title = a.title.empty() ? std::string("Alarm") : a.title;
    o.body    = a.body;
    o.payload = a.payload;
    for (size_t i = 0; i < a.actions.size() && i < 3; ++i)
        o.actions.emplace_back(a.actions[i].id, a.actions[i].label);
    o.urgency  = 2;
    o.silent   = true;   // the app's task rings
    o.resident = true;
    dil::notify::linux_notify::show_out(o);
}

void quit_if_hidden()
{
    if (dil::app_window::start_hidden() && !dil::app_window::shown())
        dil::app_window::quit();
}

// The ring in this process: the hooks told, the task on a thread of its own; when
// it is over, a launch with no window shown quits.
void start_in_app(int id)
{
    Alarm a;
    if (!load(id, a))
    {
        LOGE("alarm %d: no record; nothing to ring", id);
        remove_notification(id);
        quit_if_hidden();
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
        dil::post([] { quit_if_hidden(); });
    }).detach();
}

// The instance's ring for a launch's Fire: the notification is put up here, so that
// its buttons reach this process.
void fire_here(int id)
{
    Alarm a;
    if (load(id, a))
        show(a);
    start_in_app(id);
}

void acted(int id, const std::string& action, const std::string& payload)
{
    Acted x;
    x.id      = id;
    x.action  = action;
    x.payload = payload;
    deliver_acted(x);
}

} // namespace

namespace linux_alarm {

void install()
{
    dil::notify::linux_notify::set_act_hook(&acted);
    dil::notify::linux_notify::set_fire_hook(&fire_here);
}

bool launch(int id)
{
    install();
    Alarm a;
    if (!load(id, a))
    {
        LOGI("alarm %d: no record (cancelled meanwhile); nothing to do", id);
        return true;
    }
    if (dil::notify::linux_notify::hand_to_instance("Fire", id))
    {
        LOGI("alarm %d: handed to the running instance", id);
        return true;
    }
    LOGI("alarm %d: no instance running; this launch rings it", id);
    dil::notify::linux_notify::start();
    show(a);
    dil::app_window::set_start_hidden(true);
    dil::post([id] { start_in_app(id); });
    return false;
}

} // namespace linux_alarm

namespace backend {

#if DIL_FEATURE_ALARMS
bool available() { return dil::linux_timers::available(); }
#else
// The host has no --dil-alarm entry without dil_app(... ALARMS): nothing would
// ring. The front says so and the app falls back.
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
    if (read_file(record_path(a.id), have) && have == text && dil::work::linux_work::exec_exists(tag_of(a.id)))
        return true;   // the same alarm again: nothing to redo
    if (!write_file(record_path(a.id), text))
    {
        LOGE("set: cannot write %s", record_path(a.id).c_str());
        return false;
    }
    if (!dil::work::linux_work::register_exec(tag_of(a.id), { "--dil-alarm", std::to_string(a.id), "--log" },
                                              a.at_unix_ms,
                                              "dil::alarm " + std::to_string(a.id) + " of " + dil::platform::app_id()))
    {
        unlink(record_path(a.id).c_str());
        return false;
    }
    LOGI("set %d at %lld (%s)", a.id, (long long)a.at_unix_ms, a.payload.c_str());
    return true;
}

void cancel(int id)
{
    dil::work::linux_work::delete_exec(tag_of(id));
    unlink(record_path(id).c_str());
    remove_notification(id);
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
void dismiss_notification(int id) { remove_notification(id); }

} // namespace backend
} // namespace alarm
} // namespace dil
