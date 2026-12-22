// WebSocket -- the codec against RFC 6455's own examples, then
// the whole client (dil_net_ws.cpp's threads and events, dil_net_ws_stream.cpp's
// handshake and framing) against tests/net-http/ws_server.py, directly and through
// proxy_server.py's NTLM proxy with CONNECT.
//
//   .\tests\net-http\ws-test.ps1        (starts both servers itself)
//
// The connection is Winsock (winsock_connector.h) where Android's is
// java.net.Socket; everything above the socket is the code the phone runs.

#include "dil/net/dil_net.h"
#include "dil/net/dil_net_ws.h"
#include "dil/net/dil_net_ws_backend.h"

#include "dil/test/dil_test.h"

#include "winsock_connector.h"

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

namespace {
winsock::Connector g_connector;
}

namespace dil {
namespace net {
namespace backend {
#ifndef WS_WINHTTP   // with it, dil_net_win32.cpp is linked and these are its
void perform(const Request&, Response& out, Transfer&)
{
    out.error   = Error::Unsupported;
    out.message = "no requests in this suite";
}
bool log_enabled() { return false; }
void log(const char*) {}
#endif
bool reachability(Reachability&) { return false; }
void watch_reachability(void (*)()) {}
void unwatch_reachability() {}
void reachability_foreground(bool) {}
} // namespace backend

#ifndef WS_WINHTTP
void enable_proxy_auth() {}
#endif

#ifndef WS_WINHTTP
namespace ws {
namespace detail {
// What dil_net_ws_android.cpp does, with Winsock for java.net.Socket.
Conn* open(const Target& t, OpenError& e, Abort& abort)
{
    net::detail::h1::Proxy p;
    if (!t.options.proxy.empty())
        net::detail::h1::parse_proxy(t.options.proxy, p);
    return open_over_stream(t, g_connector, p, e, abort);
}
bool can_ping() { return true; }
} // namespace detail
} // namespace ws
#endif
} // namespace net
} // namespace dil

// Built with WS_WINHTTP (ws-winhttp-test.ps1), the opener is
// dil_net_ws_win32.cpp's and a few answers are WinHTTP's own: it sends no ping
// of ours, it checks frames itself, and it will not use a proxy for a loopback
// address. Those tests say so and step aside.
#ifdef WS_WINHTTP
#define NOT_ON_WINHTTP(why) SKIP(why)
#else
#define NOT_ON_WINHTTP(why) (void)0
#endif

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

