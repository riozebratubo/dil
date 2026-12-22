// dil::notify -- the front every platform shares: the tap queue and the
// fallback when there is no backend. See dil_notify.h.

#include "dil/notify/dil_notify.h"
#include "dil/notify/dil_notify_backend.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_log.h"

#include <chrono>
#include <mutex>
#include <vector>

#define LOGI(...) ::dil::log_info("dil.notify", __VA_ARGS__)

namespace dil {
namespace notify {
namespace {

std::mutex       g_lock;
std::vector<Tap> g_pending;
void (*g_hook)(const Tap&) = nullptr;
std::string      g_last_payload;
uint32_t         g_tap_count = 0;
int              g_fake_id   = 0x50000000;

// Frame thread: hands what is queued to the hook, if there is one yet.
void drain()
{
    if (!g_hook)
        return;
    std::vector<Tap> taps;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        taps.swap(g_pending);
    }
    for (const Tap& t : taps)
    {
        g_last_payload = t.payload;
        ++g_tap_count;
        // Notification.lastTap and .tapCount are platform facts a computed
        // global or a hidden component reads through dil::globals_epoch().
        dil::bump_globals_epoch();
        g_hook(t);
    }
    if (!taps.empty())
        dil::want_next_frame();
}

} // namespace

void create_channel(const Channel& c)
{
    if (backend::available())
        backend::create_channel(c);
}

int show(const Notification& n)
{
    if (backend::available())
        return backend::show(n);
    // No notifications here: say it, and put it where it can be seen.
    LOGI("notification: %s -- %s", n.title.c_str(), n.body.c_str());
    dil::toast::show(n.body.empty() ? n.title : n.title + ": " + n.body, dil::toast::Long);
    return n.id ? n.id : ++g_fake_id;
}

int schedule(const Notification& n, int64_t at_unix_ms, int64_t repeat_ms)
{
    if (!backend::available())
    {
        LOGI("schedule: no notifications in this build (dil_app(... NOTIFICATIONS))");
        return 0;
    }
    return backend::schedule(n, at_unix_ms, repeat_ms);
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

// The preview shows every notification (logged and toasted, above), and grants
// every permission (Platform.hasPermission), so it says yes here too: a screen
// that waits on Notification.permitted behaves there as on a phone that allowed it.
#if defined(DIL_PREVIEW)
static constexpr bool kShownAnyway = true;
#else
static constexpr bool kShownAnyway = false;
#endif

bool permitted() { return backend::available() ? backend::permitted() : kShownAnyway; }

void request_permission(std::function<void(bool granted)> done)
{
    if (!backend::available())
    {
        if (done)
            done(kShownAnyway);
        return;
    }
    backend::request_permission(std::move(done));
}

bool can_schedule_exact() { return !backend::available() || backend::can_schedule_exact(); }

void open_exact_alarm_settings()
{
    if (backend::available())
        backend::open_exact_alarm_settings();
}

void set_tap_hook(void (*hook)(const Tap& tap))
{
    const bool first = !g_hook && hook;
    g_hook = hook;
    if (first)
        backend::start_taps();
    dil::after(0, [] { drain(); });
}

const std::string& last_tap_payload() { return g_last_payload; }
uint32_t           tap_count() { return g_tap_count; }

#if defined(DIL_TEST_HOOKS)
// For a harness that runs one script after another in one process: no tap seen,
// none waiting.
void test_reset_taps()
{
    std::lock_guard<std::mutex> hold(g_lock);
    g_pending.clear();
    g_last_payload.clear();
    g_tap_count = 0;
}
#endif

int show_simple(const std::string& title, const std::string& body, const std::string& payload)
{
    Notification n;
    n.title   = title;
    n.body    = body;
    n.payload = payload;
    return show(n);
}

namespace {
// A .dil's real as whole milliseconds. The plain cast is undefined for NaN
// and past int64's range -- an Infinity a division by zero made, say: NaN is
// 0, the rest clamped (review 2026-11-04h).
int64_t whole_ms(double v)
{
    if (!(v == v))
        return 0;
    if (v >= 9.2e18)
        return (int64_t)9.2e18;
    if (v <= -9.2e18)
        return -(int64_t)9.2e18;
    return (int64_t)v;
}
} // namespace

int schedule_at(const std::string& title, const std::string& body, double at_unix_ms, const std::string& payload)
{
    Notification n;
    n.title   = title;
    n.body    = body;
    n.payload = payload;
    return schedule(n, whole_ms(at_unix_ms));
}

int schedule_in(const std::string& title, const std::string& body, double delay_ms, const std::string& payload)
{
    const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch()).count();
    // Added as reals, so a huge delay saturates rather than wrapping the sum.
    return schedule_at(title, body, (double)now + delay_ms, payload);
}

namespace {
void quiet_hook(const Tap&) {}
} // namespace

const std::string& watch_last_tap()
{
    if (!g_hook)
        set_tap_hook(&quiet_hook);
    return g_last_payload;
}

uint32_t watch_tap_count()
{
    if (!g_hook)
        set_tap_hook(&quiet_hook);
    return g_tap_count;
}

void deliver_tap(const Tap& tap)
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_pending.push_back(tap);
    }
    dil::post([] { drain(); });
}

} // namespace notify
} // namespace dil
