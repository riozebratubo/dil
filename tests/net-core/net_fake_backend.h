// A backend that is not a network: what the dil::net unit test performs its
// requests against.
//
// dil_net.cpp is the whole of dil::net that is worth testing without a phone
// -- the pool, the completion queue, the redirect rule, the retry rule,
// cancellation, streaming, progress, files -- and every one of those is
// reached through backend::perform(). Supplying that here rather than linking
// dil_net_desktop.cpp means the test can have a server that is slow when it
// wants one, that fails twice and then works, that redirects, that sets a
// cookie, and that sends ten megabytes, all in a few milliseconds and with no
// network in the room.
//
// The behaviour is chosen by the URL's path:
//
//   /ok               200, body "hello"
//   /echo             200, the request's body sent back (exercises pull)
//   /big/<n>          200, n bytes, in blocks (exercises push and progress)
//   /slow/<ms>        200 after ms, checking cancellation every 10 ms
//   /flaky/<n>        Error::Io for the first n attempts, then 200
//   /status/<code>    that status, with Retry-After: 0 for a 503
//   /redirect/<n>     302 to /redirect/<n-1>, and /redirect/0 is /ok
//   /elsewhere        302 to https://other.example/ok, another origin
//   /r307, /r308      that status to /echo: the method and the body go on
//   /see-other        303 to /seen
//   /resume/<how>     a 20-byte file that honours Range (with Content-Range):
//                     "fail-first" answers its first call 503 with a page;
//                     "breaks" cuts its first answer (200) after 8 bytes and
//                     its second (206) after 6 more, with Error::Io
//   /setcookie        200 with a Set-Cookie header, taken from the query
//   /seen             200, and what the last request carried is recorded
//   /json/<name>      200, application/json, one of the documents below --
//                     what the .req mapping test reads
//   /auth/...         a server that asks for Digest or Basic (user "calibre",
//                     password "secret"); see fake::auth() below
//   /firstbyte/<ms>   says nothing for ms, then 200 -- and, unlike /slow, it
//                     can only be interrupted by the backend's abort
//   /stall/<a>/<b>    answers after a ms, sends half the body, goes silent for
//                     b ms, then sends the rest; also abort-only
//   anything else     Error::Unsupported, as the real desktop backend does
#pragma once

#include "dil/net/dil_net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <algorithm>
#include <string>
#include <thread>
#include <vector>

namespace fake {

// What the last request that reached the backend looked like: the Client tests
// read this to see what it actually added.
struct Seen
{
    std::mutex            m;
    dil::net::Method      method = dil::net::Method::Get;
    std::string           url;
    dil::net::Headers     headers;
    std::string           body;
    int                   requests = 0;
    int                   read_timeout_ms = -1;   // what the platform would have been told
};

inline Seen& seen()
{
    static Seen s;
    return s;
}

// How many /slow requests are being answered right now, and the most there
// have been at once since reset(): two requests that ran side by side reach 2
// whatever the clock and the machine's load did meanwhile.
inline std::atomic<int>& slow_now()
{
    static std::atomic<int> n{ 0 };
    return n;
}

inline std::atomic<int>& slow_peak()
{
    static std::atomic<int> n{ 0 };
    return n;
}

// How many times each /flaky path has been asked for, so "fail twice, then
// work" is a thing the test can ask for.
inline std::atomic<int>& attempts()
{
    static std::atomic<int> n{ 0 };
    return n;
}

// The network, as the test says it is: what backend::reachability() answers,
// and a way to say it changed. `watching` is how the test sees that the core
// put the watch up and took it down again.
struct Net
{
    std::mutex   m;
    bool         answer   = true;    // false = the platform cannot be asked
    bool         online   = true;
    bool         metered  = false;
    int          transport = (int)dil::net::Transport::Wifi;
    bool         watching = false;
    int          queries  = 0;
    void (*changed)()     = nullptr;

