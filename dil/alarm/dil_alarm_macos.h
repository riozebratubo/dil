// dil::alarm on the Mac: what the host calls (D92 stage 4). See dil_alarm_macos.cpp.
//
// rdil: rdil-alarm's macos.rs.
#pragma once

namespace dil {
namespace alarm {
namespace macos_alarm {

// At start, in the app that runs on: the instance port served (a launch's alarm rings
// here) and the buttons of an alarm's notification heard. Main thread.
void install();

// The host, for --dil-alarm <id>: true when this launch is done (the instance running
// took it, or there was nothing to ring); false and this launch is the app, with no
// window until a tap asks for one, quitting when the ring is over.
bool launch(int id);

} // namespace macos_alarm
} // namespace alarm
} // namespace dil
