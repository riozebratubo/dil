// dil::nowplaying where a program cannot read the system's media session
// (Android, iOS): unavailable.

#include "dil/nowplaying/dil_nowplaying_backend.h"

namespace dil {
namespace nowplaying {
namespace detail {

bool backend_available() { return false; }
bool backend_start() { return false; }
void backend_stop() {}
void backend_wake() {}
bool backend_send(Command) { return false; }

} // namespace detail
} // namespace nowplaying
} // namespace dil
