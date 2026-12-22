// dil::net on Android, inside: the socket connector (dil_net_socket_android.cpp)
// for the other Android units that need a connection of their own -- the
// WebSocket client. Not part of the API.
#pragma once

#include "dil/net/dil_net_proxy.h"

namespace dil {
namespace net {
namespace backend {
namespace sockets {

// java.net.Socket and SSLSocket as an h1::Connector.
detail::h1::Connector& connector();

// The proxy the system would use for this URL (ProxySelector), if any.
bool system_proxy(const std::string& url, detail::h1::Proxy& out);

} // namespace sockets
} // namespace backend
} // namespace net
} // namespace dil
