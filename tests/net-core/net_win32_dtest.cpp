// net_win32_test.cpp ported onto dil/test. Same checks
// against dil_net_win32.cpp and dil_net_status_win32.cpp, over the real
// internet, now DIL_TESTs with dil/test's own runner instead of a hand-rolled
// tally. net_win32_test.cpp/net-win32-test.ps1 stay as they are.
//
// Needs the internet: httpbin.org and speed.cloudflare.com. The two custom-CA
// cases (in Net::pins_and_ca) skip themselves, through SKIP(), when the
// script could not take the two PEM files off this machine.
//
//   .\tests\net-core\net-win32-dtest.ps1
//
// Global state, and why registration order matters here too: g_running (so a
// progress handler can cancel what it watches) and dil::g_hooks/g_hook are
// this file's own, exactly as in net_win32_test.cpp; run()'s own dance is
// unchanged. Net::smoke must run first and is what says the network could not
// be reached (SKIP() on every later test) rather than failing all of them one
// by one -- dil::test::run()'s default order is registration order, so this
// suite should not be run with -shuffle.

#include "dil/net/dil_net.h"

#include "dil/runtime/dil_screen.h"

#include "dil/test/dil_test.h"

#include <windows.h>

#include <sys/stat.h>

#include <string>

using namespace dil::net;

//-----------------------------------------------------------------------------
// The host's two calls, and the frame loop that stands in for a host
//-----------------------------------------------------------------------------

namespace dil {

static void (*g_hook[8])() = {};
static int g_hooks         = 0;

void wake_host() {}

void add_frame_task_hook(void (*run)())
{
    if (g_hooks < 8)
        g_hook[g_hooks] = run;
    ++g_hooks;
}

void run_frame_tasks()
{
    for (int i = 0; i < g_hooks && i < 8; ++i)
        if (g_hook[i])
            g_hook[i]();
}

// Reachability asks the runtime whether the app is on screen. This test is the
// app, and it is looking.
namespace app {
State state() { return State::Active; }
} // namespace app

} // namespace dil

//-----------------------------------------------------------------------------

namespace {

void check(bool cond, const char* what) { EXPECT2(cond, what); }

void check_int(int got, int want, const char* what)
{
    EXPECT2(got == want, std::string(what) + " -- got " + std::to_string(got) + ", want " +
                             std::to_string(want));
}

bool has(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

// What the response was, for a failure worth reading.
void say(const char* what, const Response& r)
{
    printf("  %-22s %s\n", what, r.summary().c_str());
}

//-----------------------------------------------------------------------------
// Running one, the way a screen does: on the pool, delivered on this thread
//-----------------------------------------------------------------------------

const char* kBase = "https://httpbin.org";

std::string url(const char* path) { return std::string(kBase) + path; }

Handle g_running;   // so a progress handler can cancel what it is watching

Response run(Request r)
{
    Response out;
    bool     done = false;

    g_running = send(r, [&](const Response& resp) {
        out  = resp;
        done = true;
    });

    const DWORD started = GetTickCount();
    while (!done)
    {
        dil::run_frame_tasks();
        Sleep(2);
        if (GetTickCount() - started > 120000)
        {
            check(false, "a request never came back at all");
            break;
        }
    }
    g_running = Handle();
    return out;
}

int64_t file_size(const std::string& path)
{
    struct _stat64 st;
    if (_stat64(path.c_str(), &st) != 0)
        return -1;
    return (int64_t)st.st_size;
}

// Whether the network could reach httpbin.org at all, set by Net::smoke and
// read by every test after it: the same "say so rather than failing every
// case" rule net_win32_test.cpp's main() used.
bool g_reachable = true;

std::string read_file(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f)
        return std::string();
    std::string out;
    char        buf[4096];
    size_t      n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        out.append(buf, n);
    fclose(f);
    return out;
}

std::string work_dir()
{
    char dir[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, dir);
    return std::string(dir);
}

} // namespace

//-----------------------------------------------------------------------------
// The plain ones
//-----------------------------------------------------------------------------

