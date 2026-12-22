// tests/net-http/ws_dtest.cpp, generated for Linux by port_ws_test.py. See that script.
// WebSocket -- the codec against RFC 6455's own examples, then
// the whole client (dil_net_ws.cpp's threads and events, dil_net_ws_stream.cpp's
// handshake and framing) against tests/net-http/ws_server.py, directly and through
// proxy_server.py's NTLM proxy with CONNECT.
//
//   tools/linux/net-tests/run.sh   (starts both servers itself)
//
// Linux: the connection is the one the app has -- our own sockets, TLS from libcurl -- through
// dil_net_ws_curl.cpp, against the same servers.

#include "dil/net/dil_net.h"
#include "dil/net/dil_net_ws.h"
#include "dil/net/dil_net_ws_backend.h"

#include "dil/test/dil_test.h"


#include <chrono>
#include <fstream>
#include <functional>
#include <sstream>
#include <thread>

using namespace dil::net;
namespace wsd = dil::net::ws::detail;

//-----------------------------------------------------------------------------
// The runtime, the request backend (unused), and the WebSocket opener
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

// The request backend, reachability and the WebSocket opener are the Linux backend's own
// (dil_net_curl.cpp, dil_net_status_linux.cpp, dil_net_ws_curl.cpp); nothing is stubbed here.
#define NOT_ON_WINHTTP(why) (void)0

