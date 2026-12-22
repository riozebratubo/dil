// req_live_test.cpp ported onto dil/test. Same auth,
// cookies, TLS/proxy, body and file-result checks against the real internet
// through req_live.req, now DIL_TESTs with dil/test's own runner instead of a
// hand-rolled tally. req_live_test.cpp/req-live-test.ps1 stay as they are.
//
// Needs the internet: httpbin.org over WinHTTP. Net::probe must run first: it
// is what says the network could not be reached (SKIP() on every later test)
// rather than failing all of them one by one -- dil::test::run()'s default
// order is registration order, so this suite should not be run with -shuffle.
//
//   .\tests\net-req\req-live-dtest.ps1

#include "req_live.req.h"

#include "dil/net/dil_net.h"
#include "dil/net/dil_net_req.h"
#include "dil/net/dil_net_req_screen.h"
#include "dil/runtime/dil_screen.h"

#include "dil/test/dil_test.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
// The two Win32 calls the loop below uses, for a POSIX build.
typedef unsigned int DWORD;
static DWORD GetTickCount()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (DWORD)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}
static void Sleep(unsigned ms) { usleep(ms * 1000); }
#endif

#include <sys/stat.h>

#include <string>

namespace net = dil::net;
namespace rq  = dil::net::req;

//-----------------------------------------------------------------------------
// The host's two calls, and the frame loop that stands in for a host
//-----------------------------------------------------------------------------

namespace dil {

static void (*g_hook[8])() = {};
static int g_hooks         = 0;

void wake_host() {}

void add_frame_task_hook(void (*run)())
{
    for (int i = 0; i < g_hooks; ++i)
        if (g_hook[i] == run)
            return;
    if (g_hooks < 8)
        g_hook[g_hooks++] = run;
}

void run_frame_tasks()
{
    for (int i = 0; i < g_hooks && i < 8; ++i)
        if (g_hook[i])
            g_hook[i]();
}

namespace app {
State state() { return State::Active; }
}

} // namespace dil

//-----------------------------------------------------------------------------