DIL_TEST(Net, smoke)
{
    const Response r = run(Request(Method::Get, url("/get")));
    say("GET /get", r);
    if (r.failed())
    {
        g_reachable = false;
        SKIP(std::string("the network, or httpbin.org, is not answering: ") + r.message);
    }

    check_int(r.status, 200, "a plain GET comes back 200");
    check(r.ok(), "and ok()");
    check(has(r.text(), "\"url\""), "with httpbin's own JSON in it");
    check(r.elapsed_ms > 0, "and a time it took");
    check_int((int)r.attempts, 1, "one attempt");
    check(r.downloaded == (int64_t)r.body.size(), "downloaded counts the body");
}

DIL_TEST(Net, status_codes)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    const Response r = run(Request(Method::Get, url("/status/404")));
    say("GET /status/404", r);
    check_int(r.status, 404, "a 404 is a 404");
    check(!r.ok(), "and not ok()");
    check(!r.failed(), "but not an error either -- the server answered");
}

DIL_TEST(Net, post)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    Request r(Method::Post, url("/post"));
    r.content("{\"from\":\"DIL\",\"version\":13}", "application/json");
    const Response resp = run(r);
    say("POST /post", resp);
    check_int(resp.status, 200, "a POST with a body comes back 200");
    check(has(resp.text(), "\"from\": \"DIL\""), "and the body is echoed back");
    check(resp.uploaded == 27, "uploaded counts the body sent");
}

DIL_TEST(Net, redirects)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    const Response r = run(Request(Method::Get, url("/redirect/2")));
    say("GET /redirect/2", r);
    check_int(r.status, 200, "two redirects are followed to a 200");
    check(has(r.url, "/get"), "and the response says where it ended up");
}

DIL_TEST(Net, gzip)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    const Response r = run(Request(Method::Get, url("/gzip")));
    say("GET /gzip", r);
    check_int(r.status, 200, "a gzipped answer comes back 200");
    check(has(r.text(), "\"gzipped\": true"),
          "and is decompressed, as it is on the phone");
}

DIL_TEST(Net, head)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    const Response r = run(Request(Method::Head, url("/get")));
    say("HEAD /get", r);
    check_int(r.status, 200, "HEAD comes back 200");
    check(r.body.empty(), "with no body");
}

DIL_TEST(Net, headers)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    Request r(Method::Get, url("/headers"));
    r.header("X-Dil", "stage-4");
    const Response resp = run(r);
    say("GET /headers", resp);
    check(has(resp.text(), "stage-4"), "a request header reaches the server");
    check(!resp.headers.value("Content-Type").empty(), "and the answer's headers come back");
}

DIL_TEST(Net, auth)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    Request r(Method::Get, url("/basic-auth/dil/secret"));
    r.basic("dil", "secret");
    const Response resp = run(r);
    say("GET /basic-auth", resp);
    check_int(resp.status, 200, "basic auth is accepted");
}

DIL_TEST(Net, cleartext)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    const Response r = run(Request(Method::Get, "http://httpbin.org/get"));
    say("GET http:// (no opt-in)", r);
    check(r.error == Error::Unsupported, "plain http is refused without the opt-in");
}

DIL_TEST(Net, bad_host)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    const Response r = run(Request(Method::Get, "https://dil-no-such-host.invalid/x"));
    say("GET a bad host", r);
    check(r.error == Error::Resolve || r.error == Error::Connect,
          "a host that does not exist is a Resolve");
}

// A proxy nothing is listening behind: the request must stop at the proxy
// rather than quietly going direct. Setting WINHTTP_OPTION_PROXY on a request
// handle does not do it -- the session's automatic proxy lookup wins -- so a
// request that names one gets a session of its own; this is what says so.
DIL_TEST(Net, proxy)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    Request r(Method::Get, url("/get"));
    r.proxy              = "127.0.0.1:9";
    r.connect_timeout_ms = 4000;
    r.read_timeout_ms    = 4000;

    const Response resp = run(r);
    say("through a dead proxy", resp);
    check(resp.error != Error::None, "a proxy that is not listening stops the request");
    check(resp.error == Error::Connect || resp.error == Error::Timeout ||
              resp.error == Error::Io,
          "...at the connection, which is where a proxy is");
}

