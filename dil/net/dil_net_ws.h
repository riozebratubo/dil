// dil::net::ws -- WebSocket (RFC 6455), for a DIL app.
//
//     auto sock = dil::net::ws::Socket::open("wss://echo.example.org/");
//     sock.on_open([](const std::string&) { ... });
//     sock.on_message([](const dil::net::ws::Message& m) { log(m.data); });
//     sock.on_close([](int code, const std::string& reason) { ... });
//     sock.send_text("hello");
//
// The same thread rule as the rest of dil::net: open() returns at once, the
// connection is made on a thread of its own, and every handler runs on the
// frame thread, at the top of the next frame, in order. Handlers set straight
// after open() are in place before anything can arrive. Sending never waits:
// a message is queued and a writer thread puts it on the wire, in order.
//
// Under it, per platform:
//
//   Android   DIL's own framing (masking, fragments, ping/pong, the close
//             handshake, UTF-8 checked) over java.net.Socket / SSLSocket,
//             reached by plain JNI -- no .java. The request's Tls options
//             apply exactly as for a request (a CA, pins checked before a byte
//             of the handshake is written, verification off with DIL's dex),
//             and the system proxy (or Options::proxy) is tunnelled through
//             with CONNECT, answering its 407 as a request would.
//   Windows   WinHTTP's own WebSocket (WinHttpWebSocketCompleteUpgrade): the
//             system proxy, TLS and pins as for a request. WinHTTP answers
//             pings itself and keeps the connection alive at
//             Options::ping_interval_ms; ping() is refused there.
//
// Not here: permessage-deflate (no extension is offered), and a server.
//
// Its own translation units: an app that never names ws:: links none of it.
// The declarative element over it is `WebSocket { }` (dil_ws_object.h).
#pragma once

#include "dil/net/dil_net.h"

#include <stdint.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dil {
namespace net {
namespace ws {

enum class State
{
    Connecting,   // open() was called; the handshake is not done
    Open,         // messages flow both ways
    Closing,      // a close was sent or received, the other half is awaited
    Closed        // done, cleanly or not; on_close has been (or is about to be) called
};

// "connecting", "open", ...
const char* state_name(State s);

struct Options
{
    // Added to the handshake. A Cookie of the request's own is kept; the
    // cookie jar's are added to it as for a request.
    Headers headers;

    // Sec-WebSocket-Protocol: what the app speaks, in preference order. The
    // server's choice is Socket::protocol(), and a server that picks one not
    // offered is refused.
    std::vector<std::string> protocols;

    // Origin, for a server that checks it. Empty sends none.
    std::string origin;

    Tls tls;

    // As for a Request: empty is the system's; credentials may be written in
    // it or in the two fields, and a proxy's 407 is answered with them.
    std::string proxy;
    std::string proxy_user;
    std::string proxy_password;

    int connect_timeout_ms = 15000;

    // A ping every this many milliseconds while the connection is quiet, so
    // a NAT or a proxy does not decide it is dead. 0 sends none.
    int ping_interval_ms = 0;

    // A message larger than this closes the connection (1009, "too big")
    // rather than filling memory.
    size_t max_message = 16u << 20;

    // Send the jar's cookies with the handshake, and keep what it sets.
    bool                          use_cookies = true;
    std::shared_ptr<cookies::Jar> cookie_jar;
};

struct Message
{
    bool        binary = false;
    std::string data;   // UTF-8 text, or the bytes
};

// The close codes worth naming (RFC 6455 7.4.1).
enum CloseCode : int
{
    Normal          = 1000,
    GoingAway       = 1001,
    ProtocolError   = 1002,
    Unsupported     = 1003,
    NoStatus        = 1005,   // never sent; what a close without a code reads as
    Abnormal        = 1006,   // never sent; the connection dropped without a close
    InvalidPayload  = 1007,
    PolicyViolation = 1008,
    TooBig          = 1009,
    InternalError   = 1011
};

struct Impl;

// A copyable handle, like net::Handle -- with one difference: when the last
// copy goes, the connection is closed (1001, going away) and no handler runs
// again. A screen that keeps its Socket in its state closes it by leaving.
class Socket
{
public:
    Socket() = default;

    // Starts connecting: ws:// or wss://. Frame thread.
    static Socket open(const std::string& url, const Options& options = Options());

    bool valid() const { return (bool)o_; }
    explicit operator bool() const { return valid(); }

    // The handlers. Each replaces the one before; set them straight after
    // open(). Frame thread, all of them.
    void on_open(std::function<void(const std::string& protocol)> f);
    void on_message(std::function<void(const Message& m)> f);
    void on_close(std::function<void(int code, const std::string& reason)> f);
    // A failure: the handshake refused, the connection lost. on_close follows
    // it, with 1006 when no close was exchanged.
    void on_error(std::function<void(Error e, const std::string& message)> f);

    // Queue a message. False when the socket is not open (or opening: what is
    // sent while connecting waits and goes the moment it is open).
    bool send_text(std::string utf8);
    bool send_binary(std::string bytes);

    // A ping with up to 125 bytes; the pong is not reported. False on Windows,
    // where WinHTTP keeps the connection alive itself (ping_interval_ms).
    bool ping(std::string payload = std::string());

    // The closing handshake: send a close, wait up to five seconds for the
    // server's, then drop the connection either way. Idempotent.
    void close(int code = Normal, const std::string& reason = std::string());

    State       state() const;
    std::string url() const;
    std::string protocol() const;          // the subprotocol the server chose
    int         handshake_status() const;  // 101, or what refused it (403, 407, ...)
    Headers     handshake_headers() const;
    int64_t     buffered() const;          // bytes queued and not yet written
    int         close_code() const;        // once Closed
    std::string close_reason() const;

private:
    struct Owner;
    std::shared_ptr<Owner> o_;
    Impl*                  impl() const;
};

// How many sockets are not yet Closed, across the app.
int open_count();

} // namespace ws
} // namespace net
} // namespace dil
