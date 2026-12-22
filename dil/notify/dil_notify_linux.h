// dil::notify on Linux: what the host and dil::alarm reach (D92 stage 4). The
// notifications are org.freedesktop.Notifications', on a session-bus connection
// of their own and a thread that answers it. The running app owns
// "<app id>.DilInstance" and answers Due(i) and Fire(i) on /org/dil/Instance: a
// launch by a timer hands its notification (Due) or its alarm (Fire) over to it.
//
// rdil: rdil-notify's linux.rs.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace dil {
namespace notify {
namespace linux_notify {

// One notification on its way out.
struct Out
{
    int         id = 0;            // ours: the app's or the alarm's id
    const char* kind = "";         // "alarm" for dil::alarm's (a button is its action)
    std::string title, body, payload;
    std::vector<std::pair<std::string, std::string>> actions;   // (id, label) beside the tap
    int  urgency  = 1;             // 0 low, 1 normal, 2 critical
    bool silent   = false;
    bool resident = false;         // stays until acted on
    int  value    = -1;            // 0..100, or none
};

// The well-known name the running instance owns.
std::string instance_name();

// The connection, its thread and the instance name, started at once (the host,
// so a launch finds this instance). Harmless twice.
void start();
// Whether a notification server answers.
bool available();

bool show_out(const Out& o);
void close(int id);
void close_kind(const char* kind, int id);

// Asks the instance running (another process) to do `member`(id): true when one did.
bool hand_to_instance(const char* member, int id);

// Frame thread: a button of dil::alarm's notification; another launch's Fire(id).
void set_act_hook(void (*hook)(int id, const std::string& action, const std::string& payload));
void set_fire_hook(void (*hook)(int id));

// The host, for --dil-notify-due <id>: true when the instance running took it (this
// launch ends); false and this launch shows it, with no window until a tap asks for
// one, and quits when it is closed.
bool launch_due(int id);

} // namespace linux_notify
} // namespace notify
} // namespace dil
