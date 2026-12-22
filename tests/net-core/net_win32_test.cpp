// dil::net over the real WinHTTP backend, against the real internet.
//
// net_unit_test.cpp tests the core with a server made of if-statements, which
// is what makes cancellation and retries testable at all; this one tests the
// half that suite deliberately leaves out -- dil_net_win32.cpp -- and for that
// there has to be a server. httpbin.org echoes what it is sent, which makes an
// answer checkable, and speed.cloudflare.com sends exactly as many bytes as it
// is asked for, which makes a progress bar and a cancel checkable.
//
// It is the preview's side of stage 4's promise: the same screen fetching the
// same URL on the phone and on the desktop and showing the same thing. What
// the phone shows is checked by running samples/fetch on it; what the desktop
// shows is checked here, case for case.
//
//     .\tests\net-core\net-win32-test.ps1
//
// The two optional arguments are PEM files: a CA that really does sign
// httpbin.org's certificate, and one that does not. The script extracts both
// from this machine, and without them the custom-CA cases say they were
// skipped rather than passing quietly.

#include "dil/net/dil_net.h"

#include "dil/runtime/dil_screen.h"

#include <windows.h>

#include <stdio.h>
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

static int g_fail    = 0;
static int g_skipped = 0;

static void check(bool cond, const char* what)
{
    if (cond)
        return;
    printf("FAIL: %s\n", what);
    ++g_fail;
}

static void check_int(int got, int want, const char* what)
{
    if (got != want)
    {
        printf("FAIL: %s -- got %d, want %d\n", what, got, want);
        ++g_fail;
    }
}

static void skip(const char* what)
{
    printf("skipped: %s\n", what);
    ++g_skipped;
}

static bool has(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

// What the response was, for a failure worth reading.
static void say(const char* what, const Response& r)
{
    printf("  %-22s %s\n", what, r.summary().c_str());
}

//-----------------------------------------------------------------------------
// Running one, the way a screen does: on the pool, delivered on this thread
//-----------------------------------------------------------------------------

static const char* kBase = "https://httpbin.org";

static std::string url(const char* path) { return std::string(kBase) + path; }

static Handle g_running;   // so a progress handler can cancel what it is watching

static Response run(Request r)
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
            printf("FAIL: a request never came back at all\n");
            ++g_fail;
            break;
        }
    }
    g_running = Handle();
    return out;
}

static int64_t file_size(const std::string& path)
{
    struct _stat64 st;
    if (_stat64(path.c_str(), &st) != 0)
        return -1;
    return (int64_t)st.st_size;
}

//-----------------------------------------------------------------------------
// The plain ones
//-----------------------------------------------------------------------------

static bool test_smoke()
{
    const Response r = run(Request(Method::Get, url("/get")));
    say("GET /get", r);
    if (r.failed())
    {
        printf("\nthe network, or httpbin.org, is not answering: %s\n", r.message.c_str());
        return false;
    }

    check_int(r.status, 200, "a plain GET comes back 200");
    check(r.ok(), "and ok()");
    check(has(r.text(), "\"url\""), "with httpbin's own JSON in it");
    check(r.elapsed_ms > 0, "and a time it took");
    check_int((int)r.attempts, 1, "one attempt");
    check(r.downloaded == (int64_t)r.body.size(), "downloaded counts the body");
    return true;
}

static void test_status_codes()
{
    const Response r = run(Request(Method::Get, url("/status/404")));
    say("GET /status/404", r);
    check_int(r.status, 404, "a 404 is a 404");
    check(!r.ok(), "and not ok()");
    check(!r.failed(), "but not an error either -- the server answered");
}

static void test_post()
{
    Request r(Method::Post, url("/post"));
    r.content("{\"from\":\"DIL\",\"version\":13}", "application/json");
    const Response resp = run(r);
    say("POST /post", resp);
    check_int(resp.status, 200, "a POST with a body comes back 200");
    check(has(resp.text(), "\"from\": \"DIL\""), "and the body is echoed back");
    check(resp.uploaded == 27, "uploaded counts the body sent");
}

static void test_redirects()
{
    const Response r = run(Request(Method::Get, url("/redirect/2")));
    say("GET /redirect/2", r);
    check_int(r.status, 200, "two redirects are followed to a 200");
    check(has(r.url, "/get"), "and the response says where it ended up");
}

static void test_gzip()
{
    const Response r = run(Request(Method::Get, url("/gzip")));
    say("GET /gzip", r);
    check_int(r.status, 200, "a gzipped answer comes back 200");
    check(has(r.text(), "\"gzipped\": true"),
          "and is decompressed, as it is on the phone");
}

static void test_head()
{
    const Response r = run(Request(Method::Head, url("/get")));
    say("HEAD /get", r);
    check_int(r.status, 200, "HEAD comes back 200");
    check(r.body.empty(), "with no body");
}

