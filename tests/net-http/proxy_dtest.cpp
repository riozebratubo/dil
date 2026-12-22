// Proxy authentication -- NTLM's arithmetic against the spec's
// own example, then the whole of dil::net (the core, the credential store, the
// portable HTTP/1.1 client and its CONNECT tunnel) against tests/net-http's Python
// proxies, which demand Basic, Digest, NTLM or Negotiate and check each answer.
//
//   .\tests\net-http\proxy-test.ps1          (starts proxy_server.py itself)
//
// The backend here is what Android's becomes for a request with proxy
// credentials: detail::h1::perform() over a connector -- Winsock instead of
// java.net.Socket, and no TLS (see winsock_connector.h), so an "https" URL
// below is a real CONNECT tunnel to a plain origin.

#include "dil/net/dil_net.h"
#include "dil/net/dil_net_proxy.h"

#include "dil/test/dil_test.h"

#include "winsock_connector.h"

#include <stdio.h>

#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>

using namespace dil::net;
using namespace dil::net::detail;

//-----------------------------------------------------------------------------
// The runtime, and a backend that is Android's proxy path on Winsock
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
} // namespace dil

namespace {
winsock::Connector g_connector;
}

namespace dil {
namespace net {
namespace backend {

void perform(const Request& r, Response& out, Transfer& t)
{
    h1::Proxy p;
    if (!r.proxy.empty() && !h1::parse_proxy(r.proxy, p))
    {
        out.error   = Error::BadUrl;
        out.message = "not a proxy: " + r.proxy;
        return;
    }
    h1::perform(r, out, t, g_connector, p);
}
bool log_enabled() { return false; }
void log(const char*) {}
bool reachability(Reachability&) { return false; }
void watch_reachability(void (*)()) {}
void unwatch_reachability() {}
void reachability_foreground(bool) {}

} // namespace backend

// The test's backend always takes the proxy path; nothing to install.
void enable_proxy_auth() {}

} // namespace net
} // namespace dil

