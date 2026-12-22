// net_unit_test.cpp ported onto dil/test. Same URL,
// escaping, Headers, request-machinery, base64, pool, redirect, streaming,
// cancel, retry, Client, body, cookie and reachability checks, now DIL_TESTs
// with dil/test's own runner instead of a hand-rolled tally.
// net_unit_test.cpp/net-unit-test.ps1 stay as they are.
//
// No DIL, no dilc, no window. dil::wake_host() and dil::add_frame_task_hook()
// are stubbed here, exactly as the original stubbed them, rather than linking
// dil.cpp -- and for the same reason, this keeps its own stubs rather than
// dil/test's dil_test_host.cpp: the checks below read dil::g_wakes and
// dil::g_hooks, which dil_test_host.cpp's own stand-ins do not keep.
//
//   .\tests\net-core\net-unit-dtest.ps1
//
// Registration order matters here, and is why every DIL_TEST below appears in
// the same order net_unit_test.cpp's main() called them: test_round_trip
// checks that exactly one frame-task hook is installed (dil::net's own), and
// the cookie jar and the reachability watch each install one of their own the
// first time they are used -- so nothing that touches either may run first.
// dil::test::run()'s default order is registration order, which for one
// translation unit is textual order.

#include "dil/net/dil_net.h"

#include "dil/runtime/dil_screen.h"
#include "dil/runtime/dil_settings.h"

#include "dil/test/dil_test.h"

#include "net_fake_backend.h"

#include <chrono>
#include <thread>

using namespace dil::net;

//-----------------------------------------------------------------------------
// The two runtime calls dil_net.cpp makes
//-----------------------------------------------------------------------------

namespace dil {

int g_wakes = 0;
int g_hooks = 0;

// The hooks, kept rather than counted, so the test can be the host: reachability
// is delivered through one of these rather than through dil::net::pump().
static void (*g_hook[8])() = {};

void wake_host() { ++g_wakes; }

void add_frame_task_hook(void (*run)())
{
    if (g_hooks < 8)
        g_hook[g_hooks] = run;
    ++g_hooks;
}

// What dil::Application does at the top of every frame it draws.
void run_frame_tasks()
{
    for (int i = 0; i < g_hooks && i < 8; ++i)
        if (g_hook[i])
            g_hook[i]();
}

// dil_net_status.cpp asks the runtime whether the app is on screen, so that a
// backend which has to poll does not poll into an empty room. The real one is
// in dil_screen.cpp, which would drag in the whole runtime; this is the test
// being the host, as with the two above.
namespace app {

static State g_state = State::Active;

State state() { return g_state; }

} // namespace app

} // namespace dil

//-----------------------------------------------------------------------------

namespace {

// A file in build/net-unit-dtest (the script's work dir), named from the
// repository root -- up from this source to the folder that has build/ --
// rather than from wherever the test was started: under all of
// tests\dil-test.ps1 at once the relative names failed (2026-10-24).
std::string work_file(const char* name)
{
    std::string here = __FILE__;
    for (size_t cut; (cut = here.find_last_of("/\\")) != std::string::npos;)
    {
        here = here.substr(0, cut);
        if (FILE* f = fopen((here + "/tests/net-core/net_unit_dtest.cpp").c_str(), "rb"))
        {
            fclose(f);
            return here + "/build/net-unit-dtest/" + name;
        }
    }
    return std::string("build/net-unit-dtest/") + name;
}

void check(bool cond, const char* what) { EXPECT2(cond, what); }

void check_str(const std::string& got, const char* want, const char* what)
{
    EXPECT2(got == want, std::string(what) + " -- got '" + got + "', want '" + want + "'");
}

void check_str(const std::string& got, const std::string& want, const char* what)
{
    check_str(got, want.c_str(), what);
}

void check_int(int got, int want, const char* what)
{
    EXPECT2(got == want, std::string(what) + " -- got " + std::to_string(got) + ", want " +
                             std::to_string(want));
}

} // namespace

//-----------------------------------------------------------------------------
// URLs
//-----------------------------------------------------------------------------

DIL_TEST(Net, parse)
{
    Url u;

    check(Url::parse("https://example.com/a/b?x=1&y=2#frag", u), "a full URL parses");
    check_str(u.scheme, "https", "scheme");
    check_str(u.host, "example.com", "host");
    check_int(u.port, 0, "no explicit port");
    check_int(u.effective_port(), 443, "https defaults to 443");
    check_str(u.path, "/a/b", "path");
    check_str(u.query, "x=1&y=2", "query without the ?");
    check_str(u.fragment, "frag", "fragment without the #");
    check(u.secure(), "https is secure");

    check(Url::parse("HTTP://Example.COM:8080", u), "scheme and host are lowered");
    check_str(u.scheme, "http", "scheme lowered");
    check_str(u.host, "example.com", "host lowered");
    check_int(u.port, 8080, "explicit port");
    check_str(u.path, "/", "an empty path becomes /");
    check(!u.secure(), "http is not secure");
    check_str(u.origin(), "http://example.com:8080", "origin keeps a non-default port");

    check(Url::parse("https://user:pa%20ss@host.tld/x", u), "userinfo parses");
    check_str(u.user, "user", "user");
    check_str(u.password, "pa ss", "password is unescaped");
    check_str(u.host, "host.tld", "host after userinfo");

    check(Url::parse("https://[2001:db8::1]:8443/v", u), "an IPv6 literal parses");
    check_str(u.host, "[2001:db8::1]", "IPv6 keeps its brackets");
    check_int(u.port, 8443, "IPv6 port is the one after the bracket");

    check(!Url::parse("/just/a/path", u), "a relative reference is not a URL");
    check(!Url::parse("example.com/x", u), "a bare host is not a URL");
    check(!Url::parse("https://", u), "a URL with no host is not a URL");
    check(!Url::parse("https://host:99999/", u), "a port over 65535 is refused");
    check(!Url::parse("https://host:abc/", u), "a non-numeric port is refused");

    // str() puts back what parse() took apart.
    check(Url::parse("https://example.com:443/a?b=c#d", u), "round trip parses");
    check_str(u.str(), "https://example.com/a?b=c#d", "str() drops the default port");
}

