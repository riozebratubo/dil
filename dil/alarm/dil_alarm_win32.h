// dil::alarm on Windows -- what the host calls. Not for apps.
//
// An alarm is a Task Scheduler one-shot under \DIL\<app id>\ ("alarm <id>":
// it wakes the machine, and one slept through starts as soon as the machine
// is back) that starts the exe with
//
//     --dil-alarm <id>
//
// beside a record of the alarm under <files>\dil_alarm\<id>.txt. That launch
// shows the alarm's toast -- scenario "alarm", so it stays until acted on,
// silent (the app's task rings), the app's buttons as protocol activations
// "<scheme>:act?id=..&a=..&p=..", which the host hands to the running
// instance as it hands a tap -- and then either hands the alarm to the
// instance already running (WM_COPYDATA, kCopyDataFire, the id as text) or
// goes on as the app itself with no window shown: the host calls
// start_in_app() once the screen exists, the task rings in that process, and
// when the task is over the host quits unless something showed the window
// meanwhile (a tap on the toast does, and so does a second launch).
#pragma once

#include <cstddef>
#include <string>

namespace dil {
namespace alarm {
namespace win32 {

constexpr unsigned long kCopyDataFire = 0x44494C41;   // 'DILA'

// --dil-alarm <id>: shows the toast and hands the alarm to the running
// instance of `window_class`. True: taken, or nothing to do (the record is
// gone) -- exit. False: this launch is the app; start it with no window and
// call start_in_app() once its screen exists.
bool fire_command(int id, const wchar_t* window_class);

// WM_COPYDATA kCopyDataFire in the running instance: start_in_app() for the
// id in `text`.
void on_copydata_fire(const char* text, size_t len);

// Tells the fired hook, then runs the alarm's task on a thread of its own
// (dil::work::run(); the host pumps the frame tasks, so the task's dil::post
// and timers run on the frame thread as always). The task-over hook runs on
// that thread when the task ends.
void start_in_app(int id);
void set_task_over_hook(void (*hook)());

// The host's --unregister: every task and record of this app's alarms.
void unregister();

} // namespace win32
} // namespace alarm
} // namespace dil
