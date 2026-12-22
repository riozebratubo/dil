// dil::notify on Apple's platforms: what dil::alarm reaches (D92 stage 4). See
// dil_notify_apple.mm.
//
// rdil: rdil-sys's macos/usernotify.rs post_alarm, remove_alarm, set_act_hook.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace dil {
namespace notify {
namespace apple {

// An alarm's notification, shown now: time-sensitive, silent (the app rings), with
// `actions` (id, label) as its buttons. A button pressed reaches the act hook, a tap
// the tap hook (and shows the window). Nothing outside an app bundle on the Mac.
void post_alarm(int id, const std::string& title, const std::string& body, const std::string& payload,
                const std::vector<std::pair<std::string, std::string>>& actions);
// The same, shown at `at_unix_ms` and with the default sound: iOS' alarm before AlarmKit
// (iOS 26), where nothing of the app's runs at the time.
void schedule_alarm(int id, int64_t at_unix_ms, const std::string& title, const std::string& body,
                    const std::string& payload, const std::vector<std::pair<std::string, std::string>>& actions);
void remove_alarm(int id);

// Frame thread: a button of an alarm's notification.
void set_act_hook(void (*hook)(int id, const std::string& action, const std::string& payload));

} // namespace apple
} // namespace notify
} // namespace dil
