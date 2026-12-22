// dil::alarm -- an alarm clock's alarm: exact, it wakes the
// device, shows the app over the lock screen, and runs the app's own code
// with the process gone.
//
//     dil::alarm::Alarm a;
//     a.id         = 1;
//     a.at_unix_ms = next_ring_ms;
//     a.title      = "Alarm";
//     a.body       = "07:00 · Work";
//     a.payload    = "an app's files";    // handed to the task, the hooks and the tap
//     a.task       = "an app's file";              // a DIL_TASK: the ring itself
//     a.actions    = { { "snooze", "Snooze" }, { "dismiss", "Dismiss" } };
//     dil::alarm::set(a);
//
//     DIL_TASK("an app's file", [](dil::work::Task& t) {
//         start_ringing(t.data());               // audio, vibration, the lot
//         g_ring_task = &t;                      // finish(Success) when the ring ends
//         return dil::work::Result::Pending;
//     });
//     dil::alarm::set_fired_hook([](const dil::alarm::Fired& f) { show_ring_page(f.payload); });
//     dil::alarm::set_action_hook([](const dil::alarm::Acted& a) { a.action == "snooze" ? snooze() : dismiss(); });
//
// Android (dil_app(... ALARMS), which implies NOTIFICATIONS): the alarm is
// AlarmManager.setAlarmClock() -- exact, allowed while idle, the alarm icon in
// the status bar and the next alarm on the lock screen. When it falls due a
// receiver starts DilAlarmService, a foreground service that posts the
// alarm's notification with a full-screen intent (the system opens the app
// over the lock screen when the screen is off or locked; a heads-up
// notification with the action buttons when it is in use), takes a wake lock,
// loads libmain.so and runs the task on a thread of its own, as dil::work's
// JobService does; the service ends when the task does. The app's manifest
// names `dil.DilActivity` (a NativeActivity that shows over the lock screen
// when the intent says so and forwards a new intent as a tap) with
// launchMode singleTask. Boot, a time or zone change: the stored alarms are
// armed again, and one already past rings at once.
//
// Everywhere else set() answers false and the app falls back to what it has
// (a scheduled notification, its own clock while it runs).
//
// Frame thread unless it says otherwise.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dil {
namespace alarm {

struct Action
{
    std::string id;      // what the hook hears: "snooze"
    std::string label;   // the button: "Snooze"
};

struct Alarm
{
    int         id = 0;              // the app's, not 0 (refused); the same id again replaces
    int64_t     at_unix_ms = 0;      // milliseconds since 1970, UTC
    std::string title;
    std::string body;
    std::string payload;             // handed to the task (Task::data()), the hooks and the tap
    std::string task = "alarm";      // the DIL_TASK that rings
    std::string channel = "alarm.ring";   // Android: a channel with no sound of its own, high importance
    std::vector<Action> actions;     // up to three buttons on the notification
};

// Arms it. False when this platform (or this build) has none: the log says.
bool set(const Alarm& a);
void cancel(int id);
void cancel_all();

// Android 14 and later: whether the system will open the app over the lock
// screen for an alarm (USE_FULL_SCREEN_INTENT may be withdrawn); the settings
// page for it. True elsewhere.
bool can_use_full_screen();
void open_full_screen_settings();

// Android: the activity the full-screen intent brought up stays over the lock
// screen (and turns the screen on when resumed) until this says false. Call it
// with false when the ring is over, so the phone goes back behind its keyguard;
// the next alarm's intent turns it on again. Nothing elsewhere.
void show_over_lock_screen(bool on);

struct Fired
{
    int         id = 0;
    std::string payload;
};
struct Acted
{
    int         id = 0;
    std::string action;     // the Action's id
    std::string payload;
};

// Runs on the frame thread (a headless run pumps it from the task's runner)
// when an alarm fell due and its task is starting, and when one of its buttons
// was pressed. One that arrives before a hook is set is kept.
void set_fired_hook(void (*hook)(const Fired& f));
void set_action_hook(void (*hook)(const Acted& a));

// Takes the alarm's notification down (the service stops when the task ends;
// this is for a ring the app ended from a screen while the task is still up).
void dismiss_notification(int id);

// For backends: deliver these (any thread).
void deliver_fired(const Fired& f);
void deliver_acted(const Acted& a);

} // namespace alarm
} // namespace dil
