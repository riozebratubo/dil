// dil::net on Linux, inside: what the libcurl backend (dil_net_curl.cpp) shares with the WebSocket
// (dil_net_ws_curl.cpp) -- the stream connector, and where a proxy comes from. Not part of the API,
// except set_proxy_provider(), which is for the host.
#pragma once

#include "dil/net/dil_net_proxy.h"

namespace dil {
namespace net {
namespace backend {
namespace curl {

// TCP sockets of our own, and TLS over one through libcurl (CURLOPT_CONNECT_ONLY with the socket handed in),
// as an h1::Connector: what the proxy-authentication path (CONNECT, 407 answered in dil_net_h1.cpp), a
// request pinned by whole-certificate hash, and every WebSocket run on.
detail::h1::Connector& connector();

// The proxy a request to `url` goes through, if any: the environment first (https_proxy / http_proxy /
// all_proxy, either case, with no_proxy honoured), then the provider below. False for none.
bool proxy_for(const std::string& url, detail::h1::Proxy& out);

// The desktop's own proxy settings -- the Settings portal's org.freedesktop.portal.ProxyResolver, GNOME's
// gsettings -- as a function the host installs once. Asked only when the environment names no proxy for the
// url. Return false for "direct"; otherwise put "host:port" (or "http://host:port") in `proxy`. Called on
// request threads, so it must be thread-safe and quick.
using ProxyProvider = bool (*)(const std::string& url, std::string& proxy);
void set_proxy_provider(ProxyProvider provider);

// Whether libcurl could be opened on this machine (dil_dl.h); `why` says what is missing when not.
bool available(std::string& why);

} // namespace curl
} // namespace backend
} // namespace net
} // namespace dil
