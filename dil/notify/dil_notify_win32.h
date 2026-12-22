// dil::notify on Windows -- what the host calls. Not for apps.
//
// A toast of an unpackaged exe needs an AppUserModelID the shell knows: the
// host hands over the app's id and name at start (configure()), and the first
// notification registers them under HKCU\Software\Classes\AppUserModelId,
// beside a URL protocol ("dil-<id>:") that a toast's tap launches:
//
//     <exe> --dil-notify-tap "dil-<id>:tap?id=<n>&p=<payload>"
//
// The host hands that to an instance already running (WM_COPYDATA, kCopyDataTap)
// or, if there is none, starts as usual and delivers it (deliver_tap_uri()).
// A button of a dil::alarm toast launches the same way with
// "dil-<id>:act?id=<n>&a=<action>&p=<payload>", which deliver_tap_uri() hands
// to dil::alarm::deliver_acted() instead.
#pragma once

#include <string>

namespace dil {
namespace notify {
namespace win32 {

constexpr unsigned long kCopyDataTap = 0x44494C4E;   // 'DILN'

void configure(const std::string& app_id, const std::string& app_name);

// The protocol URI a tap (or an alarm toast's button) launched the exe with:
// a tap to dil::notify::deliver_tap(), an action to dil::alarm::deliver_acted().
void deliver_tap_uri(const std::string& uri);

// For dil::alarm's toasts (dil_alarm_win32.cpp), under the same AppUserModelID:
// the URIs its XML names, a toast from its own XML under a tag and group of
// the caller's (`quiet` replaces one already up without a popup), and the
// removal of one by the same pair. escape_xml() for the text in between.
std::string tap_uri(int id, const std::string& payload);
std::string action_uri(int id, const std::string& action, const std::string& payload);
std::string escape_xml(const std::string& s);
bool show_toast_xml(const std::string& xml, const std::string& tag, const std::string& group, bool quiet);
void remove_toast(const std::string& tag, const std::string& group);

// Takes the registration out again (the host's --unregister).
void unregister();

} // namespace win32
} // namespace notify
} // namespace dil