// Registration order matters here specifically: this case must run right
// after Net::proxy and right before Net::retry, exactly where
// net_win32_test.cpp's main() called it -- moved earlier in an initial draft
// of this port, it found httpbin.org answering /delay/5 in well under the
// 1.5s read timeout instead of timing out, which the original ordering does
// not.
DIL_TEST(Net, timeout)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    // httpbin's longest delay. The read timeout counts from when the request
    // went out, so a worker starved for a while before it waits for the
    // answer finds it already there: with /delay/5, a full
    // tests\dil-test.ps1 compiling on every core got a 200 after 4 s and
    // more (2026-10-24). /delay/10 leaves 8.5 s of that slack; a timeout
    // that works still ends this in about 3 s.
    Request r(Method::Get, url("/delay/10"));
    r.timeout(10000, 1500);
    const ULONGLONG t0   = GetTickCount64();
    const Response  resp = run(r);
    const ULONGLONG took = GetTickCount64() - t0;
    say("GET /delay/10 (1.5s)", resp);
    printf("  %-22s took %llu ms, %d attempt(s)\n", "", (unsigned long long)took, resp.attempts);
    // httpbin.org now and then answers a delay at once (2026-10-24, under a
    // full tests\dil-test.ps1): with nothing slow to wait on, there is no
    // timeout to see. An answer that did take the 10 s is the timeout failing.
    if (resp.error != Error::Timeout && resp.status == 200 && took < 9000)
        SKIP("httpbin.org answered /delay/10 in " + std::to_string(took) + " ms, without the delay");
    check(resp.error == Error::Timeout, "a read timeout is a Timeout");
}

DIL_TEST(Net, retry)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    Request r(Method::Get, url("/status/503"));
    r.retry.attempts           = 2;
    r.retry.initial_backoff_ms = 200;
    const Response resp = run(r);
    say("GET /status/503 x3", resp);
    check_int(resp.status, 503, "a 503 stays a 503");
    check_int(resp.attempts, 3, "and it was tried three times");
}

//-----------------------------------------------------------------------------
// Moving bytes
//-----------------------------------------------------------------------------

DIL_TEST(Net, download)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    const std::string path = work_dir() + "\\down.bin";
    DeleteFileA(path.c_str());

    float  seen  = 0;
    Request r(Method::Get, "https://speed.cloudflare.com/__down?bytes=2097152");
    r.download_to = path;
    r.on_progress = [&](const Progress& p) {
        if (p.fraction() > seen)
            seen = p.fraction();
    };
    const Response resp = run(r);
    say("download 2 MB", resp);

    check_int(resp.status, 200, "a download comes back 200");
    check(resp.body.empty(), "with nothing kept in memory");
    check(resp.downloaded == 2097152, "and 2 MB counted");
    check(file_size(resp.saved_to) == 2097152, "the file on disk is the whole thing");
    check(seen > 0.5f, "progress moved while it was arriving");
    DeleteFileA(path.c_str());
}

DIL_TEST(Net, cancel)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    const std::string path = work_dir() + "\\cancelled.bin";
    DeleteFileA(path.c_str());

    Request r(Method::Get, "https://speed.cloudflare.com/__down?bytes=52428800");
    r.download_to = path;
    r.on_progress = [&](const Progress& p) {
        if (p.received > 64 * 1024 && g_running.valid())
            g_running.cancel();
    };
    const Response resp = run(r);
    say("cancel a download", resp);

    check(resp.error == Error::Cancelled, "cancelling a running transfer says so");
    check(resp.saved_to.empty(), "and leaves no file to be mistaken for the whole one");
    check(file_size(path) < 0, "the partial file was removed");
}