    // What backend::reachability_foreground() was last told, and how often.
    bool foreground       = true;
    int  foreground_calls = 0;
};

inline Net& net()
{
    static Net n;
    return n;
}

// Say the network is now this, and tell the core to come and look.
inline void set_network(bool online, bool metered, dil::net::Transport t)
{
    void (*tell)() = nullptr;
    {
        Net& n = net();
        std::lock_guard<std::mutex> lock(n.m);
        n.online    = online;
        n.metered   = metered;
        n.transport = (int)t;
        tell        = n.changed;
    }
    if (tell)
        tell();   // as a netlink event or a WinHTTP callback would
}

// The authentication server's memory: what it has asked and what it has let
// through, so a test can say "one 401 and then eleven authorised requests".
struct Auth
{
    std::mutex            m;
    int                   challenges = 0;     // 401s sent
    int                   accepted   = 0;     // 200s to an answer
    int                   requests   = 0;     // every request that reached /auth
    std::vector<unsigned> ncs;                // the nc of each accepted Digest answer
    std::string           last_authorization;
    std::string           last_algorithm;     // what the last accepted answer used
    int                   serial = 0;         // the current nonce is "nonce<serial>"
    bool                  stale_next = false; // the next answer is refused as stale
    bool                  forget_next = false;// ...or refused as unknown, with no stale flag
    std::string           password = "secret";
};

inline Auth& auth()
{
    static Auth a;
    return a;
}

// How many requests each abort-only path has seen, and whether the backend was
// told to stop -- what the timeout tests read.
struct Slow
{
    std::atomic<int> aborted{ 0 };
    std::atomic<int> finished{ 0 };
};

inline Slow& slow()
{
    static Slow s;
    return s;
}

// How many times /resume/... was asked, since the last reset().
inline std::atomic<int>& resume_calls()
{
    static std::atomic<int> n{ 0 };
    return n;
}

inline void reset()
{
    attempts().store(0);
    resume_calls().store(0);
    slow_peak().store(0);
    Seen& s = seen();
    std::lock_guard<std::mutex> lock(s.m);
    s.requests = 0;
    s.url.clear();
    s.headers.clear();
    s.body.clear();
}

} // namespace fake

namespace dil {
namespace net {
namespace backend {

namespace {

inline std::string path_of(const std::string& url)
{
    Url u;
    return Url::parse(url, u) ? u.path : std::string();
}

inline std::string query_of(const std::string& url)
{
    Url u;
    return Url::parse(url, u) ? u.query : std::string();
}

// The number at the end of "/big/1024".
inline long tail_number(const std::string& path)
{
    const size_t slash = path.rfind('/');
    if (slash == std::string::npos)
        return -1;
    return atol(path.c_str() + slash + 1);
}

// Everything the request has to send, drained through pull the way a real
// backend does, reporting progress as it goes.
inline std::string drain(const Request& r, Transfer& t)
{
    std::string out;
    if (!t.pull)
        return r.body;

    char    block[4096];
    int64_t total = 0;
    for (;;)
    {
        const size_t n = t.pull(t.ctx, (uint8_t*)block, sizeof block);
        if (n == 0)
            break;
        out.append(block, n);
        total += (int64_t)n;
        if (t.sent)
            t.sent(t.ctx, total, t.length);
    }
    return out;
}

// Hands `body` to the core in blocks, which is what makes a chunk handler, a
// download to a file and a progress bar all real here.
inline void deliver(Transfer& t, const std::string& body)
{
    const int64_t total = (int64_t)body.size();
    // The status line and headers are in, as a real backend says before the
    // first byte of the body.
    if (t.answering)
        t.answering(t.ctx);
    if (t.received)
        t.received(t.ctx, 0, total);

    size_t at = 0;
    while (at < body.size())
    {
        if (t.cancelled && t.cancelled(t.ctx))
            return;
        const size_t n = body.size() - at < 4096 ? body.size() - at : 4096;
        if (t.push && !t.push(t.ctx, (const uint8_t*)body.data() + at, n))
            return;
        at += n;
        if (t.received)
            t.received(t.ctx, (int64_t)at, total);
    }
}

//-- waits only an abort can end ----------------------------------------------
//
// What a socket blocked in read is: nothing polls cancelled() while it waits,
// so the only thing that gets it out is the backend's abort, which is exactly
// how the two-phase timeout and a cancel reach a real backend.

struct AbortFlag
{
    std::atomic<bool> hit{ false };
};

inline void abort_flag_fn(void* p) { ((AbortFlag*)p)->hit.store(true); }

struct Registration
{
    Transfer& t;
    AbortFlag flag;
    explicit Registration(Transfer& tr)
        : t(tr)
    {
        if (t.abortable)
            t.abortable(t.ctx, &flag, &abort_flag_fn);
    }
    ~Registration()
    {
        if (t.abortable)
            t.abortable(t.ctx, nullptr, nullptr);
    }

