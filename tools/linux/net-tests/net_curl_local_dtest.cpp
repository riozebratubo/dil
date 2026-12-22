// The libcurl backend (dil/net/dil_net_curl.cpp) against local servers -- no internet.
//
//   tools/linux/net-tests/run.sh          (makes the certificates, starts http_server.py on 18080 (plain) and
//                                           18443 (TLS, a self-signed certificate), and runs this)
//
// What net_win32_dtest.cpp checks of WinHTTP over httpbin.org, plus what only a local server can show: that a
// wrong pin leaves the server's request log untouched (the pin is checked inside the handshake and not a byte of
// the request goes out), that a pinned request never rides on a connection made earlier, that a cancel breaks a
// request that is waiting for the first byte, and that two requests share a connection.
//
// The addresses and files come from the environment run.sh sets; a suite started by hand without them skips.

#include "test_support.h"

#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <thread>
#include <vector>

using namespace dil::net;
using nt::env;
using nt::has;
using nt::run;

namespace {

std::string http(const char* path) { return env("DIL_TEST_HTTP") + path; }
std::string https(const char* path) { return env("DIL_TEST_HTTPS") + path; }
std::string scratch() { return env("DIL_TEST_SCRATCH").empty() ? "/tmp" : env("DIL_TEST_SCRATCH"); }

Request plain(Method m, const char* path)
{
    Request r(m, http(path));
    r.tls.allow_cleartext = true;
    r.connect_timeout_ms  = 5000;
    r.read_timeout_ms     = 20000;
    return r;
}

Request secure(Method m, const char* path)
{
    Request r(m, https(path));
    r.connect_timeout_ms = 5000;
    r.read_timeout_ms    = 20000;
    return r;
}

int64_t file_size(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? (int64_t)st.st_size : -1;
}

} // namespace

#define NEED_HTTP()                                                                                    \
    if (env("DIL_TEST_HTTP").empty())                                                                  \
        SKIP("DIL_TEST_HTTP is not set: run tools/linux/net-tests/run.sh")
#define NEED_HTTPS()                                                                                   \
    if (env("DIL_TEST_HTTPS").empty() || env("DIL_TEST_SPKI_PIN").empty())                             \
        SKIP("DIL_TEST_HTTPS is not set: run tools/linux/net-tests/run.sh")

//-----------------------------------------------------------------------------
// Plain http
//-----------------------------------------------------------------------------

DIL_TEST(Curl, get)
{
    NEED_HTTP();
    Request r = plain(Method::Get, "/echo");
    r.header("X-Dil", "linux-l7");
    const Response resp = run(r);
    VERIFY2(resp.ok(), resp.summary());
    COMPARE(resp.status, 200);
    VERIFY(has(resp.text(), "\"method\": \"GET\""));
    VERIFY2(has(resp.text(), "linux-l7"), "a request header reaches the server");
    VERIFY(has(resp.headers.value("Content-Type"), "application/json"));
    VERIFY2(has(resp.headers.value("Server"), "dil-test"), "and the answer's headers come back");
    VERIFY2(has(resp.text(), "DIL/1.0"), "the default User-Agent");
    VERIFY(resp.elapsed_ms > 0);
    COMPARE(resp.attempts, 1);
    VERIFY(resp.downloaded == (int64_t)resp.body.size());
    VERIFY(has(resp.url, "/echo"));
    COMPARE(resp.status_text, std::string("OK"));
}

DIL_TEST(Curl, status_codes)
{
    NEED_HTTP();
    const Response r404 = run(plain(Method::Get, "/status/404"));
    COMPARE(r404.status, 404);
    VERIFY(!r404.ok());
    VERIFY2(!r404.failed(), "a 404 is the server's answer, not an error");
    const Response r204 = run(plain(Method::Get, "/nobody"));
    COMPARE(r204.status, 204);
    VERIFY(r204.body.empty());
    const Response r503 = run(plain(Method::Get, "/status/503"));
    COMPARE(r503.status, 503);
}