namespace {

const int kOrigin    = 18180;
const int kBasic     = 18181;
const int kDigest    = 18182;
const int kNtlm      = 18183;
const int kNegotiate = 18184;
const int kNone      = 18185;

std::string origin(const char* path, bool tunnel = false)
{
    return std::string(tunnel ? "https" : "http") + "://127.0.0.1:" + std::to_string(kOrigin) + path;
}

std::string proxy(int port) { return "127.0.0.1:" + std::to_string(port); }

Request via(int port, const std::string& url, const char* user = "alice", const char* pass = "s3cret")
{
    Request r(Method::Get, url);
    r.proxy                = proxy(port);
    r.proxy_user           = user;
    r.proxy_password       = pass;
    r.tls.allow_cleartext  = true;
    r.read_timeout_ms      = 5000;
    return r;
}

std::string hex(const std::string& b)
{
    static const char* d = "0123456789abcdef";
    std::string        out;
    for (unsigned char c : b)
    {
        out += d[c >> 4];
        out += d[c & 15];
    }
    return out;
}

std::string unhex(const char* h)
{
    std::string out;
    for (size_t i = 0; h[i] && h[i + 1]; i += 2)
    {
        auto v = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
        out += (char)((v(h[i]) << 4) | v(h[i + 1]));
    }
    return out;
}

// What the proxies logged about the last request, for the scheme checks.
std::string proxy_log()
{
    std::ifstream     f("build/net2-proxy/proxy.log");
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

//-----------------------------------------------------------------------------
// NTLM, against MS-NLMP 4.2.4
//-----------------------------------------------------------------------------

DIL_TEST(Ntlm, md4_rfc1320)
{
    COMPARE(hex(ntlm::md4("")), std::string("31d6cfe0d16ae931b73c59d7e0c089c0"));
    COMPARE(hex(ntlm::md4("abc")), std::string("a448017aaf21d8525fc10ae87aa6729d"));
    COMPARE(hex(ntlm::md4("message digest")), std::string("d9130a8164549fe818874806e1c7014b"));
}

DIL_TEST(Ntlm, spec_example)
{
    // MS-NLMP 4.2.4: User "User", domain "Domain", password "Password".
    const std::string ntowf = ntlm::ntowf_v2("User", "Domain", "Password");
    COMPARE(hex(ntowf), std::string("0c868a403bfd7a93a3001ef22ef02e3f"));

    const std::string server8 = unhex("0123456789abcdef");
    const std::string client8 = unhex("aaaaaaaaaaaaaaaa");
    COMPARE(hex(ntlm::lm_v2(ntowf, server8, client8)),
            std::string("86c35097ac9cec102554764a57cccc19aaaaaaaaaaaaaaaa"));

    // temp: 0101 0000 0000 0000, time 0, the client challenge, 0, the target
    // info (NbDomainName "Domain", NbComputerName "Server", EOL), 0.
    const std::string info = unhex("02000c0044006f006d00610069006e0001000c005300650072007600650072000000"
                                   "0000");
    const std::string temp = unhex("0101000000000000") + std::string(8, '\0') + client8 +
                             std::string(4, '\0') + info + std::string(4, '\0');
    COMPARE(hex(ntlm::nt_proof(ntowf, server8, temp)), std::string("68cd0ab851e51c96aabc927bebef6a1c"));
}

DIL_TEST(Ntlm, messages)
{
    const std::string n = ntlm::negotiate_message();
    COMPARE(n.size(), (size_t)32);
    COMPARE(n.substr(0, 8), std::string("NTLMSSP\0", 8));

    std::string out;
    VERIFY(!ntlm::authenticate_message("not a challenge", "u", "d", "p", "w", out));
}

//-----------------------------------------------------------------------------
// ProxyAuth, alone
//-----------------------------------------------------------------------------

DIL_TEST(ProxyAuth, picks_the_strongest)
{
    Headers h;
    h.add("Proxy-Authenticate", "Basic realm=\"x\"");
    h.add("Proxy-Authenticate", "NTLM");
    ProxyAuth a("DOM\\alice", "pw");
    const std::string first = a.next(h, "GET", "http://x/");
    VERIFY(first.compare(0, 5, "NTLM ") == 0);
    VERIFY(a.connection_bound());

    ProxyAuth b("alice", "pw");
    Headers   basic;
    basic.add("Proxy-Authenticate", "Basic realm=\"x\"");
    COMPARE(b.next(basic, "GET", "http://x/"), std::string("Basic ") + base64_encode("alice:pw"));
    COMPARE(b.next(basic, "GET", "http://x/"), std::string());   // refused once: done

    ProxyAuth none("", "");
    COMPARE(none.next(basic, "GET", "http://x/"), std::string());

    std::string              realm;
    std::vector<std::string> offered = ProxyAuth::offered(basic, &realm);
    COMPARE(offered.size(), (size_t)1);
    COMPARE(realm, std::string("x"));
}

// Several challenges in one Proxy-Authenticate value (review 2026-11-01c): only
// the first scheme was read, so a Digest after a Basic went unseen and the
// password went in the clear; and a "basic" inside a quoted value was taken for
// an offer of Basic.
DIL_TEST(ProxyAuth, every_challenge_in_one_value)
{
    Headers both;
    both.add("Proxy-Authenticate", "Basic realm=\"p\", Digest realm=\"p\", nonce=\"abc\", qop=\"auth\"");
    ProxyAuth a("alice", "pw");
    const std::string first = a.next(both, "GET", "http://x/");
    VERIFY(first.compare(0, 7, "Digest ") == 0);
    COMPARE(ProxyAuth::offered(both).size(), (size_t)2);

    Headers quoted;
    quoted.add("Proxy-Authenticate", "Digest realm=\"corp, basic\", nonce=\"abc\", algorithm=SHA-512-256");
    ProxyAuth b("alice", "pw");
    COMPARE(b.next(quoted, "GET", "http://x/"), std::string());   // no Basic was offered
    std::string realm;
    COMPARE(ProxyAuth::offered(quoted, &realm).size(), (size_t)1);
    COMPARE(realm, std::string("corp, basic"));

    // Negotiate and NTLM listed together, and a token68 after a scheme.
    Headers two;
    two.add("Proxy-Authenticate", "Negotiate, NTLM");
    COMPARE(ProxyAuth::offered(two).size(), (size_t)2);
    Headers token;
    token.add("Proxy-Authenticate", "NTLM TlRMTVNTUAACAAAA==, Basic realm=\"r\"");
    std::vector<std::string> t = ProxyAuth::offered(token);
    COMPARE(t.size(), (size_t)2);
    COMPARE(t[1], std::string("Basic"));
}

//-----------------------------------------------------------------------------
// h1::Reader, over bytes in memory
//-----------------------------------------------------------------------------

namespace {

struct Bytes : h1::Stream
{
    std::string data;
    size_t      at = 0;

    explicit Bytes(std::string d) : data(std::move(d)) {}
    long read(uint8_t* b, size_t n) override
    {
        const size_t k = data.size() - at < n ? data.size() - at : n;
        memcpy(b, data.data() + at, k);
        at += k;
        return (long)k;
    }
    bool write(const uint8_t*, size_t) override { return true; }
    void close() override {}
};

bool append_to(void* ctx, const uint8_t* d, size_t n)
{
    ((std::string*)ctx)->append((const char*)d, n);
    return true;
}

} // namespace

DIL_TEST(H1Reader, folded_line_keeps_other_headers_of_its_name)
{
    Bytes s("HTTP/1.1 200 OK\r\nSet-Cookie: a=1\r\nSet-Cookie: b=2\r\n  ; Path=/\r\nContent-Length: 0\r\n\r\n");
    h1::Reader  r(s);
    int         status = 0;
    std::string text, why;
    Headers     h;
    Error       e;
    VERIFY(r.head(status, text, h, e, why));
    std::vector<std::string> cookies;
    for (size_t i = 0; i < h.size(); ++i)
        if (h[i].name == "Set-Cookie")
            cookies.push_back(h[i].value);
    COMPARE(cookies.size(), (size_t)2);
    COMPARE(cookies[0], std::string("a=1"));
    COMPARE(cookies[1], std::string("b=2 ; Path=/"));
}

DIL_TEST(H1Reader, chunk_size_that_is_not_a_number_fails)
{
    Bytes s("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;ext=1\r\nhello\r\nzz\r\nmore\r\n0\r\n\r\n");
    h1::Reader  r(s);
    int         status = 0;
    std::string text, why, body;
    Headers     h;
    Error       e;
    VERIFY(r.head(status, text, h, e, why));
    VERIFY(!r.body("GET", status, h, &append_to, &body, e, why));   // not the end of the body
    COMPARE(body, std::string("hello"));

    Bytes       ok("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\nA\r\n, chunk!!!\r\n0\r\n\r\n");
    h1::Reader  r2(ok);
    std::string body2;
    VERIFY(r2.head(status, text, h, e, why));
    VERIFY(r2.body("GET", status, h, &append_to, &body2, e, why));
    COMPARE(body2, std::string("hello, chunk!!!"));
}

// A Content-Length that is not a number (review 2026-11-04b): atoll() read
// "abc" as 0 and the body was cut to nothing; as the other backends read it,
// it is no length, and the body runs to the end of the stream.
DIL_TEST(H1Reader, a_content_length_that_is_not_a_number_reads_to_the_end)
{
    Bytes       s("HTTP/1.1 200 OK\r\nContent-Length: abc\r\n\r\nall of it");
    h1::Reader  r(s);
    int         status = 0;
    std::string text, why, body;
    Headers     h;
    Error       e;
    int64_t     total = 0;
    VERIFY(r.head(status, text, h, e, why));
    VERIFY(r.body("GET", status, h, &append_to, &body, e, why, &total));
    COMPARE(body, std::string("all of it"));
    COMPARE(total, (int64_t)-1);

    Bytes       big("HTTP/1.1 200 OK\r\nContent-Length: 99999999999999999999999\r\n\r\nxy");
    h1::Reader  r2(big);
    std::string body2;
    VERIFY(r2.head(status, text, h, e, why));
    VERIFY(r2.body("GET", status, h, &append_to, &body2, e, why, &total));
    COMPARE(body2, std::string("xy"));
    COMPARE(total, (int64_t)-1);
}

// A server that never ends its head, or only ever says 100 Continue (review
// 2026-11-05d): each line was held to 64 KB, the lines and the interim answers
// were not -- all of it kept, for as long as the server went on. Past 256 KB
// of headers, or 32 interim answers, the answer fails.
DIL_TEST(H1Reader, an_endless_head_or_endless_continues_fail)
{
    std::string endless = "HTTP/1.1 200 OK\r\n";
    for (int i = 0; i < 20000; ++i)
        endless += "X-Pad-" + std::to_string(i) + ": " + std::string(20, 'x') + "\r\n";   // ~600 KB
    endless += "\r\n";
    Bytes       s(endless);
    h1::Reader  r(s);
    int         status = 0;
    std::string text, why;
    Headers     h;
    Error       e = Error::None;
    VERIFY(!r.head(status, text, h, e, why));
    COMPARE((int)e, (int)Error::Io);
    VERIFY2(s.at < s.data.size(), "it stopped before reading all of it");

    std::string continues;
    for (int i = 0; i < 100; ++i)
        continues += "HTTP/1.1 100 Continue\r\n\r\n";
    continues += "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
    Bytes      c(continues);
    h1::Reader rc(c);
    VERIFY(!rc.head(status, text, h, e, why));
    COMPARE((int)e, (int)Error::Io);

    // What real servers send still reads: a few interim answers, a big head.
    std::string fine = "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 103 Early Hints\r\nLink: </a.css>\r\n\r\n"
                       "HTTP/1.1 200 OK\r\n";
    for (int i = 0; i < 2000; ++i)
        fine += "X-Pad-" + std::to_string(i) + ": " + std::string(20, 'x') + "\r\n";   // ~60 KB
    fine += "\r\n";
    Bytes      f(fine);
    h1::Reader rf(f);
    VERIFY(rf.head(status, text, h, e, why));
    COMPARE(status, 200);
    COMPARE(h.size(), (size_t)2000);
}

// A 407 whose body runs to the end of the connection (review 2026-11-05f): it
// named no `Connection: close`, so drain() took the connection for a live one,
// and the CONNECT that answered the challenge went out on the closed stream and
// failed instead of opening another.
namespace {

struct Scripted : h1::Stream
{
    std::string data;
    size_t      at = 0;
    std::string* wrote;

    Scripted(std::string d, std::string* w) : data(std::move(d)), wrote(w) {}
    long read(uint8_t* b, size_t n) override
    {
        const size_t k = data.size() - at < n ? data.size() - at : n;
        memcpy(b, data.data() + at, k);
        at += k;
        return (long)k;
    }
    // Written after the peer closed (everything read): the write fails.
    bool write(const uint8_t* d, size_t n) override
    {
        if (at >= data.size() && at > 0)
            return false;
        wrote->append((const char*)d, n);
        return true;
    }
    void close() override {}
};

struct ScriptedConnector : h1::Connector
{
    std::vector<std::string> answers;   // one per connection
    std::string              wrote;
    int                      connects = 0;

    h1::Stream* connect(const std::string&, int, int, int, Error& err, std::string& why) override
    {
        if (connects >= (int)answers.size())
        {
            err = Error::Connect;
            why = "no more connections";
            return nullptr;
        }
        return new Scripted(answers[(size_t)connects++], &wrote);
    }
    h1::Stream* secure(h1::Stream* plain, const std::string&, int, const Tls&, int, Response&, Error&,
                       std::string&) override
    {
        return plain;
    }
};

} // namespace

DIL_TEST(H1Tunnel, a_close_framed_407_answers_on_a_new_connection)
{
    ScriptedConnector c;
    c.answers.push_back("HTTP/1.1 407 Proxy Authentication Required\r\n"
                        "Proxy-Authenticate: Basic realm=\"r\"\r\n\r\nno length, to the end");
    c.answers.push_back("HTTP/1.1 200 Connection established\r\n\r\n");
    h1::Proxy p;
    p.host = "proxy";
    p.port = 3128;
    Response    out;
    Error       err = Error::None;
    std::string why;
    std::unique_ptr<h1::Stream> s(
        h1::open("origin", 443, false, Tls(), p, "alice", "s3cret", 1000, 1000, c, out, err, why, nullptr));
    VERIFY2(s != nullptr, why);
    COMPARE(c.connects, 2);
    VERIFY(c.wrote.find("Proxy-Authorization: Basic " + base64_encode("alice:s3cret")) != std::string::npos);
}

//-----------------------------------------------------------------------------
// Through the proxies
//-----------------------------------------------------------------------------

DIL_TEST(Proxy, no_auth_needed)
{
    Response r = send(via(kNone, origin("/echo")));
    COMPARE(r.status, 200);
    VERIFY(r.body.find("GET /echo HTTP/1.1") != std::string::npos);
}

DIL_TEST(Proxy, basic)
{
    Response r = send(via(kBasic, origin("/echo")));
    COMPARE(r.status, 200);
    VERIFY2(r.body.find("GET /echo") != std::string::npos, r.body);
    // The origin behind the proxy never sees the proxy's credentials.
    VERIFY(r.body.find("Proxy-Authorization") == std::string::npos);
}

DIL_TEST(Proxy, basic_wrong_password_is_the_answer)
{
    std::vector<ProxyChallenge> heard;
    on_proxy_auth_required([&](const ProxyChallenge& c) { heard.push_back(c); });

    Response r = send(via(kBasic, origin("/echo"), "alice", "wrong"));
    COMPARE(r.status, 407);
    VERIFY(r.error == Error::None);
    dil::run_frame_tasks();
    COMPARE(heard.size(), (size_t)1);
    VERIFY(heard[0].refused);
    COMPARE(heard[0].proxy, proxy(kBasic));
    COMPARE(heard[0].realm, std::string("dil-test"));
    VERIFY(!heard[0].schemes.empty() && heard[0].schemes[0] == "Basic");
    on_proxy_auth_required(nullptr);
}

DIL_TEST(Proxy, digest)
{
    Response r = send(via(kDigest, origin("/echo")));
    COMPARE(r.status, 200);
    VERIFY(proxy_log().find(std::to_string(kDigest) + " GET " + origin("/echo") + " digest ok") != std::string::npos);
}

DIL_TEST(Proxy, ntlm)
{
    Response r = send(via(kNtlm, origin("/echo"), "DOM\\alice"));
    COMPARE(r.status, 200);
    VERIFY2(proxy_log().find("ntlm type3 proof ok") != std::string::npos, proxy_log());
}

DIL_TEST(Proxy, ntlm_wrong_password)
{
    Response r = send(via(kNtlm, origin("/echo"), "DOM\\alice", "nope"));
    COMPARE(r.status, 407);
    VERIFY(proxy_log().find("ntlm type3 proof wrong") != std::string::npos);
}

DIL_TEST(Proxy, negotiate)
{
    Response r = send(via(kNegotiate, origin("/echo"), "DOM\\alice"));
    COMPARE(r.status, 200);
    VERIFY(proxy_log().find("negotiate type3 proof ok") != std::string::npos);
}

DIL_TEST(Proxy, post_body_sent_again_after_407)
{
    Request r = via(kNtlm, origin("/echo"), "DOM\\alice");
    r.method  = Method::Post;
    r.content("the body, twice if need be", "text/plain");
    Response out = send(r);
    COMPARE(out.status, 200);
    VERIFY2(out.body.find("the body, twice if need be") != std::string::npos, out.body);
}

DIL_TEST(Proxy, tunnel)
{
    const int before = g_connector.secured;
    Response  r      = send(via(kNtlm, origin("/echo", true), "DOM\\alice"));
    COMPARE(r.status, 200);
    COMPARE(g_connector.secured, before + 1);   // TLS was asked for, inside the tunnel
    VERIFY2(r.body.find("GET /echo HTTP/1.1") != std::string::npos, r.body);   // origin form inside
    VERIFY(proxy_log().find("CONNECT 127.0.0.1:" + std::to_string(kOrigin) + " ntlm type3 proof ok") !=
           std::string::npos);
}

DIL_TEST(Proxy, tunnel_basic_and_digest)
{
    COMPARE(send(via(kBasic, origin("/echo", true))).status, 200);
    COMPARE(send(via(kDigest, origin("/echo", true))).status, 200);
    COMPARE(send(via(kBasic, origin("/echo", true), "alice", "wrong")).status, 407);
}

DIL_TEST(Proxy, bodies_however_framed)
{
    COMPARE(send(via(kNone, origin("/chunked"))).body, std::string("hello, chunk"));
    COMPARE(send(via(kNone, origin("/chunked", true))).body, std::string("hello, chunk"));
    COMPARE(send(via(kNone, origin("/close", true))).body, std::string("until the end"));
    COMPARE(send(via(kNone, origin("/big/100000", true))).body.size(), (size_t)100000);

    // A body of no known length goes out chunked.
    Request up = via(kNone, origin("/echo", true));
    up.method  = Method::Post;
    std::string left = "streamed without a length";
    up.body_source = [&left](uint8_t* buf, size_t cap) {
        const size_t n = left.size() < cap ? left.size() : cap;
        memcpy(buf, left.data(), n);
        left.erase(0, n);
        return n;
    };
    up.body_length = -1;
    Response out   = send(up);
    VERIFY2(out.body.find("streamed without a length") != std::string::npos, out.body);
    VERIFY(out.body.find("Transfer-Encoding: chunked") != std::string::npos);
}

DIL_TEST(Proxy, credentials_in_the_proxy_string)
{
    Request r(Method::Get, origin("/echo"));
    r.proxy               = "http://alice:s3cret@127.0.0.1:" + std::to_string(kBasic);
    r.tls.allow_cleartext = true;
    COMPARE(send(r).status, 200);

    Request esc(Method::Get, origin("/echo"));
    esc.proxy               = "http://DOM%5Calice:s3cret@127.0.0.1:" + std::to_string(kNtlm);
    esc.tls.allow_cleartext = true;
    COMPARE(send(esc).status, 200);
}

DIL_TEST(Proxy, credential_store)
{
    clear_proxy_credentials();
    Request r(Method::Get, origin("/echo"));
    r.proxy               = proxy(kDigest);
    r.tls.allow_cleartext = true;
    COMPARE(send(r).status, 407);   // nobody said who to be

    set_proxy_credentials(proxy(kDigest), "alice", "s3cret");
    COMPARE(send(r).status, 200);

    clear_proxy_credentials();
    set_proxy_credentials("", "alice", "s3cret");   // any proxy
    r.proxy = "http://127.0.0.1:" + std::to_string(kBasic) + "/";
    COMPARE(send(r).status, 200);
    clear_proxy_credentials();
}

DIL_TEST(Proxy, cancel_reaches_a_blocked_read)
{
    // A request to a port nothing answers on promptly would do; instead,
    // cancel one in flight and insist it finishes quickly and says so.
    Request r = via(kNone, origin("/big/50000000", true));
    Handle  h = send(r, [](const Response&) {});
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    h.cancel();
    for (int i = 0; i < 500 && !h.finished(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    VERIFY(h.finished());
    pump();
    COMPARE(h.response().error, Error::Cancelled);
}
