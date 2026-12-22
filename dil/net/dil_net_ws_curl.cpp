// dil::net::ws on Linux: DIL's own framing (dil_net_ws_stream.cpp) over our own sockets, with TLS from libcurl
// (CURLOPT_CONNECT_ONLY, in dil_net_curl.cpp) -- curl's own WebSocket API is newer than the 7.74 baseline. The
// proxy is Options::proxy when it names one, and otherwise the environment's (or the desktop's, through
// curl::set_proxy_provider()) for the https:// (or http://) form of the URL.
//
// Its own translation unit, reached only from dil_net_ws.cpp.

#include "dil/net/dil_net_curl.h"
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
        // The proxy variables name http and https, not ws and wss.
        const std::string as_http = (t.secure ? "https" : "http") + t.url.substr(t.secure ? 3 : 2);
        net::backend::curl::proxy_for(as_http, p);
    }
    return open_over_stream(t, net::backend::curl::connector(), p, e, abort);
}

bool can_ping() { return true; }

} // namespace detail
} // namespace ws
} // namespace net
} // namespace dil