DIL_TEST(Curl, methods_and_bodies)
{
    NEED_HTTP();
    Request post = plain(Method::Post, "/echo");
    post.content("{\"from\":\"DIL\",\"version\":13}", "application/json");
    const Response p = run(post);
    COMPARE(p.status, 200);
    VERIFY2(has(p.text(), "\\\"from\\\":\\\"DIL\\\""), p.text());
    VERIFY2(has(p.text(), "\"body_len\": 27"), p.text());
    VERIFY2(has(p.text(), "\"chunked\": false"), "a known length is sent with a Content-Length");
    COMPARE(p.uploaded, (int64_t)27);

    for (Method m : { Method::Put, Method::Patch, Method::Delete })
    {
        Request r = plain(m, "/echo");
        if (m != Method::Delete)
            r.content("x=1", "text/plain");
        const Response resp = run(r);
        COMPARE(resp.status, 200);
        VERIFY2(has(resp.text(), std::string("\"method\": \"") + method_name(m) + "\""), resp.text());
    }

    // A POST with no body still says so.
    const Response empty = run(plain(Method::Post, "/echo"));
    COMPARE(empty.status, 200);
    VERIFY2(has(empty.text(), "\"body_len\": 0"), empty.text());
}

DIL_TEST(Curl, head)
{
    NEED_HTTP();
    const Response r = run(plain(Method::Head, "/echo"));
    COMPARE(r.status, 200);
    VERIFY(r.body.empty());
    VERIFY2(!r.headers.value("Content-Length").empty(), "HEAD still carries the headers a GET would");
}

DIL_TEST(Curl, gzip)
{
    NEED_HTTP();
    const Response r = run(plain(Method::Get, "/gzip"));
    COMPARE(r.status, 200);
    VERIFY2(has(r.text(), "\"gzipped\": true"), "decompressed, as on the phone: " + r.text());
}

DIL_TEST(Curl, redirects_are_the_cores)
{
    NEED_HTTP();
    // The backend never follows: with following off the 302 and its Location come back as they are.
    Request one = plain(Method::Get, "/redirect/1");
    one.follow_redirects = false;
    const Response raw   = run(one);
    COMPARE(raw.status, 302);
    COMPARE(raw.headers.value("Location"), std::string("/redirect/0"));

    // With it on, the core follows them all.
    const Response three = run(plain(Method::Get, "/redirect/3"));
    COMPARE(three.status, 200);
    VERIFY2(has(three.url, "/echo"), three.url);

    // A POST answered with 302 becomes a GET with no body.
    Request post = plain(Method::Post, "/redirect/1");
    post.content("dropped", "text/plain");
    const Response after = run(post);
    COMPARE(after.status, 200);
    VERIFY2(has(after.text(), "\"method\": \"GET\""), after.text());
    VERIFY2(has(after.text(), "\"body_len\": 0"), after.text());
}

DIL_TEST(Curl, failures)
{
    NEED_HTTP();
    Request refused(Method::Get, "http://127.0.0.1:1/x");
    refused.tls.allow_cleartext = true;
    refused.connect_timeout_ms  = 3000;
    const Response a = run(refused);
    COMPARE(a.error, Error::Connect);
    COMPARE(a.status, 0);

    Request nohost(Method::Get, "https://dil-no-such-host.invalid/x");
    nohost.connect_timeout_ms = 5000;
    const Response b          = run(nohost);
    VERIFY2(b.error == Error::Resolve || b.error == Error::Connect, b.summary());

    // Plain http is refused without the opt-in, by the core, before curl is asked.
    Request cleartext(Method::Get, http("/echo"));
    COMPARE(run(cleartext).error, Error::Unsupported);
}

DIL_TEST(Curl, timeouts)
{
    NEED_HTTP();
    // The longest gap allowed between two pieces of the answer.
    Request slow = plain(Method::Get, "/delay/5");
    slow.timeout(5000, 1000);
    const auto t0   = std::chrono::steady_clock::now();
    const Response a = run(slow);
    const auto ms   = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    COMPARE(a.error, Error::Timeout);
    VERIFY2(ms < 4000, "the timeout came at about a second, not the server's five: " + std::to_string(ms));

    // The two-phase clock (the core's watchdog, above the backend): silent for too long before the first byte.
    Request first = plain(Method::Get, "/delay/4");
    first.phases(700, 0);
    const Response b = run(first);
    COMPARE(b.error, Error::Timeout);

    // ...and a stall in the middle of an answer that began.
    Request stall = plain(Method::Get, "/stall/100000");
    stall.phases(5000, 800);
    const Response c = run(stall);
    COMPARE(c.error, Error::Timeout);
}

DIL_TEST(Curl, retry)
{
    NEED_HTTP();
    Request r = plain(Method::Get, "/status/503");
    r.retry.attempts           = 2;
    r.retry.initial_backoff_ms = 100;
    const Response resp        = run(r);
    COMPARE(resp.status, 503);
    COMPARE(resp.attempts, 3);
}

