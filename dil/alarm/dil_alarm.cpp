// dil::alarm -- the front every platform shares: the hooks, their queues, and
// the fallback when there is no backend. See dil_alarm.h.

#include "dil/alarm/dil_alarm.h"
#include "dil/alarm/dil_alarm_backend.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_log.h"

#include <mutex>
#include <vector>

#define LOGI(...) ::dil::log_info("dil.alarm", __VA_ARGS__)

namespace dil {
namespace alarm {
namespace {

std::mutex         g_lock;
std::vector<Fired> g_fired;
std::vector<Acted> g_acted;
void (*g_fired_hook)(const Fired&) = nullptr;
void (*g_acted_hook)(const Acted&) = nullptr;

// Frame thread (or a headless runner's pump): hands what is queued to the
// hooks, if there are any yet.
void drain()
{
    std::vector<Fired> fired;
    std::vector<Acted> acted;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        if (g_fired_hook)
            fired.swap(g_fired);
        if (g_acted_hook)
            acted.swap(g_acted);
    }
    for (const Fired& f : fired)
        g_fired_hook(f);
    for (const Acted& a : acted)
        g_acted_hook(a);
    if (!fired.empty() || !acted.empty())
        dil::want_next_frame();
}

} // namespace

bool set(const Alarm& a)
{
    if (!backend::available())
    {
        LOGI("set: no alarm clock in this build (dil_app(... ALARMS)); the app's own fallback applies");
        return false;
    }
    return backend::set(a);
}

void cancel(int id)
{
    if (backend::available())
        backend::cancel(id);
}

void cancel_all()
{
    if (backend::available())
        backend::cancel_all();
}

bool can_use_full_screen() { return !backend::available() || backend::can_use_full_screen(); }

void open_full_screen_settings()
{
    if (backend::available())
        backend::open_full_screen_settings();
}

void show_over_lock_screen(bool on)
{
    if (backend::available())
        backend::show_over_lock_screen(on);
}

void dismiss_notification(int id)
{
    if (backend::available())
        backend::dismiss_notification(id);
}

void set_fired_hook(void (*hook)(const Fired& f))
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_fired_hook = hook;
    }
    dil::after(0, [] { drain(); });
}

void set_action_hook(void (*hook)(const Acted& a))
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_acted_hook = hook;
    }
    dil::after(0, [] { drain(); });
}

void deliver_fired(const Fired& f)
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_fired.push_back(f);
    }
    dil::post([] { drain(); });
}

void deliver_acted(const Acted& a)
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_acted.push_back(a);
    }
    dil::post([] { drain(); });
}

} // namespace alarm
} // namespace dil
