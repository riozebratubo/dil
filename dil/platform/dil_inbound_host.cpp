// inbound_host_start() off Android -- see dil_inbound.h. The desktop hosts and
// iOS deliver links and shares from their own entry points (the command line,
// WM_COPYDATA, the app delegate); all that is left to start is the schemes.

#include "dil/platform/dil_inbound.h"

namespace dil {
namespace platform {

void inbound_host_start() { install_links(); }

} // namespace platform
} // namespace dil
