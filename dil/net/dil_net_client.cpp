// dil::net::Client -- what a group of requests to the same place has in
// common.
//
// Its own translation unit for the usual reason: an app that makes its
// requests with get() and post() never mentions Client, so the linker never
// pulls this object and the app pays nothing for it.
//
// A Client holds no connections. The pool is the process's and is shared by
// everything, so making one, copying one, or keeping one per API next to an
// app's state costs a few strings.
//
// The rule everywhere here is that the request wins: apply() fills in what a
// request did not say for itself, and never overrides what it did. A request
// with its own Authorization header keeps it; one with its own timeout keeps
// that. The exception is base_url, which is not a default but a resolution --
// it is what makes "users/42" a URL at all.

#include "dil/net/dil_net.h"

namespace dil {
namespace net {

Client& Client::basic(const std::string& user, const std::string& password)
{
    headers.set("Authorization", basic_auth(user, password));
    return *this;
}

Client& Client::bearer(const std::string& token)
{
    headers.set("Authorization", bearer_auth(token));
    return *this;
}

void Client::apply(Request& r) const
{
    // Where it goes. An absolute URL stands on its own; anything else is
    // resolved against the base, which is what lets a call site say a path.
    if (!base_url.empty())
    {
        Url probe;
        if (!Url::parse(r.url, probe))
        {
            Url base, full;
            if (Url::parse(base_url, base) && Url::resolve(base, r.url, full))
                r.url = full.str();
        }
    }

    // Against what the request said before any of these went in: set() per
    // entry left only the first of a header the client holds several of.
    const Headers own = r.headers;
    for (const Headers::Entry& h : headers)
        if (!own.has(h.name))
            r.headers.add(h.name, h.value);

    if (!user_agent.empty() && !r.headers.has("User-Agent"))
        r.headers.set("User-Agent", user_agent);

    // The rest are plain values, so "did the request say so itself" is "is it
    // still the default". A request that means to wait forever says 0, which
    // is not the default, and keeps it.
    const Request untouched;

    if (r.connect_timeout_ms == untouched.connect_timeout_ms)
        r.connect_timeout_ms = connect_timeout_ms;
    if (r.read_timeout_ms == untouched.read_timeout_ms)
        r.read_timeout_ms = read_timeout_ms;
    if (r.first_byte_timeout_ms == 0)
        r.first_byte_timeout_ms = first_byte_timeout_ms;
    if (r.stall_timeout_ms == 0)
        r.stall_timeout_ms = stall_timeout_ms;
    if (r.auth_scheme == AuthScheme::None && !r.headers.has("Authorization"))
    {
        r.auth_scheme   = auth_scheme;
        r.auth_user     = auth_user;
        r.auth_password = auth_password;
    }
    if (r.follow_redirects == untouched.follow_redirects)
        r.follow_redirects = follow_redirects;
    if (r.max_redirects == untouched.max_redirects)
        r.max_redirects = max_redirects;
    if (r.use_cookies == untouched.use_cookies)
        r.use_cookies = use_cookies;
    if (!r.cookie_jar)
        r.cookie_jar = cookie_jar;
    if (r.cache_mode == CacheMode::Default)
        r.cache_mode = cache_mode;
    if (r.proxy.empty())
        r.proxy = proxy;
    if (r.proxy_user.empty())
    {
        r.proxy_user     = proxy_user;
        r.proxy_password = proxy_password;
    }
    if (proxy_system_credentials)
        r.proxy_system_credentials = true;
    if (!r.retry.on() && retry.on())
        r.retry = retry;

    // TLS is added to rather than replaced: a request may pin something of its
    // own on top of the client's pins.
    for (const std::string& p : tls.pins)
        r.tls.pins.push_back(p);
    if (r.tls.ca_pem.empty())
        r.tls.ca_pem = tls.ca_pem;
    if (tls.allow_cleartext)
        r.tls.allow_cleartext = true;
    if (tls.report_peer_pin)
        r.tls.report_peer_pin = true;
    if (!tls.verify)
        r.tls.verify = false;
}

Handle Client::send(Request r, Handler on_done) const
{
    apply(r);
    return net::send(r, std::move(on_done));
}

Response Client::send(Request r) const
{
    apply(r);
    return net::send(r);
}

Handle Client::get(const std::string& url, Handler on_done) const
{
    return send(Request(Method::Get, url), std::move(on_done));
}

Handle Client::head(const std::string& url, Handler on_done) const
{
    return send(Request(Method::Head, url), std::move(on_done));
}

Handle Client::del(const std::string& url, Handler on_done) const
{
    return send(Request(Method::Delete, url), std::move(on_done));
}

namespace {

Request with_body(Method m, const std::string& url, std::string body,
                  const std::string& content_type)
{
    Request r(m, url);
    r.content(std::move(body), content_type);
    return r;
}

} // namespace

Handle Client::post(const std::string& url, std::string body, const std::string& content_type,
                    Handler on_done) const
{
    return send(with_body(Method::Post, url, std::move(body), content_type), std::move(on_done));
}

Handle Client::put(const std::string& url, std::string body, const std::string& content_type,
                   Handler on_done) const
{
    return send(with_body(Method::Put, url, std::move(body), content_type), std::move(on_done));
}

Handle Client::patch(const std::string& url, std::string body, const std::string& content_type,
                     Handler on_done) const
{
    return send(with_body(Method::Patch, url, std::move(body), content_type), std::move(on_done));
}

} // namespace net
} // namespace dil