DIL_TEST(Net, resolve)
{
    Url base, out;
    check(Url::parse("https://example.com/dir/page?q=1", base), "base parses");

    check(Url::resolve(base, "https://other.tld/x", out), "an absolute reference resolves");
    check_str(out.str(), "https://other.tld/x", "absolute wins outright");

    check(Url::resolve(base, "/root", out), "a rooted path resolves");
    check_str(out.str(), "https://example.com/root", "rooted path replaces the path and drops the query");

    check(Url::resolve(base, "next", out), "a relative path resolves");
    check_str(out.str(), "https://example.com/dir/next", "relative to the base's directory");

    check(Url::resolve(base, "../up", out), "a .. reference resolves");
    check_str(out.str(), "https://example.com/up", ".. is flattened away");

    check(Url::resolve(base, "./here/./there", out), "a . reference resolves");
    check_str(out.str(), "https://example.com/dir/here/there", ". segments are dropped");

    check(Url::resolve(base, "//cdn.tld/asset", out), "a scheme-relative reference resolves");
    check_str(out.str(), "https://cdn.tld/asset", "the scheme is inherited, nothing else is");

    check(Url::resolve(base, "?q=2", out), "a query-only reference resolves");
    check_str(out.str(), "https://example.com/dir/page?q=2", "the path stays, the query is replaced");

    check(Url::resolve(base, "#top", out), "a fragment-only reference resolves");
    check_str(out.str(), "https://example.com/dir/page?q=1#top", "the path and the query stay (RFC 3986 5.2.2)");
    // 2026-11-02i, RFC 3986: an empty reference is the base without its
    // fragment, and one with a scheme of its own is absolute -- "mailto:x" is
    // no URL a request can go to, not a path to glue onto the base's.
    {
        Url with_frag;
        check(Url::parse("https://example.com/dir/page?q=1#old", with_frag), "a base with a fragment parses");
        check(Url::resolve(with_frag, "", out), "an empty reference resolves");
        check_str(out.str(), "https://example.com/dir/page?q=1", "an empty reference drops the fragment");
        check(Url::resolve(with_frag, "#new", out), "a fragment replaces a fragment");
        check_str(out.str(), "https://example.com/dir/page?q=1#new", "the fragment is the reference's");
    }
    check(!Url::resolve(base, "mailto:someone@example.com", out), "a reference with another scheme is not resolved");
    check(!Url::resolve(base, "g:h", out), "g:h is absolute (RFC 3986 5.4.1)");

    // RFC 3986's remove_dot_segments, which dilc's printed .http/.curl
    // (dil_req_emit.cpp's joined_url) restates: a rooted path is flattened
    // too, and a last "." or ".." leaves its directory (dilc review
    // 2026-10-28b).
    check(Url::resolve(base, "/a/../b", out), "a rooted .. reference resolves");
    check_str(out.str(), "https://example.com/b", "a rooted path is flattened too");
    check(Url::resolve(base, "..", out), "a bare .. resolves");
    check_str(out.str(), "https://example.com/", "a last .. ends on its directory");
    check(Url::resolve(base, "x/.", out), "a last . resolves");
    check_str(out.str(), "https://example.com/dir/x/", "a last . ends on its directory");
}

DIL_TEST(Net, escaping)
{
    check_str(percent_encode("a b&c=d"), "a%20b%26c%3Dd", "a space and the separators are escaped");
    check_str(percent_encode("-_.~"), "-_.~", "the unreserved set is kept");
    check_str(percent_encode("/a/b", "-_.~/"), "/a/b", "keep can be widened");
    check_str(percent_encode("\xC3\xA9"), "%C3%A9", "UTF-8 is escaped byte by byte");

    check_str(percent_decode("a%20b%26c"), "a b&c", "escapes decode");
    check_str(percent_decode("100%"), "100%", "a stray % is left alone");
    check_str(percent_decode("%zz"), "%zz", "a bad escape is left alone");
    check_str(percent_decode(percent_encode("everything: /?#[]@!$&'()*+,;=")),
              "everything: /?#[]@!$&'()*+,;=", "encode then decode round trips");

    Fields f{ { "q", "a b" }, { "n", "1" } };
    check_str(query_string(f), "q=a%20b&n=1", "a query is built and escaped");

    Url u;
    check(Url::parse("https://h/x", u), "url for add_param parses");
    u.add_param("a", "1");
    u.add_param("b", "two words");
    check_str(u.query, "a=1&b=two%20words", "add_param appends with &");
}

//-----------------------------------------------------------------------------
// Headers
//-----------------------------------------------------------------------------

DIL_TEST(Net, headers)
{
    Headers h;
    h.set("Content-Type", "text/plain");
    h.add("Set-Cookie", "a=1");
    h.add("set-cookie", "b=2");

    check_int((int)h.size(), 3, "three entries");
    check_str(h.value("content-type"), "text/plain", "lookup ignores case");
    check_str(h.value("CONTENT-TYPE"), "text/plain", "...either way");
    check(h.has("Set-Cookie"), "has() ignores case");
    check_int((int)h.all("set-cookie").size(), 2, "all() finds both");
    check_str(h.value("nothing", "fallback"), "fallback", "a missing header falls back");

    h.set("set-cookie", "c=3");
    check_int((int)h.all("Set-Cookie").size(), 1, "set() replaces every one of that name");
    check_str(h.value("Set-Cookie"), "c=3", "...with the new value");

    h.remove("Content-Type");
    check(!h.has("content-type"), "remove() ignores case");
    check_int((int)h.size(), 1, "one entry left");

    check(Headers::same_name("ETag", "etag"), "same_name ignores case");
    check(!Headers::same_name("ETagg", "etag"), "same_name compares length");
}

//-----------------------------------------------------------------------------
// The request machinery
//-----------------------------------------------------------------------------

DIL_TEST(Net, request_shape)
{
    Request r(Method::Post, "https://h/x");
    r.header("X-One", "1").content("body", "application/json");
    check_str(r.headers.value("x-one"), "1", "header() sets");
    check_str(r.headers.value("content-type"), "application/json", "content() sets the type");
    check_str(r.body, "body", "content() sets the body");

    check_str(method_name(Method::Delete), "DELETE", "DELETE is spelled out");
    check_str(method_name(Method::Get), "GET", "GET");

    Response ok;
    ok.status = 204;
    check(ok.ok(), "204 is ok");
    ok.status = 404;
    check(!ok.ok(), "404 is not ok, but it is not an error either");
    check(!ok.failed(), "404 did not fail");
    check_str(ok.summary(), "404 ", "summary with no reason phrase");
    ok.status_text = "Not Found";
    check_str(ok.summary(), "404 Not Found", "summary with one");

    Response bad;
    bad.error   = Error::Timeout;
    bad.message = "too slow";
    check(bad.failed(), "an error failed");
    check(!bad.ok(), "an error is not ok");
    check_str(bad.summary(), "timeout: too slow", "an error summarises as its name and message");
    check_str(error_name(Error::TooManyRedirects), "too many redirects", "error names read as English");
}

