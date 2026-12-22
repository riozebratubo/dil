// The running instance, as another process of the same app finds it (D92 stage 4):
// a CFMessagePort named "<app id>.DilInstance" on the main run loop. What the bus
// name is on Linux and WM_COPYDATA on Windows: a launch by launchd hands its alarm
// over with send(), and the instance's serve() handler takes it, on the main thread.
//
// rdil: rdil-sys's macos/instance.rs.
#pragma once

#include <string>

namespace dil {
namespace instance_port {

// This process answers as the app's instance; `handler` runs on the main thread with
// each message. False when another process already does. Main thread.
bool serve(const std::string& app_id, void (*handler)(int msgid, const std::string& data));

// Hands `msgid` and `data` to the running instance: true when one took it.
bool send(const std::string& app_id, int msgid, const std::string& data);

} // namespace instance_port
} // namespace dil
