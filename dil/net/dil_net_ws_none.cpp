// dil::net::ws on a desktop with no network backend of its own (not Android,
// not Windows): every open() is refused, as every request is there
// (dil_net_desktop.cpp).

#include "dil/net/dil_net_ws_backend.h"

namespace dil {
namespace net {
namespace ws {
namespace detail {

Conn* open(const Target&, OpenError& e, Abort&)
{
    e.err = Error::Unsupported;
    e.why = "no WebSocket backend on this platform";
    return nullptr;
}

bool can_ping() { return false; }

} // namespace detail
} // namespace ws
} // namespace net
} // namespace dil