// The whole async path, with the desktop backend standing in for a server: the
// pool takes the request, a worker performs it, the completion queue holds it,
// and pump() runs the handler on the calling thread. Until stage 4 the desktop
// answer is Error::Unsupported, which is exactly what this asserts arrives.
DIL_TEST(Net, round_trip)
{
    int      handled = 0;
    Error    got     = Error::None;
    Response seen;

    Handle h = get("https://example.com/x", [&](const Response& r) {
        ++handled;
        got  = r.error;
        seen = r;
    });

    check(h.valid(), "a request gives back a handle");

    // Wait for the worker, not for a wall clock: at most two seconds.
    for (int i = 0; i < 400 && !h.finished(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));

    check(h.finished(), "the request finished");
    check_int(handled, 0, "the handler has NOT run yet -- that is pump()'s job");
    check(h.response().error == Error::Unsupported, "the response is readable before the handler runs");
    check(dil::g_wakes > 0, "the worker woke the host");
    check_int(dil::g_hooks, 1, "the frame-task hook was installed once");
    check_int(in_flight(), 0, "nothing is in flight any more");

    pump();
    check_int(handled, 1, "pump() ran the handler");
    check(got == Error::Unsupported, "and gave it the response");
    check_str(seen.url, "https://example.com/x", "the response says which URL it was");
    check(seen.elapsed_ms >= 0.0, "elapsed was measured");

    pump();
    check_int(handled, 1, "a second pump() runs nothing");

    // A handle copied and dropped keeps the response alive.
    {
        Handle copy = h;
        check(copy.finished(), "a copy sees the same state");
    }
    check(h.response().error == Error::Unsupported, "the original still holds the response");

    // A bad URL never reaches a backend at all.
    Handle bad = get("notaurl", [&](const Response&) {});
    for (int i = 0; i < 400 && !bad.finished(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    check(bad.response().error == Error::BadUrl, "a URL that is not one fails before any backend");

    Handle idle;
    check(!idle.valid(), "a default handle names nothing");
    check(idle.status() == Status::Idle, "...and is Idle");
    check(idle.response().status == 0, "...with an empty response");

    // The blocking form, which is the same path without the pool.
    Response blocking = send(Request(Method::Get, "https://example.com/y"));
    check(blocking.error == Error::Unsupported, "send() without a handler blocks and returns");
    check_str(blocking.url, "https://example.com/y", "...with the URL it was given");
}

DIL_TEST(Net, worker_limit)
{
    set_max_workers(2);
    check_int(max_workers(), 2, "the worker limit is what it was set to");
    set_max_workers(0);
    check_int(max_workers(), 1, "the limit is at least one");
    set_max_workers(4);
}

//-----------------------------------------------------------------------------
// Stage 3
//-----------------------------------------------------------------------------

namespace {

// Drives the frame thread's half by hand: pump() is what a host calls at the
// top of every frame, and here it is called in a loop until the request is
// over. Chunks and progress arrive during the wait, which is the point.
void run(Handle& h, int ms = 5000)
{
    for (int i = 0; i < ms / 5 && !h.finished(); ++i)
    {
        pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    pump();   // the Done event itself
}

const char* const kHost = "https://fake.test";

std::string url_for(const std::string& path) { return std::string(kHost) + path; }

} // namespace

DIL_TEST(Net, base64)
{
    check_str(base64_encode(""), "", "base64 of nothing");
    check_str(base64_encode("f"), "Zg==", "one byte pads with two");
    check_str(base64_encode("fo"), "Zm8=", "two bytes pad with one");
    check_str(base64_encode("foo"), "Zm9v", "three bytes pad with none");
    check_str(base64_encode("foobar"), "Zm9vYmFy", "six bytes");

    std::string back;
    check(base64_decode("Zm9vYmFy", back), "base64 decodes");
    check_str(back, "foobar", "...to what went in");
    check(base64_decode("Zg==", back) && back == "f", "padding is skipped");

    // Every byte value, there and back -- which is what a certificate digest
    // and a password both need.
    std::string all;
    for (int i = 0; i < 256; ++i)
        all += (char)i;
    check(base64_decode(base64_encode(all), back), "a round trip decodes");
    check(back == all, "...to the same 256 bytes");
    check(!base64_decode("not base64!", back), "a character that is not base64 is refused");
}

// Two requests sent back to back while one worker sits idle run side by side:
// the pool used to start a second worker only when none was idle, and the
// second request waited for the first to finish.
DIL_TEST(Net, pool_burst)
{
    fake::reset();
    Handle warm = get(url_for("/ok"), [](const Response&) {});
    run(warm);   // one worker made, and now idle

    // What the fake saw running at once, rather than a wall-clock budget: a
    // loaded machine (the parallel sweep) stretched the two requests past one.
    // Each waits for the other (/pair/), up to 10 s, so a second worker that is
    // slow to start still meets the first: /slow/400 had finished the first
    // before the second thread ran (the full suite, 2026-11-10).
    Handle a = get(url_for("/pair/10000"), [](const Response&) {});
    Handle b = get(url_for("/pair/10000"), [](const Response&) {});
    run(a, 15000);
    run(b, 15000);
    check(a.response().ok() && b.response().ok(), "two slow requests in a burst both arrive");
    const std::string side = "...side by side rather than one after the other (" +
                             std::to_string(fake::slow_peak().load()) + " at once)";
    check(fake::slow_peak().load() >= 2, side.c_str());
}

// What a handler captured goes away on the frame's thread. A worker used to drop
// its reference after queueing the completion, so when the frame had already run
// the handler (and the app had kept no Handle) the worker's was the last, and the
// captures -- a shared_ptr to something of the UI's, say -- died on the worker.
DIL_TEST(Net, a_handler_goes_away_on_the_frame_thread)
{
    fake::reset();
    struct Guard
    {
        std::atomic<int>* off;
        std::thread::id   frame;
        ~Guard()
        {
            if (std::this_thread::get_id() != frame)
                off->fetch_add(1);
        }
    };
    std::atomic<int> off{ 0 };
    int              done = 0;
    const int        kRounds = 2000;
    for (int i = 0; i < kRounds; ++i)
    {
        auto g = std::make_shared<Guard>(Guard{ &off, std::this_thread::get_id() });
        get("not a url", [g, &done](const Response&) { ++done; });   // no Handle kept
        g.reset();
        // Pumping as the worker finishes is what lets the frame get in first.
        for (int spin = 0; spin < 2000 && done <= i; ++spin)
            pump();
    }
    while (in_flight() > 0)
        pump();
    // A finished request is out of in_flight() before its handler runs (it
    // queues its Done, then leaves the count), so the last Done can still be
    // waiting when this loop ends: 1999 of 2000 in the full suite (2026-11-10).
    // The next frame delivers it; so does this.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pump();
    check_int(done, kRounds, "every handler ran");
    check_int(off.load(), 0, "no handler's captures were destroyed on a worker");
}

DIL_TEST(Net, redirects)
{
    fake::reset();

    Handle h = get(url_for("/redirect/3"), [](const Response&) {});
    run(h);
    check(h.response().ok(), "three redirects followed");
    check_str(h.response().body, "hello", "...to the body at the end of them");
    check_str(h.response().url, url_for("/ok"), "...and the response says where it ended up");

    // A POST answered with a 302 continues as a GET with no body, which is
    // what every browser does and what servers are written for.
    fake::reset();
    Handle p = post(url_for("/redirect/1"), "sent", "text/plain", [](const Response&) {});
    run(p);
    check(p.response().ok(), "a redirected POST arrives");
    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        check(fake::seen().method == Method::Get, "...as a GET");
        check_str(fake::seen().body, "", "...with no body");
    }

    Request r(Method::Get, url_for("/redirect/5"));
    r.max_redirects = 2;
    Handle few       = send(r, [](const Response&) {});
    run(few);
    check(few.response().error == Error::TooManyRedirects, "max_redirects is enforced");

    Request once(Method::Get, url_for("/redirect/3"));
    once.follow_redirects = false;
    Handle raw            = send(once, [](const Response&) {});
    run(raw);
    check_int(raw.response().status, 302, "follow_redirects off leaves the 3xx alone");
    check(raw.response().headers.has("Location"), "...with its Location to look at");

    // The request's own credentials go with a redirect on the same origin...
    fake::reset();
    Request same(Method::Get, url_for("/redirect/1"));
    same.headers.set("Authorization", "Bearer secret");
    same.headers.set("Cookie", "sid=1");
    Handle kept = send(same, [](const Response&) {});
    run(kept);
    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        check_str(fake::seen().headers.value("Authorization"), "Bearer secret",
                  "a same-origin redirect keeps the request's own Authorization");
        check_str(fake::seen().headers.value("Cookie"), "sid=1", "...and its own Cookie");
    }

    // ...and stay behind when it leaves for another one.
    fake::reset();
    Request away(Method::Get, url_for("/elsewhere"));
    away.headers.set("Authorization", "Bearer secret");
    away.headers.set("Cookie", "sid=1");
    Handle gone = send(away, [](const Response&) {});
    run(gone);
    check(gone.response().ok(), "a redirect to another origin is followed");
    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        check_str(fake::seen().url, "https://other.example/ok", "...to the other origin");
        check(!fake::seen().headers.has("Authorization"),
              "...without the request's own Authorization");
        check(!fake::seen().headers.has("Cookie"), "...or its own Cookie");
    }
}

