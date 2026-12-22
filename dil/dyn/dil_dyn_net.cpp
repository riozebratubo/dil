// DIL v12 -- documents from the network (dil_dyn.h, fetch()). Its own file so
// an app that builds only from assets does not link dil::net.

#include "dil/dyn/dil_dyn.h"
#include "dil/dyn/dil_host.h"
#include "dil/net/dil_net.h"

#include <functional>
#include <memory>

namespace dil {
namespace dyn {
namespace {

std::string failure(const net::Response& r)
{
    if (r.error != net::Error::None)
        return r.message.empty() ? std::string("no answer") : r.message;
    return "HTTP " + std::to_string(r.status) + (r.status_text.empty() ? "" : " " + r.status_text);
}

void finish(const std::string& body, const std::string& sig, const Loaded& done, Store* store,
            const BuildLimits& limits)
{
    BuildReport report;
    std::unique_ptr<Tree> t = build_signed(body, sig, report, store, limits);
    if (done)
        done(std::move(t), report);
}

void fail(const Loaded& done, const std::string& why)
{
    BuildReport report;
    report.errors.push_back(why);
    if (done)
        done(nullptr, report);
}

std::string over_limit(size_t cap)
{
    return "(document): over the limit of " + std::to_string(cap) + " bytes";
}

// A GET whose body is kept as it arrives and broken off the moment it passes
// `cap`: a server cannot make it hold more than that, whatever it sends.
// `done` gets the response, the body, and whether it was cut off.
using Capped = std::function<void(const net::Response& r, const std::string& body, bool over)>;

void get_capped(const std::string& url, size_t cap, Capped done)
{
    struct State
    {
        std::string body;
        bool        over = false;
        net::Handle handle;   // to cancel with; let go of when done, which breaks the cycle through on_chunk
    };
    auto st = std::make_shared<State>();

    net::Request r(net::Method::Get, url);
    r.on_chunk = [st, cap](const uint8_t* data, size_t n) {
        if (st->over)
            return;
        if (st->body.size() + n > cap)
        {
            st->over = true;
            std::string().swap(st->body);
            st->handle.cancel();
            return;
        }
        st->body.append((const char*)data, n);
    };
    // Chunks come on the frame thread, which is this one: none before the
    // handle is kept.
    st->handle = net::send(r, [st, done](const net::Response& resp) {
        st->handle = net::Handle();
        if (done)
            done(resp, st->body, st->over);
    });
}

// The detached signature beside a document: "<path>.sig", with the query and
// fragment kept after it ("home.json?v=2" -> "home.json.sig?v=2").
std::string sig_url(const std::string& url)
{
    const size_t cut = url.find_first_of("?#");
    if (cut == std::string::npos)
        return url + ".sig";
    return url.substr(0, cut) + ".sig" + url.substr(cut);
}

} // namespace

void fetch(const std::string& url, Loaded done, Store* store, const BuildLimits& limits)
{
    // Plain http carries a document anyone on the way may rewrite, and
    // dil::net refuses it anyway (the request sets no tls.allow_cleartext):
    // said here, in the document's words, before anything is sent.
    if (url.rfind("http://", 0) == 0)
    {
        fail(done, "(network): " + url + ": a document over plain http is refused; use https");
        return;
    }
    const size_t cap = limits.max_bytes;
    get_capped(url, cap, [url, done, store, limits, cap](const net::Response& r, const std::string& body, bool over) {
        if (over)
        {
            fail(done, over_limit(cap));
            return;
        }
        if (!r.ok())
        {
            fail(done, "(network): " + url + ": " + failure(r));
            return;
        }
        const std::string header = r.header("X-Dil-Signature");
        if (!has_trusted_key() || !header.empty())
        {
            finish(body, header, done, store, limits);
            return;
        }
        // No header: the signature beside the document. 64 bytes raw, or its
        // base64 with a line end: a few hundred bytes are plenty.
        auto        doc = std::make_shared<std::string>(body);
        std::string where = sig_url(url);
        get_capped(where, 1024, [where, doc, done, store, limits](const net::Response& s, const std::string& sig,
                                                                  bool sig_over) {
            if (sig_over)
            {
                fail(done, "(signature): " + where + ": not a signature (over 1024 bytes)");
                return;
            }
            if (!s.ok())
            {
                fail(done, "(signature): " + where + ": " + failure(s));
                return;
            }
            finish(*doc, sig, done, store, limits);
        });
    });
}

} // namespace dyn

// Host { source: "https://..." }: dilc calls this when `source` may be an
// address, which is what links this file -- and dil::net -- into the app.
void Host::allow_network()
{
    fetcher_ = [](Host& h, const std::string& url, uint32_t seq) {
        std::shared_ptr<Host*> alive = h.alive_token();
        dyn::fetch(url, [alive, seq](std::unique_ptr<dyn::Tree> t, const dyn::BuildReport& r) {
            if (Host* host = *alive)
                host->finish_load(std::move(t), r, seq);
        });
    };
}

} // namespace dil
