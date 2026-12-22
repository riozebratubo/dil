// dil::taskbar_progress on Android and iOS: there is no taskbar or dock to put a
// bar on, so every call does nothing.
#include "dil/taskbar/dil_taskbar_progress_backend.h"

namespace dil {
namespace taskbar_progress {
namespace detail {

bool available() { return false; }
void apply(const WindowState*, const State&) {}
void forget(const WindowState*) {}

} // namespace detail
} // namespace taskbar_progress
} // namespace dil