DIL_TEST(Net, streaming)
{
    // The body in pieces rather than whole.
    size_t seen_bytes = 0;
    int    chunks     = 0;
    {
        Request r(Method::Get, url_for("/big/100000"));
        r.on_chunk = [&](const uint8_t*, size_t n) {
            seen_bytes += n;
            ++chunks;
        };
        Handle h = send(r, [](const Response&) {});
        run(h);
        check(h.response().ok(), "a streamed request finishes");
        check_int((int)seen_bytes, 100000, "every byte reached the chunk handler");
        check(chunks > 1, "...in more than one piece");
        check(h.response().body.empty(), "...and none of it was kept in the response");
        check_int((int)h.response().downloaded, 100000, "downloaded counts what went past");
    }

    // Straight to a file, with progress.
    {
        const std::string path = work_file("download.bin");
        remove(path.c_str());

        int   updates = 0;
        float last    = -1;
        int   status  = -1;   // review 2026-11-02e: the answer's status rides along
        Handle h = download(url_for("/big/60000"), path, [](const Response&) {},
                            [&](const Progress& p) {
                                ++updates;
                                last   = p.fraction();
                                status = p.status;
                            });
        run(h);
        check(h.response().ok(), "a download finishes");
        check_int(status, 200, "progress carries the answer's status");
        check_str(h.response().saved_to, path, "...and says where it put it");
        check(updates > 0, "progress was reported");
        check(last > 0.99f, "...and ended at the end");

        FILE* f = fopen(path.c_str(), "rb");
        check(f != nullptr, "the file is there");
        long size = 0;
        if (f)
        {
            fseek(f, 0, SEEK_END);
            size = ftell(f);
            fclose(f);
        }
        check_int((int)size, 60000, "...and holds every byte");
        remove(path.c_str());
    }

    // A download that does not finish leaves no half a file behind.
    {
        const std::string path = work_file("partial.bin");
        remove(path.c_str());
        Request r(Method::Get, url_for("/slow/1000"));
        r.download_to = path;
        Handle h      = send(r, [](const Response&) {});
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        h.cancel();
        run(h);
        check(h.response().error == Error::Cancelled, "a cancelled download is cancelled");
        check(h.response().saved_to.empty(), "...and claims no file");
        FILE* f = fopen(path.c_str(), "rb");
        check(f == nullptr, "...and left none");
        if (f)
            fclose(f);
    }

    // The other way: a body pulled out of a file, and the echo proves every
    // byte of it arrived.
    {
        const std::string path = work_file("upload.bin");
        FILE*             f    = fopen(path.c_str(), "wb");
        std::string       payload;
        for (int i = 0; i < 5000; ++i)
            payload += (char)('a' + (i % 26));
        if (f)
        {
            fwrite(payload.data(), 1, payload.size(), f);
            fclose(f);
        }

        int    updates = 0;
        Handle h = upload(url_for("/echo"), path, "application/octet-stream",
                          [](const Response&) {}, [&](const Progress&) { ++updates; });
        run(h);
        check(h.response().ok(), "an upload finishes");
        check_str(h.response().body, payload, "...and the server got the whole file");
        check(updates > 0, "upload progress was reported");
        check_int((int)h.response().uploaded, (int)payload.size(), "uploaded counts the bytes sent");
        remove(path.c_str());
    }
}

DIL_TEST(Net, cancel)
{
    // On the wire: the backend is asked to stop and does.
    {
        int    handled = 0;
        Handle h = get(url_for("/slow/2000"), [&](const Response&) { ++handled; });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        check(!h.finished(), "the slow request is still going");
        h.cancel();
        check(h.cancelling(), "cancel() is remembered");
        run(h);
        check(h.response().error == Error::Cancelled, "a cancelled request is cancelled");
        check_int(handled, 1, "...and its handler still ran, exactly once");
    }

    // Still in the queue: it never starts at all.
    {
        set_max_workers(1);
        Handle busy  = get(url_for("/slow/400"), [](const Response&) {});
        Handle queued = get(url_for("/ok"), [](const Response&) {});
        queued.cancel();
        run(queued);
        check(queued.response().error == Error::Cancelled, "a queued request cancels");
        run(busy);
        check(busy.response().ok(), "...without touching the one in front of it");
        set_max_workers(4);
    }

    // After the fact, and on nothing at all: both do nothing.
    {
        Handle h = get(url_for("/ok"), [](const Response&) {});
        run(h);
        check(h.response().ok(), "a request that landed");
        h.cancel();
        check(h.response().ok(), "...is not undone by cancelling it");

        Handle idle;
        idle.cancel();
        check(!idle.valid(), "cancelling nothing is nothing");
    }
}

