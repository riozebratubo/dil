// dil::autostart -- this app started when the user logs in.
//
//     dil::autostart::Entry e;
//     e.name = "an app Server";
//     e.args = { "--tray" };
//     dil::autostart::set(true, e);
//     bool on = dil::autostart::enabled(e);      // the system's answer, read each time
//
//   Windows  the per-user Run key (HKCU\Software\Microsoft\Windows\CurrentVersion\Run),
//            a value named after dil::platform::app_id().
//   Linux    an XDG autostart entry, $XDG_CONFIG_HOME/autostart/<app_id>.desktop
//            (~/.config by default); an AppImage starts the image, not its mount.
//   macOS    a LaunchAgent, ~/Library/LaunchAgents/<app_id>.plist, RunAtLoad
//            (written without a Mac to try it on).
//   Android, iOS: supported() is false; set() does nothing and says so.
//
// enabled() asks whether the entry there starts *this* executable with these
// arguments: a copy of the program moved elsewhere, or an older build, is not
// this one, and set(true) puts it right.
//
// Opt-in: dil_app(... AUTOSTART). Everything is plain file or registry work on
// the calling thread; any thread.
#pragma once

#include <string>
#include <vector>

namespace dil {
namespace autostart {

struct Entry
{
    // Shown by the system's list of startup programs (Linux's Name=, the
    // LaunchAgent's label comment); "" is the app's id.
    std::string              name;
    std::string              comment;   // Linux's Comment=
    std::vector<std::string> args;      // after the executable
};

// Whether this system has a place for it at all.
bool supported();

// Whether the entry starts this executable with `e.args`.
bool enabled(const Entry& e = Entry());

// Adds or replaces the entry (on), or removes it (off). False when it could
// not be written (or removed); `error` then says why.
bool set(bool on, const Entry& e = Entry(), std::string* error = nullptr);

// This executable, as an autostart entry would start it ("" when it cannot
// say). An AppImage's image on Linux.
std::string executable();

} // namespace autostart
} // namespace dil