//-----------------------------------------------------------------------------
// Moving bytes
//-----------------------------------------------------------------------------

DIL_TEST(Curl, download_to_a_file)
{
    NEED_HTTP();
    const std::string path = scratch() + "/curl-down.bin";
    unlink(path.c_str());
    float   seen = 0;
    Request r    = plain(Method::Get, "/bytes/2097152");
    r.download_to = path;
    r.on_progress = [&](const Progress& p) {
        if (p.fraction() > seen)
            seen = p.fraction();
    };
    const Response resp = run(r);
    COMPARE(resp.status, 200);
    VERIFY(resp.body.empty());
    COMPARE(resp.downloaded, (int64_t)2097152);
    COMPARE(file_size(resp.saved_to), (int64_t)2097152);
    VERIFY2(seen > 0.5f, "progress moved while it arrived");
    unlink(path.c_str());
}

DIL_TEST(Curl, streamed_chunks)
{
    NEED_HTTP();
    size_t  total  = 0;
    int     chunks = 0;
    Request r      = plain(Method::Get, "/stream/524288");   // chunked on the wire
    r.on_chunk = [&](const uint8_t*, size_t n) {
        total += n;
        ++chunks;
    };
    const Response resp = run(r);
    COMPARE(resp.status, 200);
    VERIFY(resp.body.empty());
    COMPARE(total, (size_t)524288);
    VERIFY2(chunks > 1, "in more than one piece");
}

DIL_TEST(Curl, cancel_a_download)
{
    NEED_HTTP();
    const std::string path = scratch() + "/curl-cancelled.bin";
    unlink(path.c_str());
    Request r    = plain(Method::Get, "/bytes/52428800");
    r.download_to = path;
    r.on_progress = [&](const Progress& p) {
        if (p.received > 64 * 1024 && nt::g_running.valid())
            nt::g_running.cancel();
    };
    const Response resp = run(r);
    COMPARE(resp.error, Error::Cancelled);
    VERIFY(resp.saved_to.empty());
    VERIFY2(file_size(path) < 0, "the partial file was removed");
}

DIL_TEST(Curl, cancel_while_waiting_for_the_first_byte)
{
    NEED_HTTP();
    // The server says nothing for ten seconds: only a wake-up of the transfer itself, from another thread,
    // breaks it out of waiting (curl_multi_wakeup, and the abort hook the core calls).
    Request r = plain(Method::Get, "/delay/10");
    std::thread canceller([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        if (nt::g_running.valid())
            nt::g_running.cancel();
    });
    const auto t0 = std::chrono::steady_clock::now();
    const Response resp = run(r, 8000);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    canceller.join();
    COMPARE(resp.error, Error::Cancelled);
    VERIFY2(ms < 3000, "the cancel took effect at once, not when the server answered: " + std::to_string(ms));
}

DIL_TEST(Curl, upload_from_a_file_and_from_a_callback)
{
    NEED_HTTP();
    const std::string path = scratch() + "/curl-up.txt";
    {
        FILE* f = fopen(path.c_str(), "wb");
        VERIFY(f != nullptr);
        for (int i = 0; i < 4096; ++i)
            fputs("dil-upload-0123456789\n", f);
        fclose(f);
    }
    const int64_t size = file_size(path);
    {
        float   seen = 0;
        Request r    = plain(Method::Post, "/echo");
        r.upload_from = path;
        r.headers.set("Content-Type", "text/plain");
        r.on_progress = [&](const Progress& p) {
            if (p.fraction() > seen)
                seen = p.fraction();
        };
        const Response resp = run(r);
        COMPARE(resp.status, 200);
        COMPARE(resp.uploaded, size);
        VERIFY2(has(resp.text(), "\"body_len\": " + std::to_string(size)), resp.text().substr(0, 400));
        VERIFY2(has(resp.text(), "\"chunked\": false"), "from a file the length is known");
        VERIFY(seen > 0);
    }
    {
        // A body of unknown length is sent chunked.
        int     left = 8;
        Request r    = plain(Method::Post, "/echo");
        r.headers.set("Content-Type", "text/plain");
        r.body_length = -1;
        r.body_source = [&](uint8_t* buf, size_t cap) -> size_t {
            if (left-- <= 0)
                return 0;
            const char*  line = "chunked-from-dil\n";
            const size_t n    = strlen(line);
            if (n > cap)
                return 0;
            memcpy(buf, line, n);
            return n;
        };
        const Response resp = run(r);
        COMPARE(resp.status, 200);
        VERIFY2(has(resp.text(), "\"chunked\": true"), resp.text());
        VERIFY2(has(resp.text(), "\"body_len\": 136"), resp.text());
        COMPARE(resp.uploaded, (int64_t)(8 * 17));
    }
    {
        // A big body held in memory.
        Request r = plain(Method::Post, "/echo");
        r.body.assign(3 * 1024 * 1024, 'z');
        r.headers.set("Content-Type", "application/octet-stream");
        const Response resp = run(r);
        COMPARE(resp.status, 200);
        VERIFY2(has(resp.text(), "\"body_len\": 3145728"), resp.text().substr(0, 200));
    }
    unlink(path.c_str());
}