    // False if the wait was cut short.
    bool wait(long ms)
    {
        // By the clock, not by counting sleeps: on Windows a 5 ms sleep is a
        // frame long, and a count of them runs three times too slow.
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < until)
        {
            if (flag.hit.load())
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return !flag.hit.load();
    }
};

//-- the authentication server ------------------------------------------------

inline std::string target_of(const std::string& url)
{
    Url u;
    if (!Url::parse(url, u))
        return "/";
    return u.query.empty() ? u.path : u.path + "?" + u.query;
}

// name=value, name="value", comma separated: what a Digest Authorization
// header carries after the scheme.
inline std::vector<std::pair<std::string, std::string>> params_of(const std::string& s)
{
    std::vector<std::pair<std::string, std::string>> out;
    size_t                                           i = 0;
    while (i < s.size())
    {
        while (i < s.size() && (s[i] == ' ' || s[i] == ','))
            ++i;
        const size_t ns = i;
        while (i < s.size() && s[i] != '=')
            ++i;
        std::string name = s.substr(ns, i - ns);
        if (i < s.size())
            ++i;
        std::string val;
        if (i < s.size() && s[i] == '"')
        {
            ++i;
            while (i < s.size() && s[i] != '"')
            {
                if (s[i] == '\\' && i + 1 < s.size())
                    ++i;
                val += s[i++];
            }
            if (i < s.size())
                ++i;
        }
        else
        {
            const size_t vs = i;
            while (i < s.size() && s[i] != ',')
                ++i;
            val = s.substr(vs, i - vs);
        }
        out.push_back({ name, val });
    }
    return out;
}

inline std::string param(const std::vector<std::pair<std::string, std::string>>& p,
                         const char* name)
{
    for (const auto& kv : p)
        if (kv.first == name)
            return kv.second;
    return std::string();
}

// /auth/<mode> -- a server that wants user "calibre" and the current
// password ("secret" until /auth/password/<x> says otherwise):
//
//   md5 | sha256 | sess    Digest with that algorithm, qop=auth
//   legacy                 Digest, MD5, no qop (RFC 2069)
//   both                   two Digest challenges, MD5 and then SHA-256
//   any                    a Basic challenge and an MD5 Digest one
//   basic                  Basic only
//   expire                 (control) the nonce goes stale: the next answer is
//                          refused with stale=true and a new nonce
//   restart                (control) the server forgets its nonces: the next
//                          answer is refused with a new nonce and no stale
//   password/<x>           (control) the password becomes <x>
inline void serve_auth(const Request& r, const std::string& mode, Response& out, Transfer& t)
{
    fake::Auth&                 a = fake::auth();
    std::lock_guard<std::mutex> lock(a.m);

    auto ok = [&](const std::string& body) {
        out.status      = 200;
        out.status_text = "OK";
        out.headers.set("Content-Type", "text/plain");
        deliver(t, body);
    };

    // A redirect to another origin: what a Digest answer must not follow.
    if (mode == "hop")
    {
        out.status      = 302;
        out.status_text = "Found";
        out.headers.set("Location", "https://other.example/auth/md5");
        deliver(t, "moved");
        return;
    }

    if (mode == "expire")
    {
        a.stale_next = true;
        ++a.serial;
        return ok("expired");
    }
    if (mode == "restart")
    {
        a.forget_next = true;
        ++a.serial;
        return ok("restarted");
    }
    if (mode.compare(0, 9, "password/") == 0)
    {
        a.password = mode.substr(9);
        return ok("changed");
    }

    ++a.requests;
    const std::string header = r.headers.value("Authorization");
    a.last_authorization     = header;
    const std::string nonce  = "nonce" + std::to_string(a.serial);

    const bool offers_basic  = mode == "basic" || mode == "any";
    const bool offers_md5    = mode == "md5" || mode == "both" || mode == "any" || mode == "legacy";
    const bool offers_sha256 = mode == "sha256" || mode == "both";
    const bool offers_sess   = mode == "sess";

    auto challenge = [&](bool stale) {
        ++a.challenges;
        out.status      = 401;
        out.status_text = "Unauthorized";
        const std::string tail = std::string(", nonce=\"") + nonce + "\", opaque=\"op1\"" +
                                 (stale ? ", stale=true" : "");
        if (mode == "any")
            out.headers.add("WWW-Authenticate", "Basic realm=\"fake\"");
        if (offers_basic && mode == "basic")
            out.headers.add("WWW-Authenticate", "Basic realm=\"fake\"");
        if (mode == "legacy")
            out.headers.add("WWW-Authenticate", "Digest realm=\"fake\"" + tail);
        else if (offers_md5)
            out.headers.add("WWW-Authenticate",
                            "Digest realm=\"fake\", qop=\"auth,auth-int\", algorithm=MD5" + tail);
        if (offers_sha256)
            out.headers.add("WWW-Authenticate",
                            "Digest realm=\"fake\", qop=\"auth\", algorithm=SHA-256" + tail);
        if (offers_sess)
            out.headers.add("WWW-Authenticate",
                            "Digest realm=\"fake\", qop=\"auth\", algorithm=MD5-sess" + tail);
        out.headers.set("Content-Type", "text/plain");
        deliver(t, "no");
    };

    if (header.empty())
        return challenge(false);

    // Basic.
    if (header.compare(0, 6, "Basic ") == 0)
    {
        std::string decoded;
        base64_decode(header.substr(6), decoded);
        if (offers_basic && decoded == "calibre:" + a.password)
        {
            ++a.accepted;
            a.last_algorithm = "basic";
            return ok("basic ok");
        }
        return challenge(false);
    }

    if (header.compare(0, 7, "Digest ") != 0)
        return challenge(false);

    const auto        p      = params_of(header.substr(7));
    const std::string algo   = param(p, "algorithm").empty() ? "MD5" : param(p, "algorithm");
    const bool        qop    = param(p, "qop") == "auth";
    const std::string realm  = param(p, "realm");
    unsigned          nc     = (unsigned)strtoul(param(p, "nc").c_str(), nullptr, 16);

    const bool offered = (algo == "MD5" && (offers_md5)) || (algo == "SHA-256" && offers_sha256) ||
                         (algo == "MD5-sess" && offers_sess);
    if (!offered || param(p, "username") != "calibre" || realm != "fake")
        return challenge(false);

    if (param(p, "nonce") != nonce)
    {
        // A nonce this server no longer knows.
        const bool stale = a.stale_next;
        a.stale_next     = false;
        a.forget_next    = false;
        return challenge(stale);
    }

    if (param(p, "uri") != target_of(r.url))
        return challenge(false);

#ifdef FAKE_DIGEST
    // The suites that define this link dil_net_digest.cpp; the rest of them
    // include this header too and do not, and never ask for /auth.
    const std::string want = dil::net::digest_response(algo, "calibre", "fake", a.password,
                                                       method_name(r.method), target_of(r.url), nonce,
                                                       nc, param(p, "cnonce"), qop);
#else
    (void)qop;
    (void)nc;
    const std::string want = "(not linked)";
#endif
    if (param(p, "response") != want)
        return challenge(false);

    ++a.accepted;
    a.ncs.push_back(nc);
    a.last_algorithm = algo;
    ok("digest ok");
}

} // namespace

// Not inline, although this is a header: it is included by exactly one
// translation unit, and dil_net.cpp is linked against the symbol.
void perform(const Request& r, Response& out, Transfer& t)
{
    const std::string path = path_of(r.url);
    const std::string body = drain(r, t);

    {
        fake::Seen& s = fake::seen();
        std::lock_guard<std::mutex> lock(s.m);
        s.method  = r.method;
        s.url     = r.url;
        s.headers = r.headers;
        s.body    = body;
        s.read_timeout_ms = r.read_timeout_ms;
        ++s.requests;
    }

    auto answer = [&](int code, const char* text, const std::string& payload) {
        out.status      = code;
        out.status_text = text;
        out.headers.set("Content-Type", "text/plain");
        deliver(t, payload);
    };

    if (path == "/ok")
        return answer(200, "OK", "hello");

    if (path == "/echo")
        return answer(200, "OK", body);

    if (path.compare(0, 5, "/big/") == 0)
    {
        const long n = tail_number(path);
        return answer(200, "OK", std::string((size_t)(n < 0 ? 0 : n), 'x'));
    }

    // /slow/<ms> runs for that long. /pair/<ms> runs until another /slow/ or
    // /pair/ is running beside it (or <ms> passes): whether two ran side by side
    // without a wall-clock bet -- a loaded machine starting a worker thread
    // slower than a fixed sleep made /slow/ say "one at a time" when it was not.
    const bool pair = path.compare(0, 6, "/pair/") == 0;
    if (path.compare(0, 6, "/slow/") == 0 || pair)
    {
        struct Running
        {
            Running()
            {
                const int now = ++fake::slow_now();
                int peak = fake::slow_peak().load();
                while (now > peak && !fake::slow_peak().compare_exchange_weak(peak, now))
                {
                }
            }
            ~Running() { --fake::slow_now(); }
        } running;

        // Until a deadline rather than a count of sleeps: a 10 ms sleep is a
        // timer tick or more on Windows, and longer still on a loaded machine.
        const long ms  = tail_number(path);
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms < 0 ? 0 : ms);
        for (;;)
        {
            if (t.cancelled && t.cancelled(t.ctx))
            {
                out.error   = Error::Io;
                out.message = "the connection was closed";
                return;
            }
            const auto left = end - std::chrono::steady_clock::now();
            if (left <= std::chrono::steady_clock::duration::zero())
                break;
            if (pair && fake::slow_peak().load() >= 2)
                break;
            std::this_thread::sleep_for(std::min<std::chrono::steady_clock::duration>(
                left, std::chrono::milliseconds(10)));
        }
        return answer(200, "OK", "slow");
    }

