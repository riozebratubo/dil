// Reachability (dil_net_status.cpp) asks the runtime whether the app is on screen; a suite that does not
// define it itself says "it is".
#include "dil/runtime/dil_screen.h"

namespace dil {
namespace app {
State state() { return State::Active; }
} // namespace app
} // namespace dil