DIL_TEST(Curl, multipart)
{
    NEED_HTTP();
    const std::string path = scratch() + "/curl-part.txt";
    {
        FILE* f = fopen(path.c_str(), "wb");
        VERIFY(f != nullptr);
        fputs("the file part's bytes", f);
        fclose(f);
    }
    Multipart m;
    m.field("note", "from DIL").file("payload", path, "text/plain");
    Request r = plain(Method::Post, "/echo");
    m.apply(r);
    const Response resp = run(r);
    COMPARE(resp.status, 200);
    VERIFY(has(resp.text(), "from DIL"));
    VERIFY(has(resp.text(), "the file part's bytes"));
    unlink(path.c_str());
}

DIL_TEST(Curl, cookies_and_auth)
{
    NEED_HTTP();
    cookies::enable(false);
    cookies::clear();
    const Response set = run(plain(Method::Get, "/cookies/set?dil=hello"));
    COMPARE(set.status, 200);   // the core followed the 302 to /cookies
    VERIFY2(has(set.text(), "dil=hello"), "the jar's cookie went out on the redirect's hop: " + set.text());
    COMPARE(cookies::count() >= 1, true);
    const Response show = run(plain(Method::Get, "/cookies"));
    VERIFY(has(show.text(), "dil=hello"));
    cookies::clear();

    Request ok = plain(Method::Get, "/basic-auth/dil/secret");
    ok.basic("dil", "secret");
    COMPARE(run(ok).status, 200);
    Request bad = plain(Method::Get, "/basic-auth/dil/secret");
    bad.basic("dil", "wrong");
    COMPARE(run(bad).status, 401);
}

DIL_TEST(Curl, connections_are_reused)
{
    NEED_HTTP();
    const Response a = run(plain(Method::Get, "/port"));
    const Response b = run(plain(Method::Get, "/port"));
    COMPARE(a.status, 200);
    VERIFY2(!a.text().empty() && a.text() == b.text(),
            "two requests to one host share a connection: " + a.text() + " / " + b.text());
}

DIL_TEST(Curl, many_at_once)
{
    NEED_HTTP();
    // Sixteen at a time, over the shared connection cache and DNS cache.
    std::atomic<int> done{ 0 };
    std::atomic<int> good{ 0 };
    std::vector<Handle> hs;
    for (int i = 0; i < 16; ++i)
    {
        Request r = plain(Method::Get, "/bytes/100000");
        hs.push_back(send(r, [&](const Response& resp) {
            if (resp.ok() && resp.body.size() == 100000)
                ++good;
            ++done;
        }));
    }
    VERIFY(nt::until([&] { return done == 16; }, 30000));
    COMPARE(good.load(), 16);
}

DIL_TEST(Curl, proxy_from_the_request_is_honoured)
{
    NEED_HTTP();
    // A proxy nothing listens behind: the request must stop at the proxy, not quietly go direct.
    Request r = plain(Method::Get, "/echo");
    r.proxy              = "127.0.0.1:9";
    r.connect_timeout_ms = 3000;
    const Response resp  = run(r);
    VERIFY2(resp.error == Error::Connect || resp.error == Error::Timeout, resp.summary());
}

//-----------------------------------------------------------------------------
// TLS: a self-signed certificate for 127.0.0.1
//-----------------------------------------------------------------------------

DIL_TEST(CurlTls, verification_is_on_by_default)
{
    NEED_HTTPS();
    const Response r = run(secure(Method::Get, "/echo"));
    COMPARE(r.error, Error::Tls);
    COMPARE(r.status, 0);
}

