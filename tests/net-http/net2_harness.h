// The host test harness: the runtime calls dil::net makes, stubbed, and
// a backend that is not a network.
//
// Unlike tests/net-core/net_fake_backend.h, whose server is a fixed list of
// paths, the server here is written by each test: `fake2::on("/path", fn)`
// installs a route that fills in the Response for a request, and the backend
// streams its body through the Transfer the core handed it, exactly as a real
// backend would. Every request that reached it is kept, so a test can ask what
// went out -- the headers a cache added, the Cookie a jar sent, how many times
// the server was asked at all.
//
// One translation unit includes it; the functions are defined here, not inline,
// because dil_net.cpp links against backend::perform() and friends.
#pragma once

#include "dil/net/dil_net.h"
#include "dil/runtime/dil_screen.h"

#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

//-----------------------------------------------------------------------------
// The runtime, as far as dil::net reaches it
//-----------------------------------------------------------------------------

namespace dil {

static void (*g_hook[16])() = {};
static int g_hooks          = 0;

void wake_host() {}

void add_frame_task_hook(void (*run)())
{
    if (g_hooks < 16)
        g_hook[g_hooks++] = run;
}

void run_frame_tasks()
{
    for (int i = 0; i < g_hooks; ++i)
        g_hook[i]();
}

namespace app {
State state() { return State::Active; }
} // namespace app

} // namespace dil

//-----------------------------------------------------------------------------
// The fake server
//-----------------------------------------------------------------------------

namespace fake2 {

using Route = std::function<void(const dil::net::Request& r, dil::net::Response& out)>;

struct Server
{
    std::mutex                           m;
    std::map<std::string, Route>         routes;   // exact path, or a prefix ending in '*'
    std::vector<dil::net::Request>       seen;     // every request, headers and body as sent
    std::vector<std::string>             bodies;   // the body each one pulled
};

inline Server& server()
{
    static Server s;
    return s;
}

inline void reset()
{
    Server&                     s = server();
    std::lock_guard<std::mutex> lock(s.m);
    s.routes.clear();
    s.seen.clear();
    s.bodies.clear();
}

inline void on(const std::string& path, Route r)
{
    Server&                     s = server();
    std::lock_guard<std::mutex> lock(s.m);
    s.routes[path] = std::move(r);
}

inline int hits()
{
    Server&                     s = server();
    std::lock_guard<std::mutex> lock(s.m);
    return (int)s.seen.size();
}

inline dil::net::Request last()
{
    Server&                     s = server();
    std::lock_guard<std::mutex> lock(s.m);
    return s.seen.empty() ? dil::net::Request() : s.seen.back();
}

// Until the handle has finished and its handler has run.
inline void wait(dil::net::Handle& h)
{
    for (int i = 0; i < 2000 && !h.finished(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    dil::net::pump();
}

// A synchronous request, pumping afterwards so frame-thread hooks (a jar's
// flush, a cache's bookkeeping) have run.
inline dil::net::Response fetch(const dil::net::Request& r)
{
    dil::net::Response out = dil::net::send(r);
    dil::run_frame_tasks();
    return out;
}

} // namespace fake2

namespace dil {
namespace net {
namespace backend {

void perform(const Request& r, Response& out, Transfer& t)
{
    Url u;
    Url::parse(r.url, u);

    // The body, pulled as a real backend would.
    std::string body;
    if (t.pull)
    {
        uint8_t buf[4096];
        for (;;)
        {
            const size_t n = t.pull(t.ctx, buf, sizeof buf);
            if (!n)
                break;
            body.append((const char*)buf, n);
        }
    }
    else
        body = r.body;
    if (t.sent)
        t.sent(t.ctx, (int64_t)body.size(), (int64_t)body.size());

    fake2::Route route;
    {
        fake2::Server&              s = fake2::server();
        std::lock_guard<std::mutex> lock(s.m);
        s.seen.push_back(r);
        s.bodies.push_back(body);
        auto it = s.routes.find(u.path);
        if (it == s.routes.end())
            for (auto& kv : s.routes)
                if (!kv.first.empty() && kv.first.back() == '*' &&
                    u.path.compare(0, kv.first.size() - 1, kv.first, 0, kv.first.size() - 1) == 0)
                    it = s.routes.find(kv.first);
        if (it != s.routes.end())
            route = it->second;
    }

    Response answer;
    if (!route)
    {
        answer.status      = 404;
        answer.status_text = "Not Found";
    }
    else
    {
        route(r, answer);
    }

    if (answer.error != Error::None)
    {
        out.error   = answer.error;
        out.message = answer.message;
        return;
    }

    out.status      = answer.status;
    out.status_text = answer.status_text.empty() ? "OK" : answer.status_text;
    out.headers     = answer.headers;
    if (!out.headers.has("Content-Length") && r.method != Method::Head)
        out.headers.set("Content-Length", std::to_string(answer.body.size()));
    if (t.answering)
        t.answering(t.ctx);

    const int64_t total = (int64_t)answer.body.size();
    if (t.received)
        t.received(t.ctx, 0, total);
    if (r.method == Method::Head)
        return;
    size_t at = 0;
    while (at < answer.body.size())
    {
        if (t.cancelled && t.cancelled(t.ctx))
            return;
        const size_t n = std::min<size_t>(1000, answer.body.size() - at);
        if (t.push && !t.push(t.ctx, (const uint8_t*)answer.body.data() + at, n))
            return;
        at += n;
        if (t.received)
            t.received(t.ctx, (int64_t)at, total);
    }
}

bool log_enabled() { return false; }
void log(const char*) {}

bool reachability(Reachability&) { return false; }
void watch_reachability(void (*)()) {}
void unwatch_reachability() {}
void reachability_foreground(bool) {}

} // namespace backend
} // namespace net
} // namespace dil