DIL_TEST(Net, streamed_chunks)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    size_t  total  = 0;
    int     chunks = 0;
    Request r(Method::Get, "https://speed.cloudflare.com/__down?bytes=524288");
    r.on_chunk = [&](const uint8_t*, size_t n) {
        total += n;
        ++chunks;
    };
    const Response resp = run(r);
    say("stream to chunks", resp);

    check_int(resp.status, 200, "a streamed answer comes back 200");
    check(resp.body.empty(), "and is not kept");
    check(total == 524288, "every byte reached the chunk handler");
    check(chunks > 1, "in more than one piece");
}

DIL_TEST(Net, upload)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    const std::string dir  = work_dir();
    const std::string path = dir + "\\up.txt";
    {
        FILE* f = fopen(path.c_str(), "wb");
        check(f != nullptr, "a file to upload could be made");
        if (!f)
            return;
        for (int i = 0; i < 4096; ++i)
            fputs("dil-upload-0123456789\n", f);
        fclose(f);
    }
    const int64_t size = file_size(path);

    // From a file: the length is known, so the server gets a Content-Length
    // and progress has a total.
    {
        float   seen = 0;
        Request r(Method::Post, url("/post"));
        r.upload_from = path;
        r.headers.set("Content-Type", "text/plain");
        r.on_progress = [&](const Progress& p) {
            if (p.fraction() > seen)
                seen = p.fraction();
        };
        const Response resp = run(r);
        say("upload a file", resp);
        check_int(resp.status, 200, "an upload from a file comes back 200");
        check(resp.uploaded == size, "and everything went out");
        check(has(resp.text(), "dil-upload-0123456789"), "the server echoed it back");
        check(seen > 0, "upload progress moved");
    }

    // From a callback, with no length at all: chunked, which WinHTTP does not
    // do on its own and dil_net_win32.cpp frames itself.
    {
        int     left = 8;
        Request r(Method::Post, url("/post"));
        r.headers.set("Content-Type", "text/plain");
        r.body_length = -1;
        r.body_source = [&](uint8_t* buf, size_t cap) -> size_t {
            if (left-- <= 0)
                return 0;
            const char* line = "chunked-from-dil\n";
            const size_t n   = strlen(line);
            if (n > cap)
                return 0;
            memcpy(buf, line, n);
            return n;
        };
        const Response resp = run(r);
        say("upload chunked", resp);
        check_int(resp.status, 200, "a chunked body comes back 200");
        check(has(resp.text(), "chunked-from-dil"), "and the server got it");
        check(resp.uploaded == 8 * 17, "all eight chunks went out");
    }

    DeleteFileA(path.c_str());
}

DIL_TEST(Net, multipart)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    const std::string path = work_dir() + "\\part.txt";
    {
        FILE* f = fopen(path.c_str(), "wb");
        if (!f)
            return;
        fputs("the file part's bytes", f);
        fclose(f);
    }

    Multipart m;
    m.field("note", "from DIL").file("payload", path, "text/plain");

    Request r(Method::Post, url("/post"));
    m.apply(r);
    const Response resp = run(r);
    say("multipart POST", resp);

    check_int(resp.status, 200, "a multipart body comes back 200");
    check(has(resp.text(), "from DIL"), "the field arrived");
    check(has(resp.text(), "the file part's bytes"), "and so did the file");
    DeleteFileA(path.c_str());
}

//-----------------------------------------------------------------------------
// Cookies, pins and a CA
//-----------------------------------------------------------------------------

DIL_TEST(Net, cookies)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");
    cookies::enable(false);
    cookies::clear();

    const Response set = run(Request(Method::Get, url("/cookies/set?dil=hello")));
    say("GET /cookies/set", set);
    check(cookies::count() >= 1, "the jar kept the Set-Cookie");

    const Response show = run(Request(Method::Get, url("/cookies")));
    say("GET /cookies", show);
    check(has(show.text(), "hello"), "and sent it back on the next request");
    cookies::clear();
}

