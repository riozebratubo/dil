// The user's systemd: a program started at a time, with the app closed (D92 stage 4).
// What Task Scheduler is to the Windows builds of dil::work, dil::alarm and
// dil::notify: a timer and a service in the user's own unit folder
// ($XDG_CONFIG_HOME/systemd/user), started (and, to outlive a reboot, enabled)
// through org.freedesktop.systemd1. Nothing needs root; nothing wakes a sleeping
// machine.
//
// A timer's time is UTC on the calendar, so a change of the clock's zone moves
// nothing; Persistent= makes one that came due while the machine was off go at the
// next start. One every so often is OnUnitActiveSec= from its first run.
//
// rdil: rdil-dbus's systemd.rs.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dil {
namespace linux_timers {

struct Start
{
    std::string              tag;           // makes it this app's and this one's
    std::vector<std::string> argv;          // the program and its arguments
    int64_t                  at_unix_ms = 0;   // one at or before now starts at once
    int64_t                  period_ms  = 0;   // again every this long after it ran
    bool                     on_mains   = false;
    bool                     persisted  = false;   // kept across a reboot (enabled)
    std::string              description;
};

// "dil-<app>-<tag>-<fnv32 hex>": both made fit for a unit name.
std::string unit_stem(const std::string& app_id, const std::string& tag);
// "2026-12-17 08:30:00 UTC"
std::string calendar_utc(int64_t unix_ms);
// One ExecStart= word: quoted, \ and " escaped, % and $ doubled.
std::string exec_word(const std::string& s);
// The .timer's and the .service's text.
void unit_texts(const Start& s, const std::string& stem, int64_t now_ms, std::string& timer, std::string& service);

// The program a timer starts: $APPIMAGE when it is one, else /proc/self/exe.
std::string program();

// Whether there is a user manager to ask.
bool available();
// Puts `s` in place, replacing one of the same tag. False with `err`.
bool set(const std::string& app_id, const Start& s, std::string& err);
// Stopped, disabled, its files gone. Harmless when there is none.
void remove(const std::string& app_id, const std::string& tag);
bool exists(const std::string& app_id, const std::string& tag);

} // namespace linux_timers
} // namespace dil
