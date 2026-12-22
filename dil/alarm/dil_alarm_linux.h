// dil::alarm on Linux: what the host calls (D92 stage 4). See dil_alarm_linux.cpp.
//
// rdil: rdil-alarm's linux.rs.
#pragma once

namespace dil {
namespace alarm {
namespace linux_alarm {

// At start: an alarm handed over by a launch (Fire) rings here, and a button of its
// notification reaches the hooks.
void install();

// The host, for --dil-alarm <id>: true when this launch is done (the instance running
// took it, or there was nothing to ring); false and this launch is the app, with no
// window until a tap asks for one, quitting when the ring is over.
bool launch(int id);

} // namespace linux_alarm
} // namespace alarm
} // namespace dil