namespace {

void check(bool cond, const char* what) { EXPECT2(cond, what); }

bool has(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

void say(const char* what, const rq::Outcome& o)
{
    printf("  %-22s %s\n", what, o.summary().c_str());
}

// One request, run the way a screen runs it: started here, delivered through a
// frame task. `send` is whatever the caller does with the class.
template <class Req, class Fn>
typename Req::Result run(Req& r, Fn start)
{
    typename Req::Result out;
    bool                 done = false;

    start(r, [&](const typename Req::Result& res) {
        out  = res;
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
    return out;
}

// The ordinary case: send() with nothing but a handler.
template <class Req>
typename Req::Result run(Req& r)
{
    return run(r, [](Req& one, std::function<void(const typename Req::Result&)> on_done) {
        one.send(on_done);
    });
}

long long file_size(const std::string& path)
{
#ifdef _WIN32
    struct _stat64 st;
    return _stat64(path.c_str(), &st) == 0 ? (long long)st.st_size : -1;
#else
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? (long long)st.st_size : -1;
#endif
}

std::string write_file(const std::string& path, const std::string& bytes)
{
    if (FILE* f = fopen(path.c_str(), "wb"))
    {
        fwrite(bytes.data(), 1, bytes.size(), f);
        fclose(f);
    }
    return path;
}

std::string work_dir()
{
#ifdef _WIN32
    char buf[MAX_PATH] = { 0 };
    GetTempPathA((DWORD)sizeof buf, buf);
    std::string dir = std::string(buf) + "dil-req-live-dtest";
    CreateDirectoryA(dir.c_str(), nullptr);
#else
    const char* t = getenv("TMPDIR");
    std::string dir = std::string(t && *t ? t : "/tmp") + "/dil-req-live-dtest";
    mkdir(dir.c_str(), 0755);
#endif
    return dir;
}

bool g_reachable = true;

} // namespace

//-----------------------------------------------------------------------------
// Nothing to reach: say so rather than failing every case
//-----------------------------------------------------------------------------

DIL_TEST(ReqLive, probe)
{
    req::BasicAuth probe;
    probe.set_Accept("application/json");
    const req::BasicAuth::Result res = probe.send_blocking();
    if (!res.success && (res.failure == rq::Failure::Resolve ||
                         res.failure == rq::Failure::Offline ||
                         res.failure == rq::Failure::Connect))
    {
        g_reachable = false;
        SKIP(std::string("the network could not be reached: ") + res.summary());
    }
}

//-----------------------------------------------------------------------------
// auth
//-----------------------------------------------------------------------------

DIL_TEST(ReqLive, auth)
{
    if (!g_reachable) SKIP("the network is not reachable (see ReqLive::probe)");

    {
        req::BasicAuth       r;
        req::BasicAuth::Result res = run(r);
        say("basic, right", res);
        check(res.success, "basic auth was accepted");
        check(has(res.text, "\"authenticated\": true"), "...and the server says so");
        check(has(res.text, "\"user\": \"dil\""), "...naming the user the .req declared");
    }

    {
        req::BasicWrong       r;
        req::BasicWrong::Result res = run(r);
        say("basic, wrong", res);
        check(!res.success, "the wrong password was refused");
        check(res.failure == rq::Failure::HttpStatus, "...as an http status");
        check(res.status == 401, "...401");
    }

    {
        req::BearerAuth       r;
        req::BearerAuth::Result res = run(r);
        say("bearer", res);
        check(res.success, "bearer auth was accepted");
        check(has(res.text, "\"token\": \"a-declared-token\""),
              "...and the token the .req interpolated came back");
    }
}

//-----------------------------------------------------------------------------
// cookies
//-----------------------------------------------------------------------------

DIL_TEST(ReqLive, cookies)
{
    if (!g_reachable) SKIP("the network is not reachable (see ReqLive::probe)");

    net::cookies::enable();

    {
        req::SetCookie       r;
        req::SetCookie::Result res = run(r);
        say("cookies/set", res);
        check(res.success, "the server was asked to set a cookie");
    }

    {
        req::GetCookies       r;
        req::GetCookies::Result res = run(r);
        say("cookies", res);
        check(res.success, "the second request went out");
        check(has(res.text, "\"dilreq\": \"kept\""),
              "...carrying the cookie the first one was given");
    }
}

//-----------------------------------------------------------------------------
// tls and proxy
//-----------------------------------------------------------------------------

DIL_TEST(ReqLive, tls_and_proxy)
{
    if (!g_reachable) SKIP("the network is not reachable (see ReqLive::probe)");

    {
        req::BadPin       r;
        req::BadPin::Result res = run(r);
        say("a wrong pin", res);
        check(!res.success, "a pin that is not the server's refuses the connection");
        check(res.failure == rq::Failure::Tls, "...as a TLS failure");
    }

    {
        req::DeadProxy       r;
        req::DeadProxy::Result res = run(r);
        say("a dead proxy", res);
        check(!res.success, "a proxy that is not listening stops the request");
        check(res.failure == rq::Failure::Connect || res.failure == rq::Failure::Timeout ||
                  res.failure == rq::Failure::Io,
              "...at the connection, which is where a proxy is");
    }
}

//-----------------------------------------------------------------------------
// the bodies
//-----------------------------------------------------------------------------

DIL_TEST(ReqLive, bodies)
{
    if (!g_reachable) SKIP("the network is not reachable (see ReqLive::probe)");

    {
        req::PostForm       r;
        req::PostForm::Result res = run(r);
        say("form", res);
        check(res.success, "the form body was accepted");
        check(has(res.text, "\"name\": \"ann\""), "...and httpbin read it as a form");
        check(has(res.text, "\"age\": \"7\""), "...with the int as text, which is what a form is");
    }

    {
        req::PostJson       r;
        req::PostJson::Result res = run(r);
        say("json", res);
        check(res.success, "the json body was accepted");
        check(has(res.text, "\"name\": \"ann\""), "...and httpbin parsed it as json");
        check(has(res.text, "\"age\": 7"), "...with the int as a number");
        check(has(res.text, "\"ok\": true"), "...and the bool as a bool");
    }

    {
        req::PostRaw r;
        r.set_Note("hello");
        req::PostRaw::Result res = run(r);
        say("raw", res);
        check(res.success, "the raw body was accepted");
        check(has(res.text, "\"data\": \"note=hello\""),
              "...and arrived interpolated, as bytes rather than a form");
    }

    {
        const std::string path = write_file(work_dir() + "/body.txt", "a file as the whole body");

        req::PostFileBody r;
        r.set_Path(path);
        req::PostFileBody::Result res = run(r);
        say("file body", res);
        check(res.success, "the file body was accepted");
        check(has(res.text, "a file as the whole body"), "...and the file's bytes arrived");
    }

    {
        const std::string photo =
            write_file(work_dir() + "/photo.png", std::string("\x89PNG\r\n\x1a\n") + "not really");

        req::PostMultipart r;
        r.set_photo(photo);
        req::PostMultipart::Result res = run(r);
        say("multipart", res);
        check(res.success, "the multipart body was accepted");
        check(has(res.text, "\"note\": \"from DIL\""), "...with the form part in `form`");
        check(has(res.text, "\"photo\":"), "...and the file part in `files`");
    }
}

//-----------------------------------------------------------------------------
// a file result, and progress
//-----------------------------------------------------------------------------

namespace {

// A stand-in for a DIL screen: what progress_into() writes onto one.
struct Screen
{
    float progress = -2.0f;
    float received = 0.0f;
    int   writes   = 0;

    void set_progress(float v)
    {
        progress = v;
        ++writes;
    }
    void set_received(float v) { received = v; }
};

} // namespace

DIL_TEST(ReqLive, file_result)
{
    if (!g_reachable) SKIP("the network is not reachable (see ReqLive::probe)");

    check(!rq::dirs().cache.empty(), "the platform named a cache directory");
    printf("  %-22s %s\n", "{cache}", rq::dirs().cache.c_str());

    {
        req::GetImage       r;
        req::GetImage::Result res = run(r);
        say("image/png", res);
        check(res.success, "the image was fetched");
        check(res.filename == "httpbin-getimage.png", "...under the name the template made");
        check(file_size(res.path) > 0, "...and there are bytes on disk");
        check(res.body.empty(), "...with nothing held in memory");

        // It really is a PNG, so the bytes went through untouched.
        char magic[8] = { 0 };
        if (FILE* f = fopen(res.path.c_str(), "rb"))
        {
            fread(magic, 1, sizeof magic, f);
            fclose(f);
        }
        check(memcmp(magic, "\x89PNG\r\n\x1a\n", 8) == 0, "...and they are a PNG");
        remove(res.path.c_str());
    }

    {
        // ...and a bigger one, watched the way a screen watches it.
        Screen screen;

        req::GetBig r;
        req::GetBig::Result res =
            run(r, [&](req::GetBig& one, std::function<void(const req::GetBig::Result&)> on_done) {
                one.send(on_done, rq::progress_into(&screen));
            });
        say("bytes/102400", res);
        check(res.success, "the big answer was written");
        check(file_size(res.path) == 102400, "...whole");
        check(screen.writes > 0, "progress_into() wrote the screen's property");
        check(screen.received > 0.0f, "...and the byte count with it");
        remove(res.path.c_str());
    }
}
