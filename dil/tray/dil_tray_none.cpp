// dil::tray where there is no system tray (Android, iOS): unavailable, and
// every call a no-op. See dil_tray.h.

#include "dil/tray/dil_tray.h"

namespace dil {
namespace tray {
namespace detail {

bool backend_available() { return false; }
void backend_update(const State&) {}
bool backend_message(const std::string&, const std::string&, int) { return false; }

} // namespace detail
} // namespace tray
} // namespace dil
