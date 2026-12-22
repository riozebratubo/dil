// dil::net::req -- the same request, made by its id.
//
// The string-keyed half of the .req layer: make_request(), prepare_request()
// and Prepared. Its own translation unit because it is the half most apps
// never use -- the typed classes dilc generates are the ordinary way -- and
// the linker drops what nothing reached.
//
// The typing is thrown away here by design: two maps of strings go in,
// Failure::UnknownField and Failure::BadField come out. That is what stands in
// for the compiler on this path, and it is why the declaration is still what
// decides where a param goes.
//
// Nothing here throws.

#include "dil/net/dil_net_req.h"

#include <utility>

namespace dil {
namespace net {
namespace req {

Prepared::Prepared(const RequestDesc* d)
    : desc_(d)
    , bag_(d)
{
    if (!d)
    {
        why_ = Failure::NotSendable;
        msg_ = "no request is registered under that id";
    }
}

Prepared& Prepared::set_header(const std::string& name, const std::string& value)
{
    if (!desc_)
        return *this;

    // A CR or LF anywhere in a header would end its line early and read as a
    // header of its own, so it fails as a bad field, exactly as a declared
    // header's value does in build() (dilc review pass 2, 2026-10-18). Checked
    // here because an unknown header below skips the Bag and its checks.
    if (name.find('\r') != std::string::npos || name.find('\n') != std::string::npos ||
        value.find('\r') != std::string::npos || value.find('\n') != std::string::npos)
    {
        if (why_ == Failure::None)
        {
            why_ = Failure::BadField;
            msg_ = "a header holds a CR or LF, which cannot go on a header line";
        }
        return *this;
    }

    // An unknown header is sent as it stands: a caller that knows the server
    // wants one the .req never mentioned is not wrong, and a header has
    // nowhere else it could have gone. An unknown *param* is a different
    // matter -- see below.
    if (bag_.index_of(name) < 0)
    {
        extra_.set(name, value);
        return *this;
    }

    Failure     why = Failure::None;
    std::string message;
    if (!bag_.put_text(name, value, true, why, message) && why_ == Failure::None)
    {
        why_ = why;
        msg_ = message;
    }
    return *this;
}

Prepared& Prepared::set_param(const std::string& name, const std::string& value)
{
    if (!desc_)
        return *this;

    // Only the declaration knows whether a param is query, body or
    // interpolation-only, so one it does not name has nowhere to go and
    // guessing would be worse than saying so.
    Failure     why = Failure::None;
    std::string message;
    if (!bag_.put_text(name, value, false, why, message) && why_ == Failure::None)
    {
        why_ = why;
        msg_ = message;
    }
    return *this;
}

Prepared prepare_request(const char* id)
{
    return Prepared(find_request(id));
}

namespace {

// Everything the two send paths share: whether this Prepared can be sent at
// all, and the dil::net::Request it comes to. The headers the declaration
// never named are applied here rather than in build(), which knows only what
// the .req declared.
bool ready(Prepared& p, Request& r, Outcome& bad)
{
    if (!p.valid())
    {
        bad.success = false;
        bad.failure = Failure::NotSendable;
        bad.message = p.message().empty() ? "no request is registered under that id" : p.message();
        return false;
    }
    if (p.failure() != Failure::None)
    {
        bad.success = false;
        bad.failure = p.failure();
        bad.message = p.message();
        return false;
    }

    Failure     why = Failure::None;
    std::string message;
    if (!build(*p.desc(), p.bag(), r, why, message))
    {
        bad.success = false;
        bad.failure = why;
        bad.message = message;
        return false;
    }

    for (const Headers::Entry& e : p.extra_headers())
        r.headers.set(e.name, e.value);
    return true;
}

} // namespace

Handle make_request(Prepared& p, ResultHandler on_done)
{
    Request r;
    Outcome bad;
    if (!ready(p, r, bad))
    {
        // The same contract as every other send: the handler runs on the frame
        // thread, once, even though nothing went out.
        return detail::fail_later(std::move(bad), [on_done](Outcome&& o) {
            if (on_done)
            {
                Result out;
                static_cast<Outcome&>(out) = std::move(o);
                on_done(out);
            }
        });
    }

    const RequestDesc* d = p.desc();
    return ::dil::net::send(r, [d, on_done](const Response& res) {
        Result out;
        fill(out, res, *d);
        if (on_done)
            on_done(out);
    });
}

Handle make_request(const char* id, const Fields& headers, const Fields& params,
                    ResultHandler on_done)
{
    Prepared p = prepare_request(id);
    for (const auto& h : headers)
        p.set_header(h.first, h.second);
    for (const auto& q : params)
        p.set_param(q.first, q.second);
    return make_request(p, std::move(on_done));
}

Result make_request_blocking(Prepared& p)
{
    Result  out;
    Request r;
    if (!ready(p, r, out))
        return out;

    const Response res = ::dil::net::send(r);
    fill(out, res, *p.desc());
    return out;
}

Result make_request_blocking(const char* id, const Fields& headers, const Fields& params)
{
    Prepared p = prepare_request(id);
    for (const auto& h : headers)
        p.set_header(h.first, h.second);
    for (const auto& q : params)
        p.set_param(q.first, q.second);
    return make_request_blocking(p);
}

} // namespace req
} // namespace net
} // namespace dil
