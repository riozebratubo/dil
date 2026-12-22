// Response::json() -- the one place dil::net and dil::json meet.
//
// It is a translation unit of its own for the reason everything in dil::net is
// one: an app that fetches and never parses must link no parser. Putting this
// in dil_net.cpp would have tied the two together for good, since the core is
// in every app that makes a request; here, the linker pulls it in only when
// something actually calls r.json().

#include "dil/json/dil_json.h"
#include "dil/net/dil_net.h"

namespace dil {
namespace net {

::dil::json::Value Response::json(::dil::json::Error* err) const
{
    // Qualified all the way down: inside a member of Response, `json` is this
    // very function, so the namespace has to be spelled out to be reached.
    ::dil::json::Value v;
    ::dil::json::parse(body, v, err);
    return v;
}

} // namespace net
} // namespace dil