    if (path.compare(0, 7, "/flaky/") == 0)
    {
        const long fails = tail_number(path);
        if (fake::attempts().fetch_add(1) < (int)fails)
        {
            out.error   = Error::Io;
            out.message = "the connection broke";
            return;
        }
        return answer(200, "OK", "eventually");
    }

    if (path.compare(0, 8, "/status/") == 0)
    {
        const long code = tail_number(path);
        if (code == 503)
            out.headers.set("Retry-After", "0");
        out.status      = (int)code;
        out.status_text = "Told So";
        deliver(t, "no");
        return;
    }

    if (path.compare(0, 10, "/redirect/") == 0)
    {
        const long n = tail_number(path);
        out.status      = 302;
        out.status_text = "Found";
        out.headers.set("Location", n <= 1 ? std::string("/ok")
                                           : std::string("/redirect/") + std::to_string(n - 1));
        deliver(t, "moved");
        return;
    }

    // A redirect off to another origin, for the rule that the request's own
    // Authorization and Cookie stay behind.
    if (path == "/r307" || path == "/r308")
    {
        out.status      = path == "/r307" ? 307 : 308;
        out.status_text = "Moved";
        out.headers.set("Location", "/echo");
        deliver(t, "moved");
        return;
    }

    if (path == "/see-other")
    {
        out.status      = 303;
        out.status_text = "See Other";
        out.headers.set("Location", "/seen");
        deliver(t, "moved");
        return;
    }

