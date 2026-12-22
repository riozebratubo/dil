// Proxy authentication, the Windows half: WinHTTP answering proxy_server.py's
// proxies once it is given credentials -- Basic, Digest and NTLM (SSPI's,
// checked by the proxy's own NTLMv2 arithmetic) -- the 407 standing when it is
// not, the credential store, and a body sent again after the 407.
//
//   .\tests\net-http\winhttp-proxy-test.ps1     (starts proxy_server.py itself)
//
// Plain http only: WinHTTP would do TLS inside a CONNECT tunnel, and the
// origin behind these proxies speaks none. Negotiate is not here either: SSPI
// wraps it in SPNEGO, which the test proxy does not unwrap -- that path is
// WinHTTP's own, tested by Windows.

#include "dil/net/dil_net.h"

#include "dil/test/dil_test.h"

#include <fstream>
#include <sstream>

using namespace dil::net;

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

const int kOrigin = 18180;
const int kBasic  = 18181;
const int kDigest = 18182;
const int kNtlm   = 18183;

// A name only the proxy knows (it maps *.test to this machine): WinHTTP
// bypasses a proxy for a loopback address, so 127.0.0.1 would never reach it.
std::string origin(const char* path) { return "http://origin.test:" + std::to_string(kOrigin) + path; }

Request via(int port, const char* user, const char* pass)
{
    Request r(Method::Get, origin("/echo"));
    r.proxy               = "127.0.0.1:" + std::to_string(port);
    r.proxy_user          = user;
    r.proxy_password      = pass;
    r.tls.allow_cleartext = true;
    r.read_timeout_ms     = 5000;
    return r;
}

std::string proxy_log()
{
    std::ifstream     f("build/net2-winhttp-proxy/proxy.log");
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

DIL_TEST(WinHttpProxy, basic)
{
    Response r = send(via(kBasic, "alice", "s3cret"));
    COMPARE(r.status, 200);
    VERIFY2(r.body.find("GET /echo") != std::string::npos, r.body);
}

DIL_TEST(WinHttpProxy, basic_wrong_is_the_answer)
{
    std::vector<ProxyChallenge> heard;
    on_proxy_auth_required([&](const ProxyChallenge& c) { heard.push_back(c); });
    Response r = send(via(kBasic, "alice", "wrong"));
    COMPARE(r.status, 407);
    dil::run_frame_tasks();
    COMPARE(heard.size(), (size_t)1);
    VERIFY(heard[0].refused);
    on_proxy_auth_required(nullptr);
}

DIL_TEST(WinHttpProxy, no_credentials_is_a_407)
{
    Response r = send(via(kBasic, "", ""));
    COMPARE(r.status, 407);
}

DIL_TEST(WinHttpProxy, digest)
{
    Response r = send(via(kDigest, "alice", "s3cret"));
    COMPARE(r.status, 200);
    VERIFY(proxy_log().find("digest ok") != std::string::npos);
}

DIL_TEST(WinHttpProxy, ntlm)
{
    Response r = send(via(kNtlm, "DOM\\alice", "s3cret"));
    COMPARE(r.status, 200);
    VERIFY2(proxy_log().find("ntlm type3 proof ok") != std::string::npos, proxy_log());
}

DIL_TEST(WinHttpProxy, post_again_after_407)
{
    Request r = via(kNtlm, "DOM\\alice", "s3cret");
    r.method  = Method::Post;
    r.content("posted through NTLM", "text/plain");
    Response out = send(r);
    VERIFY2(out.status == 200, out.summary());
    VERIFY2(out.body.find("posted through NTLM") != std::string::npos, out.body);
}

DIL_TEST(WinHttpProxy, store_and_proxy_string)
{
    clear_proxy_credentials();
    set_proxy_credentials("127.0.0.1:" + std::to_string(kDigest), "alice", "s3cret");
    Response r = send(via(kDigest, "", ""));
    COMPARE(r.status, 200);
    clear_proxy_credentials();

    Request s(Method::Get, origin("/echo"));
    s.proxy               = "http://alice:s3cret@127.0.0.1:" + std::to_string(kBasic);
    s.tls.allow_cleartext = true;
    COMPARE(send(s).status, 200);
}
