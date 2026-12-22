// dil::net on a desktop that has no backend of its own.
//
// Windows has one -- dil_net_win32.cpp, over WinHTTP -- and Android has one,
// so this file is what is left: the platform DIL has been built for but not
// taught to fetch on. It is not dead code but the shape of the next port, and
// it keeps the rule that a screen written against dil::net builds and runs
// everywhere, failing honestly where it cannot fetch rather than failing to
// compile.
//
// A request goes all the way through the machinery -- the pool, the queue, the
// frame thread -- and comes back with Error::Unsupported through its handler,
// like any other failure. Reachability answers "could not ask", which leaves
// the core's assume-online value alone, so nothing tells a screen the network
// is down when what is missing is the code to look.

#include "dil/net/dil_net.h"
#include "dil/runtime/dil_log.h"

#include <stdio.h>
#include <stdlib.h>

namespace dil {
namespace net {
namespace backend {

void perform(const Request& r, Response& out, Transfer& t)
{
    // Nothing moves, so nothing is pulled and nothing is pushed.
    (void)t;

    out.error   = Error::Unsupported;
    out.message = "dil::net has no backend on this platform; the request was " +
                  std::string(method_name(r.method)) + " " + r.url;
}

bool log_enabled()
{
    const char* v = getenv("DIL_NET_LOG");
    return v && v[0] && v[0] != '0';
}

void log(const char* text) { dil::log_text(dil::LogLevel::Info, "dilnet", text); }

//-- reachability -------------------------------------------------------------

bool reachability(Reachability&) { return false; }   // nothing to ask

void watch_reachability(void (*)()) {}
void unwatch_reachability() {}
void reachability_foreground(bool) {}

} // namespace backend

// Nothing to install: there is no backend here to answer a proxy with.
void enable_proxy_auth() {}

} // namespace net
} // namespace dil