DIL_TEST(Net, pins_and_ca)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");

    std::string pin;
    {
        Request r(Method::Get, url("/get"));
        r.tls.report_peer_pin = true;
        const Response resp   = run(r);
        say("learn the pin", resp);
        check(!resp.peer_pin.empty(), "the server's own pin can be read");
        pin = resp.peer_pin;
    }

    if (pin.empty())
    {
        SKIP("pinning (no pin was read)");
    }

    {
        Request r(Method::Get, url("/get"));
        r.pin(pin);
        const Response resp = run(r);
        say("the right pin", resp);
        check_int(resp.status, 200, "the right pin is accepted");
    }
    {
        Request r(Method::Get, url("/get"));
        r.pin("sha256/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=");
        const Response resp = run(r);
        say("a wrong pin", resp);
        check(resp.error == Error::Tls, "a wrong pin is refused as a TLS failure");
        check_int(resp.status, 0, "and nothing was read");
    }

    // Second 2026-09-23 review: the check now runs in the SENDING_REQUEST
    // callback, before the headers go out. A POST with a body and headers of
    // its own takes that path end to end, right pin and wrong.
    {
        Request r(Method::Post, url("/post"));
        r.pin(pin);
        r.headers.set("Authorization", "Bearer not-a-secret");
        r.body = "pinned=1";
        const Response resp = run(r);
        say("POST, the right pin", resp);
        check_int(resp.status, 200, "a pinned POST with a body goes through");
        check(has(resp.text(), "pinned=1"), "...and its body arrived");
    }
    {
        Request r(Method::Post, url("/post"));
        r.pin("sha256/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=");
        r.headers.set("Authorization", "Bearer not-a-secret");
        r.body = "pinned=1";
        const Response resp = run(r);
        say("POST, a wrong pin", resp);
        check(resp.error == Error::Tls, "a POST with a wrong pin is refused as a TLS failure");
        check(has(resp.message, "does not match any pin"), "...by the pin check, which says so");
    }
    {
        // Trust on first use: no chain check, the pin alone.
        Request r(Method::Get, url("/get"));
        r.tls.verify = false;
        r.pin(pin);
        const Response resp = run(r);
        say("verify off, the pin", resp);
        check_int(resp.status, 200, "verify off with the right pin is accepted");
    }

    // The two custom-CA cases: skipped unless net-win32-dtest.ps1 wrote two PEM
    // files off this machine, at these fixed, relative paths -- the runner
    // takes no argv of its own for a suite to read (unlike net_win32_test.cpp,
    // which took them on argv[1]/argv[2]), so this is a fixed scratch path
    // instead, exactly where the ps1 puts them.
    const std::string right_ca = read_file("build\\net-win32-dtest\\ca-right.pem");
    const std::string wrong_ca = read_file("build\\net-win32-dtest\\ca-wrong.pem");
    if (right_ca.empty() || wrong_ca.empty())
    {
        SKIP("a custom CA (no PEM files were found)");
        return;
    }

    {
        Request r(Method::Get, url("/get"));
        r.tls.ca_pem = right_ca;
        const Response resp = run(r);
        say("the right CA", resp);
        check_int(resp.status, 200, "a request trusting the server's own root works");
    }
    {
        Request r(Method::Get, url("/get"));
        r.tls.ca_pem = wrong_ca;
        const Response resp = run(r);
        say("a wrong CA", resp);
        check(resp.error == Error::Tls, "trusting only some other root refuses the server");
    }
}

//-----------------------------------------------------------------------------
// Reachability
//-----------------------------------------------------------------------------

DIL_TEST(Net, reachability)
{
    if (!g_reachable) SKIP("the network is not reachable (see Net::smoke)");

    const Reachability now = status();
    printf("  %-22s %s\n", "this machine", now.summary().c_str());
    check(now.known, "the Network List Manager answered");
    check(now.online, "and this machine is online, which it must be to be here");

    int          calls = 0;
    Reachability last;
    const int    watch = watch_status([&](const Reachability& n) {
        ++calls;
        last = n;
    });
    check_int(calls, 1, "a watcher hears what the network is straight away");

    simulate_status(Reachability{ false, false, Transport::None });
    check_int(calls, 2, "the panel's switch reaches the watcher");
    check(!status().online, "and status() then says offline");

    use_real_status();
    check_int(calls, 3, "putting it back is a change too");
    check(status().online, "and the real network is back");
    unwatch_status(watch);
}