DIL_TEST(Net, retry)
{
    // Two failures, then an answer.
    fake::reset();
    {
        Request r(Method::Get, url_for("/flaky/2"));
        r.retry.attempts           = 3;
        r.retry.initial_backoff_ms = 10;
        r.retry.jitter             = false;
        Handle h                   = send(r, [](const Response&) {});
        run(h);
        check(h.response().ok(), "a flaky server is tried again");
        check_int(h.response().attempts, 3, "...and it took three tries");
    }

    // A 503 with Retry-After is worth another go.
    fake::reset();
    {
        Request r(Method::Get, url_for("/status/503"));
        r.retry.attempts = 1;
        Handle h         = send(r, [](const Response&) {});
        run(h);
        check_int(h.response().status, 503, "a server that keeps saying no keeps saying no");
        check_int(h.response().attempts, 2, "...after being asked twice");
    }

    // A 404 means it, and is never repeated.
    fake::reset();
    {
        Request r(Method::Get, url_for("/status/404"));
        r.retry.attempts = 3;
        Handle h         = send(r, [](const Response&) {});
        run(h);
        check_int(h.response().status, 404, "404 comes back");
        check_int(h.response().attempts, 1, "...once, because it is not going to change");
    }

    // A POST is not replayed unless the app says a repeat is safe.
    fake::reset();
    {
        Request r(Method::Post, url_for("/flaky/2"));
        r.content("x", "text/plain");
        r.retry.attempts           = 3;
        r.retry.initial_backoff_ms = 10;
        Handle h                   = send(r, [](const Response&) {});
        run(h);
        check(h.response().error == Error::Io, "a POST that fails is left failed");
        check_int(h.response().attempts, 1, "...and is not sent twice");
    }

    fake::reset();
    {
        Request r(Method::Post, url_for("/flaky/1"));
        r.content("x", "text/plain");
        r.retry.attempts           = 3;
        r.retry.initial_backoff_ms = 10;
        r.retry.idempotent_only    = false;
        Handle h                   = send(r, [](const Response&) {});
        run(h);
        check(h.response().ok(), "...unless the app says the server may see it twice");
        check_int(h.response().attempts, 2, "...and then it is");
    }
}

DIL_TEST(Net, client)
{
    fake::reset();

    // Resolution, on its own: a path, a rooted path and an absolute URL
    // against a base that has a directory in it.
    {
        Client  deep(std::string(kHost) + "/v1/");
        Request rel(Method::Get, "users/42");
        deep.apply(rel);
        check_str(rel.url, url_for("/v1/users/42"), "a relative URL resolves against the base");

        Request rooted(Method::Get, "/other");
        deep.apply(rooted);
        check_str(rooted.url, url_for("/other"), "a rooted one replaces the path");

        Request absolute(Method::Get, "https://elsewhere.test/x");
        deep.apply(absolute);
        check_str(absolute.url, "https://elsewhere.test/x", "an absolute one is left alone");
    }

    Client api(std::string(kHost) + "/");
    api.agent("dil-test/1.0").header("X-Api", "yes").bearer("t0ken").timeout(1234, 5678);
    api.retry.attempts = 2;

    Handle h = api.get("seen", [](const Response&) {});
    run(h);
    check(h.response().ok(), "a relative URL through a client arrives");

    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        check_str(fake::seen().url, url_for("/seen"), "the base URL was resolved against");
        check_str(fake::seen().headers.value("X-Api"), "yes", "the client's header went along");
        check_str(fake::seen().headers.value("User-Agent"), "dil-test/1.0", "and its user agent");
        check_str(fake::seen().headers.value("Authorization"), "Bearer t0ken", "and its auth");
    }

    // What a request says for itself, it keeps.
    Request own(Method::Get, url_for("/seen"));
    own.header("X-Api", "mine").header("User-Agent", "other/2");
    own.connect_timeout_ms = 42;
    Request applied        = own;
    api.apply(applied);
    check_str(applied.headers.value("X-Api"), "mine", "a request's own header wins");
    check_str(applied.headers.value("User-Agent"), "other/2", "so does its own user agent");
    check_int(applied.connect_timeout_ms, 42, "so does its own timeout");
    check_str(applied.url, url_for("/seen"), "an absolute URL is left alone");
    check_int(applied.read_timeout_ms, 5678, "what it did not say comes from the client");
    check_int(applied.retry.attempts, 2, "including the retries");

    // A header the client holds several of goes on as it is (set() per entry
    // left only the first); one the request names itself stays the request's.
    Client multi;
    multi.headers.add("X-Multi", "a");
    multi.headers.add("X-Multi", "b");
    multi.headers.add("X-Own", "c1");
    multi.headers.add("X-Own", "c2");
    Request many(Method::Get, url_for("/seen"));
    many.header("X-Own", "mine");
    multi.apply(many);
    std::string multi_seen, own_seen;
    for (const Headers::Entry& h : many.headers)
    {
        if (h.name == "X-Multi")
            multi_seen += h.value;
        if (h.name == "X-Own")
            own_seen += h.value;
    }
    check_str(multi_seen, "ab", "every value of a repeated client header");
    check_str(own_seen, "mine", "and none over one the request named");

    Client plain;
    plain.basic("ada", "lovelace");
    check_str(plain.headers.value("Authorization"), "Basic YWRhOmxvdmVsYWNl", "basic auth is base64");
}

DIL_TEST(Net, bodies)
{
    check_str(bearer_auth("abc"), "Bearer abc", "a bearer header");
    check_str(basic_auth("f", "oo"), "Basic Zjpvbw==", "a basic header");

    Request form(Method::Post, url_for("/echo"));
    form.form({ { "name", "Ada Lovelace" }, { "n", "1+2" } });
    check_str(form.headers.value("Content-Type"), "application/x-www-form-urlencoded",
              "a form says what it is");
    check_str(form.body, "name=Ada%20Lovelace&n=1%2B2", "...and escapes both sides");

    Request p(Method::Get, url_for("/seen"));
    p.param("q", "a b").param("n", "2");
    check_str(p.url, url_for("/seen") + "?q=a%20b&n=2", "param() adds the ? and then the &");

    // Multipart, echoed back: the exact bytes, and a length that agrees with
    // them, which is what a Content-Length and a progress bar both need.
    const std::string path = work_file("part.txt");
    FILE*             f    = fopen(path.c_str(), "wb");
    if (f)
    {
        fputs("file contents", f);
        fclose(f);
    }

    Multipart m;
    m.field("note", "from DIL").file("doc", path, "text/plain");

    Request r(Method::Post, url_for("/echo"));
    m.apply(r);
    check(r.headers.value("Content-Type").find("multipart/form-data; boundary=") == 0,
          "multipart says what it is and where its boundary is");
    check(r.body_length > 0, "...and how long it will be");
    check(r.body.empty(), "...without holding the body in memory");

    Handle h = send(r, [](const Response&) {});
    run(h);
    check(h.response().ok(), "a multipart body is sent");

    const std::string& got = h.response().body;
    check_int((int)got.size(), (int)r.body_length, "length() is the number of bytes actually sent");
    check(got.find("name=\"note\"") != std::string::npos, "the field part is there");
    check(got.find("from DIL") != std::string::npos, "...with its value");
    check(got.find("filename=\"part.txt\"") != std::string::npos, "the file part names the file");
    check(got.find("Content-Type: text/plain") != std::string::npos, "...and says what it is");
    check(got.find("file contents") != std::string::npos, "...and carries what was in it");
    check(got.find("--" + m.boundary() + "--") != std::string::npos, "the body is closed off");
    remove(path.c_str());
}