    // A file that changed since the .part was made (its ETag is "v2" now), on
    // a link that drops every whole-file answer after 8 bytes: a 206 comes
    // only to a Range whose If-Range names "v2".
    if (path == "/resume/changed")
    {
        const std::string content = "0123456789ABCDEFGHIJ";
        fake::resume_calls().fetch_add(1);
        const std::string range = r.headers.value("Range");
        size_t            from  = 0;
        if (range.compare(0, 6, "bytes=") == 0)
            from = (size_t)atol(range.c_str() + 6);
        out.headers.set("ETag", "\"v2\"");
        if (from > 0 && from < content.size() && r.headers.value("If-Range") == "\"v2\"")
        {
            out.status      = 206;
            out.status_text = "Partial Content";
            out.headers.set("Content-Range", "bytes " + std::to_string(from) + "-19/20");
            deliver(t, content.substr(from));
            return;
        }
        out.status      = 200;
        out.status_text = "OK";
        deliver(t, content.substr(0, 8));
        out.error   = Error::Io;
        out.message = "the connection dropped";
        return;
    }

    // The 20-byte file, with no validator, answering a Range at or past its
    // end as RFC 9110 says: 416, Content-Range "bytes */20".
    if (path == "/resume/shrunk")
    {
        const std::string content = "0123456789ABCDEFGHIJ";
        fake::resume_calls().fetch_add(1);
        const std::string range = r.headers.value("Range");
        size_t            from  = 0;
        if (range.compare(0, 6, "bytes=") == 0)
            from = (size_t)atol(range.c_str() + 6);
        if (from >= content.size())
        {
            out.status      = 416;
            out.status_text = "Range Not Satisfiable";
            out.headers.set("Content-Range", "bytes */20");
            deliver(t, "");
            return;
        }
        out.status      = from > 0 ? 206 : 200;
        out.status_text = from > 0 ? "Partial Content" : "OK";
        if (from > 0)
            out.headers.set("Content-Range", "bytes " + std::to_string(from) + "-19/20");
        deliver(t, content.substr(from));
        return;
    }

