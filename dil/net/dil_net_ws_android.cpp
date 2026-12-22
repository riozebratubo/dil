// dil::net::ws on Android: DIL's own framing (dil_net_ws_stream.cpp) over
// java.net.Socket and SSLSocket (dil_net_socket_android.cpp). The proxy is the
// socket's own when Options::proxy names one, and otherwise whatever the
// system's ProxySelector says for the https:// (or http://) form of the URL.
//
// Its own translation unit, reached only from dil_net_ws.cpp.

#include "dil/net/dil_net_socket_android.h"
#include "dil/net/dil_net_ws_backend.h"

namespace dil {
namespace net {
namespace ws {
namespace detail {

Conn* open(const Target& t, OpenError& e, Abort& abort)
{
    net::detail::h1::Proxy p;
    if (!t.options.proxy.empty())
    {
        if (!net::detail::h1::parse_proxy(t.options.proxy, p))
        {
            e.err = Error::BadUrl;
            e.why = "not a proxy address: " + t.options.proxy;
            return nullptr;
        }
    }
    else
    {
        // ProxySelector knows http and https, not ws and wss.
        const std::string as_http = (t.secure ? "https" : "http") + t.url.substr(t.secure ? 3 : 2);
        backend::sockets::system_proxy(as_http, p);
    }
    return open_over_stream(t, backend::sockets::connector(), p, e, abort);
}

bool can_ping() { return true; }

} // namespace detail
} // namespace ws
} // namespace net
} // namespace dil