DIL_TEST(Net, cookies)
{
    const std::string store = work_file("cookies.settings");
    remove(store.c_str());
    dil::settings::open(store);

    cookies::clear();
    cookies::enable(true);
    check(cookies::enabled(), "the jar is on");

    // A Set-Cookie arrives with a response and is sent with the next request.
    fake::reset();
    Handle set = get(std::string(kHost) + "/setcookie?" + percent_encode("sid=abc; Path=/"),
                     [](const Response&) {});
    run(set);
    check(set.response().ok(), "the cookie response arrived");
    check_int((int)cookies::count(), 1, "the jar took one cookie");

    fake::reset();
    Handle then = get(url_for("/seen"), [](const Response&) {});
    run(then);
    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        check_str(fake::seen().headers.value("Cookie"), "sid=abc", "...and sent it back");
    }

    // Every hop of a redirect starts from what the request itself carried, so
    // the jar's cookies are not stacked on top of the last hop's.
    fake::reset();
    Handle hops = get(url_for("/redirect/2"), [](const Response&) {});
    run(hops);
    check(hops.response().ok(), "the redirected request arrived");
    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        check_str(fake::seen().headers.value("Cookie"), "sid=abc",
                  "...with the cookie sent once, not once per hop");
    }

    // A request may say it wants nothing to do with the jar.
    fake::reset();
    Request bare(Method::Get, url_for("/seen"));
    bare.use_cookies = false;
    Handle none      = send(bare, [](const Response&) {});
    run(none);
    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        check(!fake::seen().headers.has("Cookie"), "use_cookies off sends none");
    }

    // Paths and secure flags are respected.
    cookies::set_from("https://fake.test/deep/page", "inner=1; Path=/deep");
    // Its longer path first (RFC 6265 5.4; cookies_dtest's longer_paths_go_first).
    check_str(cookies::header_for("https://fake.test/deep/x"), "inner=1; sid=abc",
              "a path cookie goes to its path");
    check_str(cookies::header_for("https://fake.test/elsewhere"), "sid=abc",
              "...and nowhere else");

    cookies::set_from("https://fake.test/", "tls=1; Secure");
    check(cookies::header_for("http://fake.test/").find("tls=") == std::string::npos,
          "a Secure cookie stays off plain http");

    // A domain cookie covers the subdomains under it; a host-only one does not.
    cookies::set_from("https://a.example.com/", "wide=1; Domain=example.com");
    cookies::set_from("https://a.example.com/", "narrow=1");
    check_str(cookies::header_for("https://b.example.com/"), "wide=1",
              "a Domain cookie reaches a sibling host");
    check(cookies::header_for("https://a.example.com/").find("narrow=1") != std::string::npos,
          "a host-only cookie reaches its own host");

    // Second 2026-09-23 review: a server may not widen a cookie to a whole
    // top-level domain, or past an address, and plain http may not set a
    // Secure one.
    {
        const size_t before = cookies::count();
        cookies::set_from("https://evil.com/", "tld=1; Domain=com");
        check(cookies::header_for("https://bank.com/").find("tld=") == std::string::npos,
              "Domain=com is refused: it does not reach another .com host");
        cookies::set_from("https://a.b.co.example/", "dot=1; Domain=.example.");
        check(cookies::header_for("https://z.example/").find("dot=") == std::string::npos,
              "a single-label Domain with dots around it is refused too");
        cookies::set_from("https://10.0.0.5/", "ip=1; Domain=0.0.5");
        check(cookies::header_for("https://1.0.0.5/").find("ip=") == std::string::npos,
              "an address host cannot widen a cookie");
        cookies::set_from("https://10.0.0.5/", "ipself=1; Domain=10.0.0.5");
        check(cookies::header_for("https://10.0.0.5/").find("ipself=1") != std::string::npos,
              "...but may name itself");
        cookies::set_from("https://a.example.com/", "far=1; Domain=other.com");
        check(cookies::header_for("https://a.example.com/").find("far=") == std::string::npos,
              "a Domain the host is not inside refuses the whole cookie");
        cookies::set_from("http://fake.test/", "plain=1; Secure");
        check(cookies::header_for("https://fake.test/").find("plain=") == std::string::npos,
              "plain http cannot set a Secure cookie");
        check_int((int)(cookies::count() - before), 1, "...so only the address's own cookie was kept");

        // At most 50 for one domain: the oldest go.
        for (int i = 0; i < 60; ++i)
            cookies::set_from("https://many.test/", "c" + std::to_string(i) + "=1");
        const std::string many = cookies::header_for("https://many.test/");
        check(many.find("c0=1") == std::string::npos, "the oldest of a crowded domain went");
        check(many.find("c59=1") != std::string::npos, "the newest stayed");
        size_t n = 0;
        for (const cookies::Cookie& c : cookies::all())
            if (c.domain == "many.test")
                ++n;
        check_int((int)n, 50, "a domain keeps 50 cookies");
    }

    // A server deletes a cookie by expiring it.
    cookies::set_from("https://fake.test/", "sid=abc; Max-Age=-1");
    check(cookies::header_for("https://fake.test/").find("sid=") == std::string::npos,
          "Max-Age in the past removes a cookie");

    // Expires, in the form a server actually sends it.
    cookies::set_from("https://fake.test/", "keep=1; Expires=Wed, 21 Oct 2099 07:28:00 GMT");
    check(cookies::header_for("https://fake.test/").find("keep=1") != std::string::npos,
          "an Expires date in the future keeps a cookie");
    cookies::set_from("https://fake.test/", "gone=1; Expires=Wed, 21 Oct 2015 07:28:00 GMT");
    check(cookies::header_for("https://fake.test/").find("gone=") == std::string::npos,
          "...and one in the past does not");

    // The restart: write the jar, forget it, read the file again, and the
    // cookie that was meant to last is still there while the session one is
    // not.
    cookies::set_from("https://fake.test/", "remembered=yes; Max-Age=3600");
    cookies::set_from("https://fake.test/", "forgotten=yes");
    check(cookies::flush(), "the jar was written");

    cookies::clear();
    check_int((int)cookies::count(), 0, "the jar is empty again");
    dil::settings::clear();
    dil::settings::open(store);   // as a new process would find it
    cookies::enable(true);

    check(cookies::header_for("https://fake.test/").find("remembered=yes") != std::string::npos,
          "a cookie with an expiry survived the restart");
    check(cookies::header_for("https://fake.test/").find("forgotten=") == std::string::npos,
          "...and a session cookie did not");

    cookies::clear();
    cookies::flush();
    remove(store.c_str());
}

