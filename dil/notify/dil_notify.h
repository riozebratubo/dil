// dil::notify -- system notifications: now, at a time, and the tap that comes
// back.
//
//     dil::notify::Notification n;
//     n.title   = "Backup done";
//     n.body    = "412 photos";
//     n.payload = "open:backups";            // handed back when it is tapped
//     const int id = dil::notify::show(n);
//
//     dil::notify::schedule(n, now_ms + 3600000);         // in an hour, even if
//                                                          // the app is gone
//     dil::notify::set_tap_hook([](const dil::notify::Tap& t) { route(t.payload); });
//
// Android: NotificationManager, AlarmManager for a scheduled one, a receiver
// that posts it when it falls due (with the app's process gone or not) and one
// that arms them again after a reboot. The Java is in classes.dex, so an app
// asks for it: dil_app(... NOTIFICATIONS), which also merges the receivers,
// the tap trampoline and the permissions (POST_NOTIFICATIONS,
// RECEIVE_BOOT_COMPLETED, SCHEDULE_EXACT_ALARM) into the manifest.
//
// Windows: WinRT toasts under the app's own AppUserModelID, registered per
// user on first use (so an unpackaged exe can raise them), and a
// ScheduledToastNotification for one at a time. A tap starts the exe through a
// per-app URL protocol and is handed to the instance already running.
//
// Without the flag, or in the preview, show() logs the notification, puts it
// on screen as a toast, and answers with an id; schedule() says false.
//
// Everything here is for the frame thread, except where it says otherwise.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace dil {
namespace notify {

enum class Importance : uint8_t
{
    Low,       // no sound, shown in the shade
    Default,   // sound
    High,      // sound, and peeks over what is on screen
};

// Android 8 and later sort notifications into channels the person can mute
// one by one. A notification that names a channel nobody created gets one
// made for it, named after its id; "default" is named after the app.
// Creating one again updates its name and description (not its importance:
// that is the person's once it exists). Windows has no channels; this is a
// no-op there.
struct Channel
{
    std::string id;
    std::string name;
    std::string description;
    Importance  importance = Importance::Default;
};
void create_channel(const Channel& c);

struct Notification
{
    // 0 picks one. Showing another with the same id replaces it in place --
    // which is how a progress notification moves.
    int id = 0;

    std::string channel = "default";
    std::string title;
    std::string body;

    // Handed back on a tap. The notification carries it, so it survives the
    // app's process being killed in between.
    std::string payload;

    // A bar: progress of progress_max, or indeterminate with progress -2.
    // -1 is none.
    int progress     = -1;
    int progress_max = 100;

    bool ongoing = false;   // cannot be swiped away (a download in progress)
    bool silent  = false;   // no sound or vibration, whatever the channel says
};

// Shows it now; the id it went out under. 0 when it could not be shown (no
// permission, notifications off for the app).
int show(const Notification& n);

// Shows it at `at_unix_ms` (milliseconds since 1970, UTC), and then again
// every `repeat_ms` when that is not 0 (at least a minute). Kept by the
// system, so it goes off with the app closed and, on Android, after a reboot.
// The id it was scheduled under, as show(); 0 when scheduling is not
// available (no NOTIFICATIONS flag, the preview).
//
// Android: exact when the app may set exact alarms (can_schedule_exact()),
// otherwise within some minutes of the time, as the system batches them.
int schedule(const Notification& n, int64_t at_unix_ms, int64_t repeat_ms = 0);

// Takes one down, on screen or scheduled.
void cancel(int id);
void cancel_all();

// Whether the app may post notifications at all: the runtime permission on
// Android 13 and later, the person's switch for the app everywhere.
bool permitted();

// Asks for POST_NOTIFICATIONS where the system has it (Android 13+); `done`
// runs on the frame thread with the answer. Elsewhere it answers permitted()
// before returning. `done` may be empty.
void request_permission(std::function<void(bool granted)> done);

// Android 12 and later: whether AlarmManager will take an exact alarm from the
// app. When it will not, schedule() is still kept, just not to the minute;
// open_exact_alarm_settings() takes the person to the switch. Always true
// elsewhere.
bool can_schedule_exact();
void open_exact_alarm_settings();

//-----------------------------------------------------------------------------
// The tap
//-----------------------------------------------------------------------------

struct Tap
{
    int         id = 0;
    std::string payload;
    // Where it came from: "local" for this API's own, "push" for a push
    // message's notification the system showed itself (dil::push).
    std::string source = "local";
};

// Runs on the frame thread for each tap: one that brought the app to the
// front, or one that started it. A tap that arrives before a hook is set -- the
// one that launched the app, before dil_main() got this far -- is kept and
// handed over as soon as one is. Setting a hook is what links the tap
// machinery in; an app that never sets one never looks.
void set_tap_hook(void (*hook)(const Tap& tap));

// The last tap handed over, and how many there have been: what the .dil
// builtins Notification.lastTap and Notification.tapCount read.
const std::string& last_tap_payload();
uint32_t           tap_count();

// For hosts and backends: a tap arrived (any thread).
void deliver_tap(const Tap& tap);

#if defined(DIL_TEST_HOOKS)
// For a harness: forgets every tap, waiting ones included.
void test_reset_taps();
#endif

//-----------------------------------------------------------------------------
// What the .dil builtins compile to (Notification.*)
//-----------------------------------------------------------------------------

int show_simple(const std::string& title, const std::string& body, const std::string& payload);
int schedule_at(const std::string& title, const std::string& body, double at_unix_ms, const std::string& payload);
int schedule_in(const std::string& title, const std::string& body, double delay_ms, const std::string& payload);

// Notification.lastTap / tapCount: the first read installs a tap hook of its
// own if the app set none, so a screen that only reads them still hears taps.
const std::string& watch_last_tap();
uint32_t           watch_tap_count();

} // namespace notify

namespace toast {

// Android's own android.widget.Toast -- the system's look, drawn by the
// system, over other apps too -- rather than DIL's drawn one (show()). Same
// durations (Short, Long). Any thread. Where there is no such thing (Windows,
// the preview) it is DIL's toast. The Java is embedded in libmain.so only when
// this is named, as dil::bt's is: no flag.
void system_show(const std::string& text, int duration = 0);

} // namespace toast
} // namespace dil
