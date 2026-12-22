// dil::keepalive -- keep the app running in the background, behind a quiet
// notification, and run a dil::work task whenever some content changes: what a
// backup app needs to react to a new photo in seconds rather than when
// JobScheduler gets round to it.
//
//     dil::keepalive::Options o;
//     o.task       = "an app's file";                     // a DIL_TASK of the app's
//     o.title      = "an app";
//     o.text       = "Backing up new photos";
//     o.watch_uris = dil::media::watch_uris();          // new or changed photos and videos
//     dil::keepalive::start(o);                          // from the app, while it is in front
//
// Android: a foreground service (dil.DilKeepAlive, type specialUse, so no daily
// time limit) with a low-importance notification that opens the app when
// tapped. It watches the URIs with ContentObservers and runs the task, in the
// app's process on a thread of its own, `delay_ms` after the changes stop (and
// once when it starts, to catch up). It is sticky -- brought back if the system
// kills the process -- and started again after a reboot or an app update while
// it was on (a receiver of BOOT_COMPLETED). Android 12+ lets a foreground
// service start only while the app is in front: call start() from the app.
// Android 13+ shows the notification only with POST_NOTIFICATIONS granted; the
// service runs either way.
//
// Elsewhere available() is false and start() answers false: a desktop app is a
// process that keeps running anyway.
//
// Opt-in: dil_app(... KEEP_ALIVE), which puts the service, its receiver and
// their manifest entries in the APK (and JNI_OnLoad, for the task's call back).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dil {
namespace keepalive {

struct Options
{
    std::string              task;               // a registered dil::work task
    std::string              data;               // its Task::data()
    std::string              title;              // the notification's
    std::string              text;
    std::vector<std::string> watch_uris;         // content:// URIs; their descendants count
    int64_t                  delay_ms = 3000;    // after the last change
    bool                     restart_on_boot = true;
    // Also run the task when a network comes up or changes (Wi-Fi joined, the
    // phone back home): what was waiting for a server goes then.
    bool                     watch_network = false;
};

bool available();

// Starts it, or updates its options when it runs. False when unavailable or
// the system refused (the app not in front on Android 12+).
bool start(const Options& o);
// Stops it, and keeps it stopped after a reboot.
void stop();
// Whether it was started and not stopped (as last asked; the system may be
// restarting it).
bool running();

// The notification's lines, while it runs. Any thread.
void set_text(const std::string& title, const std::string& text);

//-----------------------------------------------------------------------------
// What else decides whether the app may run in the background
//-----------------------------------------------------------------------------
//
// Android's battery optimisation can hold back or stop background work; the
// person exempts an app through the system's dialog. Some makers add a screen
// of their own on top (Xiaomi's Autostart, Huawei's App launch, Oppo's Auto
// launch, Vivo's Background startup, Samsung's sleeping apps...) which no API
// asks for or reads: an app can only open it and say what to do there.
// Frame thread; true / "" / false where none of it exists.

// The app is exempt from battery optimisation (always true before Android 6).
bool battery_exempt();
// Shows the system's dialog (or its list, where the dialog is not available).
// Look at battery_exempt() again when the app comes back to the front.
bool request_battery_exemption();
// What this phone maker's own screen is called ("Autostart"), or "" when the
// maker is not one known to add one.
std::string vendor_screen();
// Opens that screen, else the app's own info page in Settings.
bool open_vendor_screen();

} // namespace keepalive
} // namespace dil