//-----------------------------------------------------------------------------
// Reachability
//-----------------------------------------------------------------------------
//
// The platform half is fake::net(), so this is the core's rule being tested
// and not the machine's network: the watch goes up on first use, a change is
// only told to a watcher when it changed something a screen would show, and a
// simulated answer wins over the real one until it is given back.

DIL_TEST(Net, status)
{
    // A watcher hears the state of things immediately, before anything moves.
    int         calls = 0;
    Reachability last;
    const int   watch = watch_status([&](const Reachability& n) {
        ++calls;
        last = n;
    });

    check(fake::net().watching, "watching started the platform's watch");
    check_int(calls, 1, "a new watcher is told what the network is now");
    check(last.online, "the fake network starts online");
    check_str(last.summary(), "wifi", "wifi, unmetered");
    check(status().known, "the platform answered, so the answer is known");

    // A change the platform notices reaches the watcher on the next frame, and
    // not before: nothing is delivered from the platform's own thread.
    fake::set_network(true, true, Transport::Cellular);
    check_int(calls, 1, "nothing is delivered until a frame runs");
    dil::run_frame_tasks();
    check_int(calls, 2, "the change arrived on the frame");
    check_str(last.summary(), "cellular, metered", "a metered cellular network");

    // The same answer again is not a change.
    fake::set_network(true, true, Transport::Cellular);
    dil::run_frame_tasks();
    check_int(calls, 2, "an unchanged answer tells nobody");

    // Offline.
    fake::set_network(false, false, Transport::None);
    dil::run_frame_tasks();
    check_int(calls, 3, "going offline is a change");
    check_str(last.summary(), "offline", "offline reads as offline");
    check(!status().online, "status() says the same thing the watcher was told");

    // Simulation: what the preview panel's switches do. It wins over the
    // platform, and saying so is a change.
    simulate_status(Reachability{ true, false, Transport::Wifi });
    check_int(calls, 4, "a simulated network is a change");
    check(status().simulated, "status() says it is being simulated");
    check_str(status().summary(), "wifi (simulated)", "and says so in the summary");

    // A real change while simulating changes nothing a screen sees.
    fake::set_network(true, false, Transport::Ethernet);
    dil::run_frame_tasks();
    check_int(calls, 4, "the platform is not heard while it is being simulated");

    // ...and giving it back shows what was really there all along.
    use_real_status();
    check_int(calls, 5, "going back to the real network is a change");
    check_str(last.summary(), "ethernet", "which is what the platform had said");

    // Off screen, a backend that has to poll should stop polling -- so the
    // core tells it, on the frame that notices. The app going away draws no
    // frames of its own, so this is the frame after it comes back that says
    // both things; what matters is that the backend is told each time it
    // changed, and told to ask again when the app is back.
    check(fake::net().foreground, "the watch starts with the app on screen");

    dil::app::g_state = dil::app::State::Suspended;
    dil::run_frame_tasks();
    check(!fake::net().foreground, "the backend is told the app went away");

    fake::set_network(true, false, Transport::Wifi);   // it moved while nobody looked
    dil::app::g_state = dil::app::State::Active;
    dil::run_frame_tasks();
    check(fake::net().foreground, "and told when it came back");
    dil::run_frame_tasks();   // the poke's re-read lands on the next frame
    check_str(status().summary(), "wifi", "what changed while it was away is caught up");

    // The last watcher going away takes the platform's watch down, unless
    // status() pinned it -- and it did, above.
    unwatch_status(watch);
    check(fake::net().watching, "status() keeps the watch up with no watchers left");
}

// A handler that drops another watcher -- a screen torn down by the change,
// whose own watcher goes with it -- is the last that watcher hears: it was
// still called from the copy being delivered from (review 2026-11-05e).
DIL_TEST(Net, status_a_watcher_dropped_by_another_handler_is_not_called)
{
    int  second_calls = 0;
    int  second       = 0;
    bool drop         = false;
    const int first = watch_status([&](const Reachability&) {
        if (drop)
            unwatch_status(second);
    });
    second = watch_status([&](const Reachability&) { ++second_calls; });
    check_int(second_calls, 1, "the second watcher heard the network once, as it started");

    drop = true;
    simulate_status(Reachability{ true, true, Transport::Cellular });
    check_int(second_calls, 1, "dropped by the first handler, the second is not called");

    unwatch_status(first);
    use_real_status();
}

//-----------------------------------------------------------------------------
// Review 2026-11-01c: bodies and redirects, and what never reaches the wire
//-----------------------------------------------------------------------------

// A 307/308 sends the body again. A string body can be; a streamed one (a
// Multipart, a BodySource) was read and went again empty, with the length it
// had promised, so the 3xx is the answer for it.
DIL_TEST(Net, redirect_307_and_the_body)
{
    fake::reset();
    Handle s = post(url_for("/r307"), "sent again", "text/plain", [](const Response&) {});
    run(s);
    check(s.response().ok(), "a 307 after a string body is followed");
    check_str(s.response().body, "sent again", "...and the body goes with it, whole");
    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        check(fake::seen().method == Method::Post, "...still a POST");
    }

    // A Multipart can be opened again (Request::body_open): followed, whole.
    Multipart m;
    m.field("note", "from DIL");
    Request r(Method::Post, url_for("/r308"));
    m.apply(r);
    Handle h = send(r, [](const Response&) {});
    run(h);
    check(h.response().ok(), "a 308 after a Multipart is followed");
    check(h.response().body.find("from DIL") != std::string::npos, "...and the body goes with it, whole");

    // A plain BodySource cannot: the 308 is the answer.
    auto    given = std::make_shared<bool>(false);
    Request b(Method::Post, url_for("/r308"));
    b.body_source = [given](uint8_t* buf, size_t cap) -> size_t {
        if (*given || cap < 4)
            return 0;
        *given = true;
        memcpy(buf, "once", 4);
        return 4;
    };
    b.body_length = 4;
    Handle k = send(b, [](const Response&) {});
    run(k);
    check_int(k.response().status, 308, "a 308 after a plain streamed body is the answer, not followed");
    check(k.response().error == Error::None, "...which is not an error");
    check(k.response().message.find("streamed body") != std::string::npos, "...and says why");
}

// Review 2026-11-05: a Multipart's body was one cursor shared by every send of
// the Request, so sending it a second time sent an empty body.
DIL_TEST(Net, a_multipart_request_sent_twice_sends_its_body_twice)
{
    Multipart m;
    m.field("greeting", "hello twice").bytes("blob", "b.bin", std::string(3000, 'x'), "application/octet-stream");
    Request r(Method::Post, url_for("/echo"));
    m.apply(r);
    const int64_t whole = r.body_length;

    Handle first = send(r, [](const Response&) {});
    run(first);
    Handle second = send(r, [](const Response&) {});
    run(second);
    check(first.response().ok() && second.response().ok(), "both sends worked");
    check_int((long long)first.response().body.size(), (long long)whole, "the first echo is the whole body");
    check_int((long long)second.response().body.size(), (long long)whole, "...and so is the second");
    check(second.response().body == first.response().body, "...the same bytes");
}

