// The close hooks dil_app_window.cpp asks of the runtime (dil_window.h): the
// ApplicationWindow's onClosing query, and the action its close() runs. They
// live in dil_window.cpp, which is the whole Window element and everything it
// draws with; this suite has no DIL in it, so it brings the three as they are
// with no screen -- nothing refuses a close, and the action is whatever
// dil_app_window.cpp gave.
#include "dil/runtime/dil_window.h"

namespace dil {

namespace {
bool (*g_close_action)() = nullptr;
}

bool app_close_allowed() { return true; }

void app_close_action_set(bool (*act)()) { g_close_action = act; }

bool app_close() { return g_close_action && g_close_action(); }

} // namespace dil
