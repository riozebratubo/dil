// tests/net-http/pin_leak_dtest.cpp for Linux: a wrong certificate pin is refused
// after the TLS handshake and before a single byte of the request -- its headers, an Authorization among them --
// is written. tests/net-http/tls_log_server.py writes down what each connection was sent ("conn <n> bytes <count> ...")
// and answers a request that does arrive with 200 "pinned ok".
//
//   tools/linux/net-tests/run.sh      (makes the certificate, starts the server on 18444)
//
// Both kinds of pin: "sha256/" (the public key: curl checks it inside the handshake, CURLOPT_PINNEDPUBLICKEY) and
// "cert-sha256/" (the whole certificate, which curl cannot pin: DIL's own HTTP/1.1 client over our TLS stream
// checks it before it writes). The certificate is self-signed, so verification is off and the pin is the only
// check -- trust on first use; the right pin is learnt the way an app learns it, with report_peer_pin.

#include "test_support.h"

using namespace dil::net;
using nt::env;

namespace {

std::string url() { return env("DIL_TEST_TLS_LOG_URL"); }

std::string server_log()
{
    std::this_thread::sleep_for(std::chrono::milliseconds(300));   // the server writes when the client goes
    return nt::slurp(env("DIL_TEST_TLS_LOG"));
}

int lines(const std::string& s)
{
    int n = 0;
    for (char c : s)
        n += c == '\n';
    return n;
}

Request probe()
{
    Request r(Method::Post, url());
    r.tls.verify = false;
    r.headers.set("Authorization", "Bearer do-not-leak-me");
    r.content("{\"card\": \"4111\"}", "application/json");
    return r;
}

void wrong_pin_sends_nothing(bool whole_certificate)
{
    // Learn the server's pin, as an app would the first time.
    Request first = probe();
    first.tls.report_peer_pin = true;
    const Response learnt     = nt::run(first);
    VERIFY2(learnt.ok(), learnt.summary());
    VERIFY(learnt.peer_pin.rfind("sha256/", 0) == 0);
    VERIFY(learnt.peer_cert.rfind("cert-sha256/", 0) == 0);
    const int before = lines(server_log());

    // A pin that does not match: refused, and the server was sent nothing.
    Request wrong = probe();
    wrong.pin(whole_certificate ? "cert-sha256/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="
                                : "sha256/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    const Response refused = nt::run(wrong);
    COMPARE(refused.error, Error::Tls);

    const std::string log = server_log();
    VERIFY2(lines(log) == before + 1, log);
    const std::string last = log.substr(log.rfind("conn "));
    // libcurl finishes the handshake and closes with nothing sent (" bytes 0 "); NSURLSession ends it inside the handshake,
    // where the server only sees the client go ("handshake-failed"): either way, nothing reached it.
    VERIFY2(last.find(" bytes 0 ") != std::string::npos || last.find("handshake-failed") != std::string::npos,
            "the server was sent something: " + last);
    VERIFY(log.find("do-not-leak-me") == std::string::npos || log.find("do-not-leak-me") < log.rfind("conn "));

    // The right pin: through, and the server sees the request.
    Request right = probe();
    right.pin(whole_certificate ? learnt.peer_cert : learnt.peer_pin);
    const Response ok = nt::run(right);
    VERIFY2(ok.ok(), ok.summary());
    COMPARE(ok.body, std::string("pinned ok"));
}

} // namespace

DIL_TEST(PinLeak, wrong_public_key_pin_sends_nothing)
{
    if (url().empty())
        SKIP("DIL_TEST_TLS_LOG_URL is not set: run tools/linux/net-tests/run.sh");
    wrong_pin_sends_nothing(false);
}

DIL_TEST(PinLeak, wrong_whole_certificate_pin_sends_nothing)
{
    if (url().empty())
        SKIP("DIL_TEST_TLS_LOG_URL is not set: run tools/linux/net-tests/run.sh");
    wrong_pin_sends_nothing(true);
}