namespace {

const int kWs    = 18190;
const int kNtlm  = 18183;

std::string at(const char* path) { return "ws://127.0.0.1:" + std::to_string(kWs) + path; }

// Through the proxy: a name only proxy_server.py resolves (*.test is this
// machine), since WinHTTP will not use a proxy for 127.0.0.1.
std::string via_proxy(const char* path) { return "ws://ws.test:" + std::to_string(kWs) + path; }

ws::Options plain()
{
    ws::Options o;
    o.tls.allow_cleartext = true;
    return o;
}

// Pumps the frame thread until `done` says so or the time runs out.
bool until(const std::function<bool()>& done, int ms = 3000)
{
    for (int i = 0; i < ms / 5; ++i)
    {
        dil::run_frame_tasks();
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    dil::run_frame_tasks();
    return done();
}

std::string server_log()
{
    std::ifstream     f("build/net2-ws/ws.log");
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// A socket and everything that happened to it.
struct Watch
{
    ws::Socket               s;
    bool                     opened = false;
    std::string              protocol;
    std::vector<ws::Message> got;
    bool                     closed = false;
    int                      code   = 0;
    std::string              reason;
    std::vector<std::string> errors;

    explicit Watch(const std::string& url, const ws::Options& o = plain())
    {
        s = ws::Socket::open(url, o);
        s.on_open([this](const std::string& p) {
            opened   = true;
            protocol = p;
        });
        s.on_message([this](const ws::Message& m) { got.push_back(m); });
        s.on_close([this](int c, const std::string& r) {
            closed = true;
            code   = c;
            reason = r;
        });
        s.on_error([this](Error, const std::string& m) { errors.push_back(m); });
    }
};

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

} // namespace

//-----------------------------------------------------------------------------
// The codec
//-----------------------------------------------------------------------------

DIL_TEST(WsCodec, rfc6455_examples)
{
    // 1.3: the sample key and its accept.
    COMPARE(wsd::accept_for("dGhlIHNhbXBsZSBub25jZQ=="), std::string("s3pPLMBiTxaQ9kYGzzhZRbK+xOo="));
    // 5.7: a masked "Hello".
    COMPARE(wsd::encode_frame(wsd::OpText, "Hello", true, unhex("37fa213d")),
            unhex("818537fa213d7f9f4d5158"));

    // 5.7: an unmasked "Hello", and one in two fragments, split anywhere.
    const std::string frames = unhex("810548656c6c6f") + unhex("01034865" "6c") + unhex("80026c6f");
    for (size_t cut = 0; cut <= frames.size(); ++cut)
    {
        wsd::FrameReader r;
        r.add((const uint8_t*)frames.data(), cut);
        std::vector<wsd::FrameReader::Frame> seen;
        wsd::FrameReader::Frame              f;
        int                                  code = 0;
        std::string                          why;
        while (r.next(f, 1 << 20, code, why) == 1)
            seen.push_back(f);
        r.add((const uint8_t*)frames.data() + cut, frames.size() - cut);
        while (r.next(f, 1 << 20, code, why) == 1)
            seen.push_back(f);
        COMPARE(seen.size(), (size_t)3);
        COMPARE(seen[0].payload, std::string("Hello"));
        VERIFY(!seen[1].fin && seen[1].op == wsd::OpText);
        VERIFY(seen[2].fin && seen[2].op == wsd::Continuation);
    }

    // 64-bit and 16-bit lengths.
    const std::string big = wsd::encode_frame(wsd::OpBinary, std::string(70000, 'x'));
    COMPARE((uint8_t)big[1], (uint8_t)(0x80 | 127));
    const std::string mid = wsd::encode_frame(wsd::OpBinary, std::string(300, 'x'));
    COMPARE((uint8_t)mid[1], (uint8_t)(0x80 | 126));
}

DIL_TEST(WsCodec, bad_frames)
{
    auto bad = [](const std::string& bytes, int want_code) {
        wsd::FrameReader r;
        r.add((const uint8_t*)bytes.data(), bytes.size());
        wsd::FrameReader::Frame f;
        int                     code = 0;
        std::string             why;
        return r.next(f, 1000, code, why) == -1 && code == want_code;
    };
    VERIFY(bad(unhex("8185000000004142434445"), ws::ProtocolError));   // masked from a server
    VERIFY(bad(unhex("097e0100") + std::string(256, 'x'), ws::ProtocolError));   // fragmented ping
    VERIFY(bad(unhex("c10141"), ws::ProtocolError));                   // RSV1 without an extension
    VERIFY(bad(unhex("837e0400"), ws::ProtocolError));                 // opcode 3
    VERIFY(bad(unhex("827e2710"), ws::TooBig));                        // 10000 > 1000
}

DIL_TEST(WsCodec, utf8)
{
    VERIFY(wsd::valid_utf8("plain"));
    VERIFY(wsd::valid_utf8("caf\xc3\xa9 \xf0\x9f\x98\x80"));
    VERIFY(!wsd::valid_utf8("\xc3"));
    VERIFY(!wsd::valid_utf8("\xc0\xaf"));
    VERIFY(!wsd::valid_utf8("\xed\xa0\x80"));
    VERIFY(!wsd::valid_utf8("\xff"));
    COMPARE(wsd::sha1("abc").size(), (size_t)20);
}

//-----------------------------------------------------------------------------
// Against the server
//-----------------------------------------------------------------------------

DIL_TEST(Ws, echo_text_and_binary)
{
    Watch w(at("/echo"));
    VERIFY(w.s.send_text("queued before it opened"));   // waits for the handshake
    VERIFY(until([&] { return w.opened; }));
    COMPARE(w.s.state(), ws::State::Open);
    COMPARE(w.s.handshake_status(), 101);
    w.s.send_text("h\xc3\xa9llo");
    w.s.send_binary(std::string("\0\1\2\3", 4));
    VERIFY(until([&] { return w.got.size() >= 3; }));
    COMPARE(w.got[0].data, std::string("queued before it opened"));
    COMPARE(w.got[1].data, std::string("h\xc3\xa9llo"));
    VERIFY(!w.got[1].binary);
    VERIFY(w.got[2].binary);
    COMPARE(w.got[2].data, std::string("\0\1\2\3", 4));

    w.s.close(ws::Normal, "done");
    VERIFY(until([&] { return w.closed; }));
    COMPARE(w.code, (int)ws::Normal);
    VERIFY(w.errors.empty());
    COMPARE(w.s.state(), ws::State::Closed);
    VERIFY(server_log().find("close 1000 done") != std::string::npos);
}

DIL_TEST(Ws, subprotocol)
{
    ws::Options o = plain();
    o.protocols   = { "chat.v1", "chat.v2" };
    o.origin      = "https://app.example";
    Watch w(at("/proto"), o);
    VERIFY(until([&] { return w.opened; }));
    COMPARE(w.protocol, std::string("chat.v2"));
    COMPARE(w.s.protocol(), std::string("chat.v2"));
    VERIFY(server_log().find("open /proto origin=https://app.example") != std::string::npos);
}

DIL_TEST(Ws, refused_handshake)
{
    Watch w(at("/reject"));
    VERIFY(until([&] { return w.closed; }));
    VERIFY(!w.opened);
    COMPARE(w.code, (int)ws::Abnormal);
    COMPARE(w.errors.size(), (size_t)1);
    COMPARE(w.s.handshake_status(), 403);
}

DIL_TEST(Ws, server_closes)
{
    Watch w(at("/close"));
    VERIFY(until([&] { return w.closed; }));
    COMPARE(w.code, 4000);
    COMPARE(w.reason, std::string("bye"));
    VERIFY(w.errors.empty());
}

DIL_TEST(Ws, fragments_reassembled)
{
    Watch w(at("/big"));
    VERIFY(until([&] { return !w.got.empty(); }));
    COMPARE(w.got[0].data.size(), (size_t)300000);
    VERIFY(w.got[0].binary);
    COMPARE(w.got[0].data[0], 'a');
    COMPARE(w.got[0].data[299999], 'c');
}

DIL_TEST(Ws, server_ping_is_answered)
{
    Watch w(at("/ping"));
    VERIFY(until([&] { return !w.got.empty(); }));
    COMPARE(w.got[0].data, std::string("pong:are you there"));
}

DIL_TEST(Ws, client_ping)
{
    NOT_ON_WINHTTP("WinHTTP offers no way to send a ping of the app's");
    Watch w(at("/echo"));
    VERIFY(until([&] { return w.opened; }));
    VERIFY(w.s.ping("hello?"));
    VERIFY(until([&] { return server_log().find("ping hello?") != std::string::npos; }));
}

DIL_TEST(Ws, bad_utf8_closes_1007)
{
    NOT_ON_WINHTTP("WinHTTP hands text over without checking it");
    Watch w(at("/badutf8"));
    VERIFY(until([&] { return w.closed; }));
    COMPARE(w.code, (int)ws::InvalidPayload);
    COMPARE(w.errors.size(), (size_t)1);
}

DIL_TEST(Ws, masked_server_frame_closes_1002)
{
    NOT_ON_WINHTTP("WinHTTP checks frames itself, and says so its own way");
    Watch w(at("/masked"));
    VERIFY(until([&] { return w.closed; }));
    COMPARE(w.code, (int)ws::ProtocolError);
}

DIL_TEST(Ws, close_waits_five_seconds_at_most)
{
    Watch w(at("/silent"));
    VERIFY(until([&] { return w.opened; }));
    const auto t0 = std::chrono::steady_clock::now();
    w.s.close(ws::Normal, "hello?");
    VERIFY(until([&] { return w.closed; }, 8000));
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    VERIFY2(s >= 4.5 && s < 7.0, std::to_string(s));
    VERIFY(w.errors.empty());   // our close, unanswered: not a failure
}

DIL_TEST(Ws, cookies_both_ways)
{
    auto jar = cookies::Jar::make();
    jar->set_from("http://127.0.0.1/", "sid=42");
    ws::Options o = plain();
    o.cookie_jar  = jar;
    Watch w(at("/cookie"), o);
    VERIFY(until([&] { return !w.got.empty(); }));
    COMPARE(w.got[0].data, std::string("sid=42"));

    Watch set(at("/setcookie"), o);
    VERIFY(until([&] { return set.opened; }));
    VERIFY(jar->header_for("http://127.0.0.1/").find("ws=1") != std::string::npos);
}

DIL_TEST(Ws, dropping_the_handle_closes)
{
    // What the tests before this one opened, closed by now.
    VERIFY(until([&] { return ws::open_count() == 0; }));
    const int before = ws::open_count();
    {
        Watch w(at("/echo"));
        VERIFY(until([&] { return w.opened; }));
        COMPARE(ws::open_count(), before + 1);
    }
    VERIFY(until([&] { return server_log().find("close 1001") != std::string::npos; }));
    VERIFY(until([&] { return ws::open_count() == before; }));
}

DIL_TEST(Ws, cleartext_must_be_asked_for)
{
    Watch w(at("/echo"), ws::Options());
    VERIFY(until([&] { return w.closed; }));
    COMPARE(w.errors.size(), (size_t)1);
    VERIFY(!w.opened);
}

DIL_TEST(Ws, through_an_ntlm_proxy)
{
    ws::Options o    = plain();
    o.proxy          = "http://DOM%5Calice:s3cret@127.0.0.1:" + std::to_string(kNtlm);
    Watch w(via_proxy("/echo"), o);
    VERIFY(until([&] { return w.opened; }));
    w.s.send_text("tunnelled");
    VERIFY(until([&] { return !w.got.empty(); }));
    COMPARE(w.got[0].data, std::string("tunnelled"));
}

DIL_TEST(Ws, proxy_refuses)
{
    ws::Options o = plain();
    o.proxy       = "127.0.0.1:" + std::to_string(kNtlm);   // no credentials
    Watch w(via_proxy("/echo"), o);
    VERIFY(until([&] { return w.closed; }));
    COMPARE(w.s.handshake_status(), 407);
}