static void test_headers()
{
    Request r(Method::Get, url("/headers"));
    r.header("X-Dil", "stage-4");
    const Response resp = run(r);
    say("GET /headers", resp);
    check(has(resp.text(), "stage-4"), "a request header reaches the server");
    check(!resp.headers.value("Content-Type").empty(), "and the answer's headers come back");
}

static void test_auth()
{
    Request r(Method::Get, url("/basic-auth/dil/secret"));
    r.basic("dil", "secret");
    const Response resp = run(r);
    say("GET /basic-auth", resp);
    check_int(resp.status, 200, "basic auth is accepted");
}

static void test_timeout()
{
    Request r(Method::Get, url("/delay/5"));
    r.timeout(10000, 1500);
    const Response resp = run(r);
    say("GET /delay/5 (1.5s)", resp);
    check(resp.error == Error::Timeout, "a read timeout is a Timeout");
}

static void test_bad_host()
{
    const Response r = run(Request(Method::Get, "https://dil-no-such-host.invalid/x"));
    say("GET a bad host", r);
    check(r.error == Error::Resolve || r.error == Error::Connect,
          "a host that does not exist is a Resolve");
}

// A proxy nothing is listening behind: the request must stop at the proxy
// rather than quietly going direct. Setting WINHTTP_OPTION_PROXY on a request
// handle does not do it -- the session's automatic proxy lookup wins -- so a
// request that names one gets a session of its own; this is what says so.
static void test_proxy()
{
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

static void test_cleartext()
{
    const Response r = run(Request(Method::Get, "http://httpbin.org/get"));
    say("GET http:// (no opt-in)", r);
    check(r.error == Error::Unsupported, "plain http is refused without the opt-in");
}

static void test_retry()
{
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

static void test_download(const std::string& dir)
{
    const std::string path = dir + "\\down.bin";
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

static void test_cancel(const std::string& dir)
{
    const std::string path = dir + "\\cancelled.bin";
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

static void test_upload(const std::string& dir)
{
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

static void test_multipart(const std::string& dir)
{
    const std::string path = dir + "\\part.txt";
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

static void test_streamed_chunks()
{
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

//-----------------------------------------------------------------------------
// Cookies, pins and a CA
//-----------------------------------------------------------------------------

static void test_cookies()
{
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

static std::string learn_pin()
{
    Request r(Method::Get, url("/get"));
    r.tls.report_peer_pin = true;
    const Response resp   = run(r);
    say("learn the pin", resp);
    check(!resp.peer_pin.empty(), "the server's own pin can be read");
    return resp.peer_pin;
}

static void test_pins(const std::string& pin)
{
    if (pin.empty())
    {
        skip("pinning (no pin was read)");
        return;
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
}

static std::string read_file(const char* path)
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

static void test_custom_ca(const char* right_path, const char* wrong_path)
{
    const std::string right = right_path ? read_file(right_path) : std::string();
    const std::string wrong = wrong_path ? read_file(wrong_path) : std::string();

    if (right.empty() || wrong.empty())
    {
        skip("a custom CA (no PEM files were given)");
        return;
    }

    {
        Request r(Method::Get, url("/get"));
        r.tls.ca_pem = right;
        const Response resp = run(r);
        say("the right CA", resp);
        check_int(resp.status, 200, "a request trusting the server's own root works");
    }
    {
        Request r(Method::Get, url("/get"));
        r.tls.ca_pem = wrong;
        const Response resp = run(r);
        say("a wrong CA", resp);
        check(resp.error == Error::Tls, "trusting only some other root refuses the server");
    }
}

//-----------------------------------------------------------------------------
// Reachability
//-----------------------------------------------------------------------------

static void test_reachability()
{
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

//-----------------------------------------------------------------------------

int main(int argc, char** argv)
{
    const char* right_ca = argc > 1 ? argv[1] : nullptr;
    const char* wrong_ca = argc > 2 ? argv[2] : nullptr;

    char dir[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, dir);
    const std::string work = dir;

    printf("dil::net over WinHTTP, against the real internet\n\n");

    if (!test_smoke())
    {
        printf("\ndil::net WinHTTP test: could not reach the network\n");
        return 2;
    }

    test_status_codes();
    test_post();
    test_redirects();
    test_gzip();
    test_head();
    test_headers();
    test_auth();
    test_cleartext();
    test_bad_host();
    test_proxy();
    test_timeout();
    test_retry();

    test_download(work);
    test_cancel(work);
    test_streamed_chunks();
    test_upload(work);
    test_multipart(work);

    test_cookies();
    test_pins(learn_pin());
    test_custom_ca(right_ca, wrong_ca);

    test_reachability();

    printf("\n");
    if (g_fail == 0)
        printf("dil::net WinHTTP test: all checks passed%s\n",
               g_skipped ? " (with skips, see above)" : "");
    else
        printf("dil::net WinHTTP test: %d check(s) failed\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
