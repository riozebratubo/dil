// dil::alarm on iOS (D92 stage 4, the user's pick; DIL only): AlarmKit on iOS 26 and
// later (dil_alarmkit.swift: a real alarm through silent mode and Focus, Stop and the
// alarm's first action as its buttons), else a time-sensitive notification with the
// default sound at the time (dil_notify_apple.mm's schedule_alarm), its actions as
// buttons. Nothing of the app runs at the alarm's time on iOS: the app's task (Alarm::task)
// is not run; the fired hook hears an alarm that rings while the app is in front
// (AlarmKit's updates), the action hook a button.
//
// The record (dil_alarm_record.h, <files>/dil_alarm/<id>.txt) is kept so a button's
// payload is the alarm's, and cancel_all() finds them.

#include "dil/alarm/dil_alarm_backend.h"
#include "dil/alarm/dil_alarm_record.h"

#include "dil/notify/dil_notify_apple.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_signal.h"

#import <Foundation/Foundation.h>

#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#define LOGE(...) ::dil::log_error("dil.alarm", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.alarm", __VA_ARGS__)

// dil_alarmkit.swift's, linked only into an app with ALARMS.
#if DIL_FEATURE_ALARMS
extern "C" bool dil_alarmkit_available(void);
extern "C" bool dil_alarmkit_schedule(int32_t id, double at, const char* title, const char* action_id,
                                      const char* action_label);
extern "C" void dil_alarmkit_cancel(int32_t id);
#else
static bool dil_alarmkit_available(void) { return false; }
static bool dil_alarmkit_schedule(int32_t, double, const char*, const char*, const char*) { return false; }
static void dil_alarmkit_cancel(int32_t) {}
#endif

namespace dil {
namespace alarm {
namespace {

using record::parse;
using record::serialize;

std::string records_dir() { return dil::platform::files_dir() + "/dil_alarm"; }
std::string record_path(int id) { return records_dir() + "/" + std::to_string(id) + ".txt"; }

bool load(int id, Alarm& a)
{
    FILE* f = fopen(record_path(id).c_str(), "rb");
    if (!f)
        return false;
    std::string text;
    char        buf[4096];
    size_t      n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        text.append(buf, n);
    fclose(f);
    if (!parse(text, a))
        return false;
    a.id = id;
    return true;
}

void acted(int id, const std::string& action, const std::string& payload)
{
    Acted x;
    x.id      = id;
    x.action  = action;
    x.payload = payload;
    deliver_acted(x);
}

// Asked each time: the first answer may still be on its way (dil_alarmkit.swift).
bool kit() { return dil_alarmkit_available(); }

} // namespace

namespace backend {

#if DIL_FEATURE_ALARMS
bool available() { return true; }
#else
bool available() { return false; }
#endif

bool set(const Alarm& a)
{
    if (a.id == 0 || a.task.empty())
    {
        LOGE("set: an id and a task are needed");
        return false;
    }
    mkdir(records_dir().c_str(), 0700);
    if (FILE* f = fopen(record_path(a.id).c_str(), "wb"))
    {
        const std::string text = serialize(a);
        fwrite(text.data(), 1, text.size(), f);
        fclose(f);
    }
    dil::notify::apple::set_act_hook(&acted);
    const std::string title = a.title.empty() ? std::string("Alarm") : a.title;
    if (kit())
    {
        if (a.actions.size() > 1)
            LOGI("alarm %d: AlarmKit shows Stop and one action: '%s' (the rest are not shown)", a.id,
                 a.actions[0].label.c_str());
        const bool ok = dil_alarmkit_schedule(a.id, (double)a.at_unix_ms / 1000.0, title.c_str(),
                                              a.actions.empty() ? nullptr : a.actions[0].id.c_str(),
                                              a.actions.empty() ? nullptr : a.actions[0].label.c_str());
        if (ok)
        {
            LOGI("set %d at %lld through AlarmKit (%s)", a.id, (long long)a.at_unix_ms, a.payload.c_str());
            return true;
        }
    }
    std::vector<std::pair<std::string, std::string>> actions;
    for (size_t i = 0; i < a.actions.size() && i < 3; ++i)
        actions.emplace_back(a.actions[i].id, a.actions[i].label);
    dil::notify::apple::schedule_alarm(a.id, a.at_unix_ms, title, a.body, a.payload, actions);
    LOGI("set %d at %lld as a notification (%s)", a.id, (long long)a.at_unix_ms, a.payload.c_str());
    return true;
}

void cancel(int id)
{
    if (kit())
        dil_alarmkit_cancel(id);
    dil::notify::apple::remove_alarm(id);
    unlink(record_path(id).c_str());
    LOGI("cancel %d", id);
}

void cancel_all()
{
    if (DIR* d = opendir(records_dir().c_str()))
    {
        std::vector<int> ids;
        while (dirent* e = readdir(d))
            if (const int id = atoi(e->d_name))
                ids.push_back(id);
        closedir(d);
        for (int id : ids)
            cancel(id);
    }
}

bool can_use_full_screen() { return true; }
void open_full_screen_settings() {}
void show_over_lock_screen(bool) {}
void dismiss_notification(int id) { dil::notify::apple::remove_alarm(id); }

} // namespace backend
} // namespace alarm
} // namespace dil

// dil_alarmkit.swift's callbacks: an alarm of ours alerting while the app runs; the
// secondary button pressed (its intent runs in the app).
extern "C" void dil_alarm_ios_fired(int32_t id)
{
    dil::post([id] {
        dil::alarm::Alarm a;
        dil::alarm::Fired f;
        f.id      = id;
        f.payload = dil::alarm::load(id, a) ? a.payload : std::string();
        dil::alarm::deliver_fired(f);
    });
}

extern "C" void dil_alarm_ios_acted(int32_t id, const char* action)
{
    const std::string act = action ? action : "";
    dil::post([id, act] {
        dil::alarm::Alarm a;
        dil::alarm::acted(id, act, dil::alarm::load(id, a) ? a.payload : std::string());
    });
}
