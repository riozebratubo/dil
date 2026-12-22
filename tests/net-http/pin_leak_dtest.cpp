// Windows pinning, proved -- a request to a server whose key does
// not match its pin is refused after the TLS handshake and before a single
// byte of the request (its headers, an Authorization among them) is written.
// tests/net-http/tls_log_server.py writes down what each connection was sent.
//
//   .\tests\net-http\pin-leak-test.ps1      (makes the certificate, starts the server)
//
// The certificate is self-signed, so verification is off and the pin is the
// only check -- the trust-on-first-use pairing Tls describes. The right pin is
// learnt the way an app learns it: report_peer_pin on a first request.

#include "dil/net/dil_net.h"

#include "dil/test/dil_test.h"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>

using namespace dil::net;

namespace dil {
void wake_host() {}
void add_frame_task_hook(void (*)()) {}
} // namespace dil

namespace {

const char* const kUrl = "https://127.0.0.1:18443/secret";

std::string read_log()
{
    // tests/dil-test.sh keeps each architecture's work apart and says where.
    const char*       work = std::getenv("DTEST_WORK");
    std::ifstream     f(work && *work ? std::string(work) + "/tls.log" : std::string("build/net2-pin/tls.log"));
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string server_log()
{
    // The server writes when the client goes, which can take a while on a slow
    // machine (or under qemu): wait until the log has stopped changing.
    std::string last = read_log();
    for (int i = 0; i < 20; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        std::string now = read_log();
        if (now == last && i >= 1)
            return now;
        last = std::move(now);
    }
    return last;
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
    Request r(Method::Post, kUrl);
    r.tls.verify = false;
    r.headers.set("Authorization", "Bearer do-not-leak-me");
    r.content("{\"card\": \"4111\"}", "application/json");
    return r;
}

} // namespace

DIL_TEST(PinLeak, wrong_pin_sends_nothing)
{
    // Learn the server's pin, as an app would the first time.
    Request first = probe();
    first.tls.report_peer_pin = true;
    const Response learnt     = send(first);
    VERIFY2(learnt.ok(), learnt.summary());
    VERIFY(learnt.peer_pin.rfind("sha256/", 0) == 0);
    const int before = lines(server_log());

    // A pin that does not match: refused, and the server was sent nothing.
    Request wrong = probe();
    wrong.pin("sha256/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=");
    const Response refused = send(wrong);
    COMPARE(refused.error, Error::Tls);

    const std::string log = server_log();
    VERIFY2(lines(log) == before + 1, log);
    const std::string last = log.substr(log.rfind("conn "));
    VERIFY2(last.find(" bytes 0 ") != std::string::npos, "the server was sent something: " + last);
    VERIFY(log.find("do-not-leak-me") == std::string::npos ||
           log.find("do-not-leak-me") < log.rfind("conn "));

    // The right pin: through, and the server sees the request.
    Request right = probe();
    right.pin(learnt.peer_pin);
    const Response ok = send(right);
    VERIFY2(ok.ok(), ok.summary());
    COMPARE(ok.body, std::string("pinned ok"));
}
