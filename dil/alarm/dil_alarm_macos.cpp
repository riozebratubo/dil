// dil::alarm on the Mac (D92 stage 4): as on Windows and Linux, an alarm is a record
// in <files>/dil_alarm/<id>.txt (dil_alarm_record.h) and something that starts the
// program with --dil-alarm <id> at its time -- here a LaunchAgent
// (dil_work_macos's register_exec over dil_launch_agents), which runs a missed one
// when the Mac wakes but does not wake it. That launch hands the alarm to the
// instance running (dil_instance_port, message kFire); with none, it is the app, its
// window hidden until a tap shows it, its notification (time-sensitive, with the
// alarm's buttons: dil_notify_apple) its own, and it quits when the ring is over.
//
// rdil: rdil-alarm's macos.rs.

#include "dil/alarm/dil_alarm_backend.h"
#include "dil/alarm/dil_alarm_macos.h"
#include "dil/alarm/dil_alarm_record.h"

#include "dil/notify/dil_notify_apple.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_app_window.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_signal.h"
#include "dil/support/macos/dil_instance_port.h"
#include "dil/support/macos/dil_launch_agents.h"
#include "dil/work/dil_work.h"
#include "dil/work/dil_work_macos.h"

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

const int kFire = 1;   // the instance port's message: an alarm to ring, its id in decimal

std::string app_id()
{
    const std::string id = dil::platform::app_id();
    return id.empty() ? std::string("app") : id;
}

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

void remove_notification(int id) { dil::notify::apple::remove_alarm(id); }

void show(const Alarm& a)
{
    std::vector<std::pair<std::string, std::string>> actions;
    for (size_t i = 0; i < a.actions.size() && i < 3; ++i)
        actions.emplace_back(a.actions[i].id, a.actions[i].label);
    dil::notify::apple::post_alarm(a.id, a.title, a.body, a.payload, actions);
}

void quit_if_hidden()
{
    if (dil::app_window::start_hidden() && !dil::app_window::shown())
        dil::app_window::quit();
}

// The ring in this process: the hooks told, the task on a thread of its own; when
// it is over, a launch with no window shown quits. Its agent goes first: a
// one-shot's calendar would match again a year on.
void start_in_app(int id)
{
    dil::work::macos::delete_exec(tag_of(id));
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

// Another launch handed an alarm over (main thread): its notification put up here,
// so its buttons reach this process, and rung.
void on_message(int msgid, const std::string& data)
{
    const int id = msgid == kFire ? atoi(data.c_str()) : 0;
    if (!id)
        return;
    dil::post([id] {
        Alarm a;
        if (load(id, a))
            show(a);
        start_in_app(id);
    });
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

namespace macos_alarm {

void install()
{
    dil::notify::apple::set_act_hook(&acted);
    if (!dil::instance_port::serve(app_id(), &on_message))
        LOGI("another process answers as this app's instance: a launch hands nothing to this one");
}

bool launch(int id)
{
    dil::notify::apple::set_act_hook(&acted);
    Alarm a;
    if (!load(id, a))
    {
        LOGI("alarm %d: no record (cancelled meanwhile); nothing to do", id);
        dil::work::macos::delete_exec(tag_of(id));
        return true;
    }
    if (dil::instance_port::send(app_id(), kFire, std::to_string(id)))
    {
        LOGI("alarm %d: handed to the running instance", id);
        return true;
    }
    LOGI("alarm %d: no instance running; this launch rings it", id);
    dil::instance_port::serve(app_id(), &on_message);
    show(a);
    dil::app_window::set_start_hidden(true);
    dil::post([id] { start_in_app(id); });
    return false;
}

} // namespace macos_alarm

namespace backend {

#if DIL_FEATURE_ALARMS
bool available() { return dil::launch_agents::available(); }
#else
// The host has no --dil-alarm entry without dil_app(... ALARMS): nothing would ring.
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
    if (read_file(record_path(a.id), have) && have == text && dil::work::macos::exec_exists(tag_of(a.id)))
        return true;   // the same alarm again: nothing to redo
    if (!write_file(record_path(a.id), text))
    {
        LOGE("set: cannot write %s", record_path(a.id).c_str());
        return false;
    }
    if (!dil::work::macos::register_exec(tag_of(a.id), { "--dil-alarm", std::to_string(a.id), "--log" }, a.at_unix_ms,
                                         true))
    {
        unlink(record_path(a.id).c_str());
        return false;
    }
    LOGI("set %d at %lld (%s)", a.id, (long long)a.at_unix_ms, a.payload.c_str());
    return true;
}

void cancel(int id)
{
    dil::work::macos::delete_exec(tag_of(id));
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
