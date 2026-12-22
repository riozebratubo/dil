// dil::net::ws, inside: what the portable core (dil_net_ws.cpp) asks of a
// platform's connection, and the frame-level connection over a byte stream
// that Android and the host suite use (dil_net_ws_stream.cpp). Not part of
// the API.
#pragma once

#include "dil/net/dil_net_proxy.h"
#include "dil/net/dil_net_ws.h"

#include <stdint.h>

#include <string>

namespace dil {
namespace net {
namespace ws {
namespace detail {

// Everything the handshake needs, gathered by the core: the URL taken apart,
// the options, and the Cookie the jar would send.
struct Target
{
    std::string url;          // as given: ws://... or wss://...
    Url         u;            // parsed
    bool        secure = false;
    std::string cookie;       // the jar's, for this URL (may be empty)
    Options     options;      // proxy credentials already split out
};

// What arrives.
struct Incoming
{
    enum Kind
    {
        Text,
        Binary,
        Close,   // the peer's close: `code`, `reason`
        Failed   // the connection is gone: `err`, `why`
    };
    Kind        kind = Failed;
    std::string data;
    int         code = 0;
    std::string reason;
    Error       err = Error::Io;
    std::string why;
};

// One open WebSocket. receive() is called on the reader thread only; send(),
// ping() and close() on the writer thread only; abort() from any thread, and
// it breaks a blocked receive() or send() out.
class Conn
{
public:
    virtual ~Conn() = default;

    virtual bool send(bool binary, const std::string& data) = 0;
    virtual bool ping(const std::string& payload) = 0;          // false: unsupported
    virtual bool close(int code, const std::string& reason) = 0;
    virtual void receive(Incoming& in) = 0;
    virtual void abort() = 0;

    std::string protocol;
    Headers     headers;   // the handshake's answer
};

// Why an open failed.
struct OpenError
{
    Error       err = Error::Io;
    std::string why;
    int         status = 0;   // the handshake's HTTP status, when there was one
    Headers     headers;
};

// Something another thread can break out of a blocked open(): the core keeps
// one per socket, the backend sets what to call.
struct Abort
{
    virtual ~Abort() = default;
    // Register (non-null) or clear (null) what abort() should close.
    virtual void set(void* target, void (*fn)(void*)) = 0;
};

// The platform's: connect, handshake, and hand back an open connection, or
// null with `e` filled in. Blocking; on the reader thread.
Conn* open(const Target& t, OpenError& e, Abort& abort);

// Whether the platform's connection can send a ping of the app's: DIL's own
// framing can; WinHTTP offers no way to (it sends its own keep-alives).
bool can_ping();

// The frame-level connection over a stream: the handshake written and read
// here, RFC 6455 framing both ways. What Android's open() is, over its socket
// connector and the system proxy; what the host suite's is, over Winsock.
Conn* open_over_stream(const Target& t, net::detail::h1::Connector& c, const net::detail::h1::Proxy& proxy,
                       OpenError& e, Abort& abort);

//-- the codec, for dil_net_ws_stream.cpp and the tests -----------------------

enum Opcode : uint8_t
{
    Continuation = 0x0,
    OpText       = 0x1,
    OpBinary     = 0x2,
    OpClose      = 0x8,
    OpPing       = 0x9,
    OpPong       = 0xA
};

// One frame from a client: masked with `mask` (four bytes; random when empty).
std::string encode_frame(Opcode op, const std::string& payload, bool fin = true,
                         const std::string& mask = std::string());

// Reads frames from bytes that arrive in any pieces. Server frames are never
// masked; a masked one is a protocol error.
class FrameReader
{
public:
    struct Frame
    {
        bool        fin    = true;
        Opcode      op     = OpText;
        std::string payload;
    };

    // More bytes.
    void add(const uint8_t* data, size_t n) { buf_.append((const char*)data, n); }

    // The next whole frame: 1 got one, 0 need more, -1 bad (`why`; the close
    // code to send is `code`).
    int next(Frame& f, size_t max_payload, int& code, std::string& why);

private:
    std::string buf_;
    size_t      at_ = 0;
};

// Sec-WebSocket-Accept for a Sec-WebSocket-Key.
std::string accept_for(const std::string& key);
std::string sha1(const std::string& bytes);

// Well-formed UTF-8 (no overlong forms, no surrogates, nothing past U+10FFFF).
bool valid_utf8(const std::string& s);

// At most `max` bytes of `s`, cut before a character rather than inside one:
// a close reason cut mid-character is not UTF-8, and a server fails it.
std::string utf8_prefix(const std::string& s, size_t max);

// A code a close frame may carry (RFC 6455 7.4): 1000-1003, 1007-1014, and
// the registered and private 3000-4999. 1005 and 1006 are never sent.
bool valid_close_code(int code);

} // namespace detail
} // namespace ws
} // namespace net
} // namespace dil