    if (path.compare(0, 8, "/resume/") == 0)
    {
        const std::string content = "0123456789ABCDEFGHIJ";
        const int         call    = fake::resume_calls().fetch_add(1);
        if (path == "/resume/fail-first" && call == 0)
        {
            out.status      = 503;
            out.status_text = "Busy";
            deliver(t, "<html>busy</html>");
            return;
        }
        size_t            from  = 0;
        const std::string range = r.headers.value("Range");
        if (range.compare(0, 6, "bytes=") == 0)
            from = (size_t)atol(range.c_str() + 6);
        if (from > content.size())
            from = content.size();
        std::string body = content.substr(from);
        if (from > 0)
        {
            out.status      = 206;
            out.status_text = "Partial Content";
            out.headers.set("Content-Range", "bytes " + std::to_string(from) + "-19/20");
        }
        else
        {
            out.status      = 200;
            out.status_text = "OK";
        }
        const bool cut = path == "/resume/breaks" && call < 2;
        if (cut)
            body = body.substr(0, call == 0 ? 8 : 6);
        deliver(t, body);
        if (cut)
        {
            out.error   = Error::Io;
            out.message = "the connection dropped";
        }
        return;
    }

    if (path == "/elsewhere")
    {
        out.status      = 302;
        out.status_text = "Found";
        out.headers.set("Location", "https://other.example/ok");
        deliver(t, "moved");
        return;
    }

    if (path == "/setcookie")
    {
        out.status      = 200;
        out.status_text = "OK";
        out.headers.add("Set-Cookie", percent_decode(query_of(r.url)));
        deliver(t, "set");
        return;
    }

    if (path == "/seen")
        return answer(200, "OK", "seen");

    if (path.compare(0, 6, "/auth/") == 0)
    {
        serve_auth(r, path.substr(6), out, t);
        return;
    }

    // Says nothing for ms, and can only be stopped by the backend's abort.
    if (path.compare(0, 11, "/firstbyte/") == 0)
    {
        Registration reg(t);
        if (!reg.wait(tail_number(path)))
        {
            fake::slow().aborted.fetch_add(1);
            out.error   = Error::Io;
            out.message = "the connection was closed";
            return;
        }
        fake::slow().finished.fetch_add(1);
        return answer(200, "OK", "late");
    }

    // /stall/<a>/<b>: the answer begins after a ms, half the body comes at
    // once, and then nothing for b ms.
    if (path.compare(0, 7, "/stall/") == 0)
    {
        const std::string rest  = path.substr(7);
        const size_t      slash = rest.find('/');
        const long        first = atol(rest.c_str());
        const long        gap   = slash == std::string::npos ? 0 : atol(rest.c_str() + slash + 1);

        Registration reg(t);
        if (!reg.wait(first))
        {
            fake::slow().aborted.fetch_add(1);
            out.error   = Error::Io;
            out.message = "the connection was closed";
            return;
        }
        out.status      = 200;
        out.status_text = "OK";
        out.headers.set("Content-Type", "text/plain");
        if (t.answering)
            t.answering(t.ctx);

        const std::string half(2048, 'x');
        if (t.received)
            t.received(t.ctx, 0, 4096);
        if (t.push)
            t.push(t.ctx, (const uint8_t*)half.data(), half.size());
        if (t.received)
            t.received(t.ctx, 2048, 4096);

        if (!reg.wait(gap))
        {
            fake::slow().aborted.fetch_add(1);
            out.error   = Error::Io;
            out.message = "the connection was closed";
            out.body.clear();
            return;
        }
        if (t.push)
            t.push(t.ctx, (const uint8_t*)half.data(), half.size());
        if (t.received)
            t.received(t.ctx, 4096, 4096);
        fake::slow().finished.fetch_add(1);
        return;
    }