// A 303 makes a GET of anything but a HEAD.
DIL_TEST(Net, head_stays_head_after_303)
{
    fake::reset();
    Request r(Method::Head, url_for("/see-other"));
    Handle  h = send(r, [](const Response&) {});
    run(h);
    std::lock_guard<std::mutex> lock(fake::seen().m);
    check_str(fake::seen().url, url_for("/seen"), "the 303 is followed");
    check(fake::seen().method == Method::Head, "...as a HEAD");
}

// A file part that cannot be read fails the request; skipped, the part went
// out empty and the upload worked.
DIL_TEST(Net, multipart_file_that_is_gone)
{
    const std::string path = work_file("gone.bin");
    remove(path.c_str());
    Multipart m;
    m.field("a", "1").file("doc", path, "application/octet-stream");
    Request r(Method::Post, url_for("/echo"));
    m.apply(r);
    Handle h = send(r, [](const Response&) {});
    run(h);
    check(!h.response().ok(), "a missing file fails the upload");
    check(h.response().error == Error::Io, "...as Io");

    // One that changes size after the body was made: the length promised is
    // not what would be sent.
    FILE* f = fopen(path.c_str(), "wb");
    if (f)
    {
        fputs("twelve bytes", f);
        fclose(f);
    }
    Multipart g;
    g.file("doc", path, "text/plain");
    Request q(Method::Post, url_for("/echo"));
    g.apply(q);
    f = fopen(path.c_str(), "wb");
    if (f)
    {
        fputs("four", f);
        fclose(f);
    }
    Handle k = send(q, [](const Response&) {});
    run(k);
    check(k.response().error == Error::Io, "a file that shrank after apply() fails the upload");
    remove(path.c_str());
}

// A line break in a header value, or a control character in the URL, never
// reaches a backend: it would start a header (or a request) of its own.
DIL_TEST(Net, line_breaks_never_reach_the_wire)
{
    fake::reset();
    Request r(Method::Get, url_for("/seen"));
    r.headers.set("X-Note", "a\r\nInjected: 1");
    Handle h = send(r, [](const Response&) {});
    run(h);
    check(h.response().error == Error::Unsupported, "a CR LF in a header value is refused");
    Request n(Method::Get, url_for("/seen"));
    n.headers.set("Bad Name", "1");
    Handle hn = send(n, [](const Response&) {});
    run(hn);
    check(hn.response().error == Error::Unsupported, "a header name with a space is refused");
    {
        std::lock_guard<std::mutex> lock(fake::seen().m);
        check_int(fake::seen().requests, 0, "...and neither was sent");
    }

    Url u;
    check(!Url::parse("https://fake.test/a\r\nInjected: 1", u), "a URL with CR LF does not parse");
    check(!Url::parse("https://fa ke.test/", u), "nor one with a space in its host");
    Url base, out;
    Url::parse("https://fake.test/a/", base);
    check(!Url::resolve(base, "b\r\nInjected: 1", out), "nor does a relative one resolve");

    Request ok(Method::Get, url_for("/seen"));
    ok.headers.set("X-Tab", "a\tb");
    Handle ho = send(ok, [](const Response&) {});
    run(ho);
    check(ho.response().ok(), "a tab in a value is fine");
}

// Review 2026-11-09d: a raw space or a UTF-8 name in a URL went to each backend
// as it was, and each did what it liked: WinHTTP escaped it, curl and NSURL
// refused the URL, h1 wrote a broken request line.
DIL_TEST(Net, spaces_and_utf8_in_a_url_are_escaped_for_the_wire)
{
    fake::reset();
    Handle h = send(Request(Method::Get, "https://fake.test/seen a%20b/caf\xC3\xA9?q=x y#top z"), [](const Response&) {});
    run(h);
    std::lock_guard<std::mutex> lock(fake::seen().m);
    check_str(fake::seen().url, "https://fake.test/seen%20a%20b/caf%C3%A9?q=x%20y#top z", "escaped once, the fragment left");
}

// Review 2026-11-04d: download_to and upload_from are UTF-8 paths -- files_dir()
// under a non-ASCII Windows user name is one -- and are the file of that name.
// The ANSI fopen read the bytes in the code page: a download went to a mojibake
// name (or failed, where that folder did not exist), and an upload of a file
// that was there failed with "cannot read".
#include <filesystem>

DIL_TEST(Net, utf8_file_paths)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::string down = work_file("down-caf\xc3\xa9-\xe2\x82\xac.bin");
    fs::remove(fs::u8path(down), ec);
    Handle h = download(url_for("/big/3000"), down, [](const Response&) {});
    run(h);
    check(h.response().ok(), "a download to a UTF-8 path finishes");
    check_int((int)fs::file_size(fs::u8path(down), ec), 3000, "...into the file of that name");
    fs::remove(fs::u8path(down), ec);

    const std::string up = work_file("up-caf\xc3\xa9-\xe2\x82\xac.bin");
    {
        FILE* f = nullptr;
#ifdef _WIN32
        f = _wfopen(fs::u8path(up).c_str(), L"wb");
#else
        f = fopen(up.c_str(), "wb");
#endif
        if (f)
        {
            fputs("from a UTF-8 path", f);
            fclose(f);
        }
    }
    Handle u = upload(url_for("/echo"), up, "text/plain", [](const Response&) {});
    run(u);
    check(u.response().ok(), "an upload from a UTF-8 path finishes");
    check_str(u.response().body, "from a UTF-8 path", "...with that file's bytes");
    fs::remove(fs::u8path(up), ec);
}

// The synchronous send() has no frame thread to queue for, so its chunk and
// progress callbacks run inline, as dil_net.h promises. They were queued for a
// Call that a synchronous send does not have -- every chunk dropped, the body
// lost, and no progress at all (review 2026-11-05b).
DIL_TEST(Net, synchronous_send_streams_inline)
{
    size_t seen   = 0;
    int    chunks = 0;
    int    steps  = 0;
    Request r(Method::Get, url_for("/big/50000"));
    r.on_chunk    = [&](const uint8_t*, size_t n) {
        seen += n;
        ++chunks;
    };
    r.on_progress = [&](const Progress&) { ++steps; };
    const Response res = send(r);
    check(res.ok(), "a synchronous streamed request finishes");
    check_int((int)seen, 50000, "every byte reached the chunk handler, inline");
    check(chunks > 1, "...in more than one piece");
    check(res.body.empty(), "...and none of it was kept in the response");
    check(steps > 0, "progress ran inline too");
}