DIL_TEST(CurlTls, the_pin_can_be_learnt_and_is_the_one_openssl_computes)
{
    NEED_HTTPS();
    Request r = secure(Method::Get, "/echo");
    r.tls.verify          = false;
    r.tls.report_peer_pin = true;
    const Response resp   = run(r);
    VERIFY2(resp.ok(), resp.summary());
    COMPARE(resp.peer_pin, env("DIL_TEST_SPKI_PIN"));
    COMPARE(resp.peer_cert, env("DIL_TEST_CERT_PIN"));
}

// The server's request log is the witness: a refused pin leaves it exactly as it was.
static int requests_logged() { return nt::count_lines_with(nt::slurp(env("DIL_TEST_HTTPS_LOG")), "POST /echo"); }

static Request pinned_post(const std::string& pin)
{
    Request r = secure(Method::Post, "/echo");
    r.tls.verify = false;   // trust on first use: the pin is the only check
    if (!pin.empty())
        r.pin(pin);
    r.headers.set("Authorization", "Bearer do-not-leak-me");
    r.content("{\"card\": \"4111\"}", "application/json");
    return r;
}

DIL_TEST(CurlTls, a_wrong_public_key_pin_sends_nothing)
{
    NEED_HTTPS();
    const int before = requests_logged();
    const Response refused = run(pinned_post("sha256/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="));
    COMPARE(refused.error, Error::Tls);
    COMPARE(refused.status, 0);
    VERIFY2(has(refused.message, "does not match any pin"), refused.message);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    COMPARE(requests_logged(), before);
    VERIFY2(!has(nt::slurp(env("DIL_TEST_HTTPS_LOG")), "do-not-leak-me"), "the Authorization header never left");

    const Response ok = run(pinned_post(env("DIL_TEST_SPKI_PIN")));
    VERIFY2(ok.ok(), ok.summary());
    VERIFY(has(ok.text(), "4111"));
    COMPARE(requests_logged(), before + 1);
}

DIL_TEST(CurlTls, a_wrong_whole_certificate_pin_sends_nothing)
{
    NEED_HTTPS();
    // "cert-sha256/" cannot be given to curl: it goes through DIL's own HTTP/1.1 client over our TLS stream,
    // which checks every pin after the handshake and before a byte is written.
    const int before = requests_logged();
    const Response refused = run(pinned_post("cert-sha256/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="));
    COMPARE(refused.error, Error::Tls);
    VERIFY2(has(refused.message, "does not match any pin"), refused.message);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    COMPARE(requests_logged(), before);

    const Response ok = run(pinned_post(env("DIL_TEST_CERT_PIN")));
    VERIFY2(ok.ok(), ok.summary());
    VERIFY(has(ok.text(), "4111"));
    COMPARE(requests_logged(), before + 1);
}

DIL_TEST(CurlTls, either_pin_in_a_list_will_do)
{
    NEED_HTTPS();
    Request r = pinned_post("sha256/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    r.pin(env("DIL_TEST_SPKI_PIN"));
    VERIFY2(run(r).ok(), "the second pin matches");
}

DIL_TEST(CurlTls, a_pinned_request_never_rides_an_earlier_connection)
{
    NEED_HTTPS();
    // An unpinned request first, so a connection to this server is in the cache...
    Request first = secure(Method::Get, "/port");
    first.tls.verify = false;
    VERIFY(run(first).ok());
    // ...and a pinned one after it that must still be checked in a handshake of its own.
    Request second = secure(Method::Get, "/port");
    second.tls.verify = false;
    second.pin("sha256/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    COMPARE(run(second).error, Error::Tls);
}

DIL_TEST(CurlTls, a_private_ca_replaces_the_system_store)
{
    NEED_HTTPS();
    const std::string right = nt::slurp(env("DIL_TEST_CERT"));
    const std::string wrong = nt::slurp(env("DIL_TEST_OTHER_CERT"));
    VERIFY(!right.empty() && !wrong.empty());

    Request ok = secure(Method::Get, "/echo");
    ok.tls.ca_pem = right;
    const Response a = run(ok);
    VERIFY2(a.ok(), a.summary());

    Request bad = secure(Method::Get, "/echo");
    bad.tls.ca_pem = wrong;
    COMPARE(run(bad).error, Error::Tls);
}

DIL_TEST(CurlTls, http2_or_http1_it_works_either_way)
{
    NEED_HTTPS();
    Request r = secure(Method::Get, "/echo");
    r.tls.ca_pem = nt::slurp(env("DIL_TEST_CERT"));
    r.header("X-Dil", "tls");
    const Response resp = run(r);
    VERIFY2(resp.ok(), resp.summary());
    VERIFY(has(resp.text(), "\"X-Dil\": \"tls\""));
}