    // The documents the .req mapping test maps. Fixed text rather than
    // anything generated: what each one is for is being read wrongly in
    // exactly one way.
    if (path.compare(0, 6, "/json/") == 0)
    {
        const std::string name = path.substr(6);
        std::string       doc;

        if (name == "person")
            doc = R"({"person":{"age":42,"name":"Ada","score":1.5,"active":true,)"
                  R"("home":{"city":"Lisbon","zip":"1000-001"},)"
                  R"("tags":[{"name":"red","weight":1},{"name":"green","weight":2}],)"
                  R"("words":["one","two"]},"extra":"ignored"})";
        else if (name == "loose")
            // Everything quoted, a bool as 1, a number where a string was
            // declared, and the optional members simply absent.
            doc = R"({"person":{"age":"42","name":7,"score":"1.5","active":1,"rank":null,)"
                  R"("home":{"city":"Porto"},"tags":[],"words":[]}})";
        else if (name == "nomember")
            doc = R"({"person":{"name":"Ada","score":1.5,"active":true,)"
                  R"("tags":[],"words":[]}})";
        else if (name == "wrong")
            doc = R"({"person":{"age":{"no":1},"name":"Ada","score":1.5,"active":true,)"
                  R"("tags":[],"words":[]}})";
        else if (name == "null")
            // A null is an absent member: the declared default covers it.
            doc = R"({"person":{"age":null,"name":null,"score":null,"active":null,)"
                  R"("tags":[],"words":[]}})";
        else if (name == "notobject")
            doc = R"([1, 2, 3])";
        else if (name == "bad")
            doc = "{this is not json";
        else if (name == "people")
            doc = R"({"people":[{"id":"a","name":"Ann","age":30},)"
                  R"({"id":"b","name":"Bob","age":40}]})";
        else if (name == "people2")
            // One row gone, one kept, one new: what `key` merges.
            doc = R"({"people":[{"id":"b","name":"Bobby","age":41},)"
                  R"({"id":"c","name":"Cid","age":50}]})";
        else if (name == "nopeople")
            doc = R"({"nothing":true})";
        else if (name == "badrow")
            doc = R"({"people":[{"id":"a","name":"Ann","age":30},{"id":"b","age":40}]})";
        else
            doc = R"({"hello":"world","n":7,"deep":{"list":[1,2,3]}})";

        out.status      = 200;
        out.status_text = "OK";
        out.headers.set("Content-Type", "application/json");
        deliver(t, doc);
        return;
    }

    out.error   = Error::Unsupported;
    out.message = "the fake backend has no " + path;
}

bool log_enabled() { return false; }
void log(const char*) {}

//-- reachability -------------------------------------------------------------

bool reachability(Reachability& out)
{
    fake::Net& n = fake::net();
    std::lock_guard<std::mutex> lock(n.m);
    ++n.queries;
    if (!n.answer)
        return false;
    out.online    = n.online;
    out.metered   = n.metered;
    out.transport = (Transport)n.transport;
    return true;
}

void watch_reachability(void (*changed)())
{
    fake::Net& n = fake::net();
    std::lock_guard<std::mutex> lock(n.m);
    n.changed  = changed;
    n.watching = true;
}

void unwatch_reachability()
{
    fake::Net& n = fake::net();
    std::lock_guard<std::mutex> lock(n.m);
    n.changed  = nullptr;
    n.watching = false;
}

// A real backend that polls stops while the app is off screen; this one just
// remembers what it was told, so the test can check that it was told.
void reachability_foreground(bool visible)
{
    fake::Net& n = fake::net();
    std::lock_guard<std::mutex> lock(n.m);
    n.foreground = visible;
    ++n.foreground_calls;
}

} // namespace backend
} // namespace net
} // namespace dil