// With no ceiling (max_message as large as size_t), a 64-bit length of
// 2^64 - 1 made head + len wrap to 9, which nine bytes passed: the reader
// then copied 2^64 - 1 bytes (review 2026-11-03). It waits for them instead.
DIL_TEST(WsCodec, huge_length_without_a_ceiling_waits)
{
    const std::string bytes = unhex("827fffffffffffffffff") + "abcdef";
    wsd::FrameReader  r;
    r.add((const uint8_t*)bytes.data(), bytes.size());
    wsd::FrameReader::Frame f;
    int                     code = 0;
    std::string             why;
    COMPARE(r.next(f, (size_t)-1, code, why), 0);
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

DIL_TEST(WsCodec, close_reason_cut_between_characters)
{
    // 122 ASCII bytes and an 'é' (2 bytes): a 123-byte cut lands inside it.
    const std::string reason = std::string(122, 'a') + "\xc3\xa9" + "tail";
    const std::string cut    = wsd::utf8_prefix(reason, 123);
    COMPARE(cut.size(), (size_t)122);
    VERIFY(wsd::valid_utf8(cut));
    // A 4-byte character across the cut goes whole, and short reasons stay.
    COMPARE(wsd::utf8_prefix(std::string(121, 'a') + "\xf0\x9f\x98\x80", 123).size(), (size_t)121);
    COMPARE(wsd::utf8_prefix("done", 123), std::string("done"));
    COMPARE(wsd::utf8_prefix(std::string(123, 'b'), 123).size(), (size_t)123);
}

DIL_TEST(WsCodec, close_codes)
{
    for (int c : { 1000, 1001, 1002, 1003, 1007, 1008, 1009, 1010, 1011, 1012, 1013, 1014, 3000, 4999 })
        VERIFY2(wsd::valid_close_code(c), std::to_string(c).c_str());
    for (int c : { 0, 999, 1004, 1005, 1006, 1015, 1016, 2000, 2999, 5000, 65535 })
        VERIFY2(!wsd::valid_close_code(c), std::to_string(c).c_str());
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

// A handler that sets its own handler again, as a little state machine does:
// the function it runs in must outlive the call (review 2026-11-04b: pump()
// called through the stored std::function, which the assignment destroyed).
DIL_TEST(Ws, handler_replacing_itself_survives_the_call)
{
    struct Guard
    {
        bool* gone;
        ~Guard()
        {
            if (gone)
                *gone = true;
        }
        Guard(bool* g) : gone(g) {}
        Guard(const Guard& o) : gone(nullptr) { (void)o; }   // only the original reports
    };
    static bool original_gone = false;
    original_gone             = false;
    bool                  seen_alive = false;
    int                   second     = 0;
    std::shared_ptr<Guard> guard     = std::make_shared<Guard>(&original_gone);

    ws::Socket s = ws::Socket::open(at("/echo"), plain());
    bool       opened = false;
    s.on_open([&](const std::string&) { opened = true; });
    s.on_message([&s, &seen_alive, &second, g = std::move(guard)](const ws::Message&) {
        s.on_message([&second](const ws::Message&) { ++second; });
        // Still running in the first handler: its captures must be alive.
        seen_alive = !original_gone && g && g->gone == &original_gone;
    });
    VERIFY(until([&] { return opened; }));
    s.send_text("one");
    s.send_text("two");
    VERIFY(until([&] { return second >= 1; }));
    VERIFY(seen_alive);
    s.close(ws::Normal, "done");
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

DIL_TEST(Ws, close_with_a_reserved_code_closes_1002)
{
    // 1005 is what a close without a code reads as, never what one carries.
    NOT_ON_WINHTTP("WinHTTP refuses the code itself, and reports 1006");
    Watch w(at("/badclose"));
    VERIFY(until([&] { return w.closed; }));
    COMPARE(w.code, (int)ws::ProtocolError);
    COMPARE(w.errors.size(), (size_t)1);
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

// Review 2026-11-21d: the writer sleeps until its next clock runs out instead
// of waking every 100 ms. Its clocks still run: the keep-alive pings go out on
// time on a socket that says nothing, and a handshake never answered is broken
// off at connect_timeout_ms.
DIL_TEST(Ws, keepalive_pings_while_quiet)
{
    NOT_ON_WINHTTP("WinHTTP keeps the connection alive itself");
    const size_t mark = server_log().size();
    ws::Options  o    = plain();
    o.ping_interval_ms = 250;
    Watch w(at("/echo"), o);
    VERIFY(until([&] { return w.opened; }));
    // Quiet for a while, timed by the clock: until()'s 5 ms sleeps are a
    // scheduler tick each on Windows, so its own count runs long.
    const auto t0 = std::chrono::steady_clock::now();
    until([] { return false; }, 1100);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));   // the last one's line written
    const std::string log = server_log().substr(mark);
    int               n   = 0;
    for (size_t at = log.find("ping \n"); at != std::string::npos; at = log.find("ping \n", at + 1))
        ++n;
    const double want = s / 0.25;
    VERIFY2(n >= want - 2.0 && n <= want + 2.0,
            std::to_string(n) + " keep-alive pings in " + std::to_string(s) + " s at 250 ms");
}

DIL_TEST(Ws, an_unanswered_handshake_times_out)
{
#ifndef _WIN32
    SKIP("the listener here is Winsock's");
#else
    // A listener that never accepts: the connection is made (the backlog),
    // and the handshake's answer never comes.
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET      l = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family      = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port        = 0;
    VERIFY(::bind(l, (sockaddr*)&a, sizeof a) == 0 && ::listen(l, 4) == 0);
    int alen = sizeof a;
    ::getsockname(l, (sockaddr*)&a, &alen);
    const std::string url = "ws://127.0.0.1:" + std::to_string(ntohs(a.sin_port)) + "/";

    ws::Options o        = plain();
    o.connect_timeout_ms = 600;
    const auto t0        = std::chrono::steady_clock::now();
    {
        Watch w(url, o);
        VERIFY(until([&] { return w.closed; }, 5000));
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        VERIFY2(s >= 0.5 && s < 2.5, "broken off after " + std::to_string(s) + " s");
        VERIFY(!w.opened);
        VERIFY(!w.errors.empty());
    }
    ::closesocket(l);
#endif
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

// review 2026-11-02e: the handshake was written with the app's headers, origin
// and subprotocols as they came, so a CR/LF in one started a header of its
// own. Refused now, before any connection -- the rule a request is held to.
DIL_TEST(Ws, a_line_break_in_the_handshake_is_refused)
{
    struct Bad
    {
        const char* what;
        ws::Options o;
    };
    std::vector<Bad> bad;
    {
        ws::Options o = plain();
        o.headers.set("X-Token", "abc\r\nX-Injected: 1");
        bad.push_back({ "a header value", o });
    }
    {
        ws::Options o = plain();
        o.origin      = "https://a.example\r\nX-Injected: 1";
        bad.push_back({ "the origin", o });
    }
    {
        ws::Options o = plain();
        o.protocols   = { "chat", "v2\r\nX-Injected: 1" };
        bad.push_back({ "a subprotocol", o });
    }
    {
        ws::Options o = plain();
        o.protocols   = { "two words" };
        bad.push_back({ "a subprotocol that is no token", o });
    }
    for (const Bad& b : bad)
    {
        Watch w(at("/echo"), b.o);
        VERIFY2(until([&] { return w.closed; }), b.what);
        COMPARE(w.errors.size(), (size_t)1);
        VERIFY2(!w.opened, b.what);
    }
}

// review 2026-11-10: requests escape a space and the bytes past ASCII in their
// request line (perform_hops, since e24e6a9a); the handshake did not, and
// "ws://host/echo room" went out as "GET /echo room HTTP/1.1" -- a request line
// a server reads as the path "/echo" and a version of "room".
DIL_TEST(Ws, a_space_and_utf8_in_the_path_are_escaped_on_the_wire)
{
    Watch w(at("/echo room/\xC3\xA9?q=a b"));
    VERIFY(until([&] { return w.opened; }));
    VERIFY2(until([&] { return server_log().find("open /echo%20room/%C3%A9?q=a%20b ") != std::string::npos; }),
            server_log());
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
