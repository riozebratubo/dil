// The user's launchd: a program started at a time, with the app closed (D92 stage
// 4). What Task Scheduler is to the Windows builds of dil::work and dil::alarm, and
// systemd's user timers to the Linux ones: a LaunchAgent property list per tag,
// loaded into the user's GUI domain with `launchctl bootstrap gui/<uid>`.
//
// - A kept one (`persisted`) lives in ~/Library/LaunchAgents, so the next login
//   loads it again; another lives in the app's own folder and goes at logout.
// - A time is StartCalendarInterval's: the local month, day, hour and minute --
//   rounded up to the minute, and matched again a year later, so a one-shot is
//   removed once it has run. One already due is RunAtLoad. A sleeping Mac runs a
//   missed one when it wakes; nothing wakes it.
// - Every so often is StartInterval, in seconds (a minute at least).
// - What the job starts hands over to a copy of itself at once (leave_job(), with
//   AbandonProcessGroup), so that unloading a one-shot ends nothing.
//
// No condition on the mains or the network: the program looks when it runs
// (on_mains()).
//
// rdil: rdil-sys's macos/launchd.rs.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dil {
namespace launch_agents {

struct Start
{
    std::string              tag;
    std::vector<std::string> argv;
    int64_t                  at_unix_ms  = 0;
    int64_t                  period_ms   = 0;
    bool                     persisted   = false;
    bool                     interactive = false;   // ProcessType: an alarm's ring, else Background
};

// "dil.<app id>.<tag>.<fnv32 hex>"
std::string label(const std::string& app_id, const std::string& tag);
// The plist's text; `minute` is the local (month, day, hour, minute) for the time.
std::string plist_text(const Start& s, const std::string& label, int64_t now_ms, const int minute[4]);
// The local calendar's (month, day, hour, minute) of a time, rounded up to its minute.
void local_minute(int64_t unix_ms, int out[4]);

bool available();
bool set(const std::string& app_id, const Start& s, std::string& err);
void remove(const std::string& app_id, const std::string& tag);
bool exists(const std::string& app_id, const std::string& tag);

// This executable (inside the app's bundle).
std::string program();
// Called first by a launch an agent made: starts a copy of this process with the
// same arguments and exits. Nothing in the copy, nor in another kind of launch.
void leave_job(int argc, char** argv);
// Whether the Mac runs on the mains (a desktop always does).
bool on_mains();

} // namespace launch_agents
} // namespace dil
