// A WebSocket over a byte stream: the opening handshake written and checked
// here, then RFC 6455 framing both ways -- DIL's own, wherever the platform
// has none to lend (Android), and in the host suite, over Winsock.
//
// The connection comes from net::detail::h1::open(): through the proxy with
// CONNECT when there is one (answering its 407 as a request would), then TLS
// for wss://. What is read past the handshake's answer stays in the h1 reader
// and is the first of the frames.
//
// Pings are answered here, as they arrive; a pong is not reported. A close
// from the server is echoed with its own code, as the RFC says, and a close
// from the app is sent and then the server's awaited by the core.

#include "dil/net/dil_net_ws_backend.h"

#include <string.h>

#include <memory>
#include <mutex>
#include <random>

namespace dil {
namespace net {
namespace ws {
namespace detail {

namespace {

namespace h1 = ::dil::net::detail::h1;

char lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

std::string lowered(std::string s)
{
    for (char& c : s)
        c = lc(c);
    return s;
}

bool has_token(const std::string& list, const char* token)
{
    const std::string l = lowered(list);
    size_t            at = 0;
    while (at <= l.size())
    {
        size_t comma = l.find(',', at);
        if (comma == std::string::npos)
            comma = l.size();
        std::string t = l.substr(at, comma - at);
        while (!t.empty() && t.front() == ' ')
            t.erase(t.begin());
        while (!t.empty() && t.back() == ' ')
            t.pop_back();
        if (t == token)
            return true;
        at = comma + 1;
    }
    return false;
}

std::string random_key()
{
    std::random_device rd;
    std::string        k;
    for (int i = 0; i < 16; ++i)
        k += (char)(rd() & 0xff);
    return base64_encode(k);
}

// A core-side Abort, seen through the Transfer that h1::open() registers its
// stream with.
void set_abort(void* ctx, void* target, void (*fn)(void*)) { ((Abort*)ctx)->set(target, fn); }

void close_stream(void* s) { ((h1::Stream*)s)->close(); }

class StreamConn : public Conn
{
public:
    StreamConn(h1::Stream* s, size_t max_message)
        : s_(s)
        , rd_(*s)
        , max_(max_message)
    {
    }

    ~StreamConn() override { s_->close(); }

    h1::Stream& stream() { return *s_; }
    h1::Reader& reader() { return rd_; }

    bool send(bool binary, const std::string& data) override
    {
        return write(encode_frame(binary ? OpBinary : OpText, data));
    }

    bool ping(const std::string& payload) override
    {
        return write(encode_frame(OpPing, payload.substr(0, 125)));
    }

    bool close(int code, const std::string& reason) override
    {
        {
            std::lock_guard<std::mutex> lock(write_lock_);
            if (sent_close_)
                return true;
            sent_close_ = true;
        }
        std::string payload;
        if (code > 0)
        {
            payload += (char)((code >> 8) & 0xff);
            payload += (char)(code & 0xff);
            payload += utf8_prefix(reason, 123);
        }
        return write_raw(encode_frame(OpClose, payload));
    }

    void abort() override { s_->close(); }

    void receive(Incoming& in) override
    {
        for (;;)
        {
            FrameReader::Frame f;
            int                code = 0;
            std::string        why;
            const int          got = frames_.next(f, max_, code, why);
            if (got < 0)
            {
                fail_with(in, code, why);
                return;
            }
            if (got == 0)
            {
                uint8_t    buf[16384];
                const long n = rd_.raw(buf, sizeof buf);
                if (n <= 0)
                {
                    in.kind = Incoming::Failed;
                    in.err  = n == 0 ? Error::Io : s_->err;
                    in.why  = n == 0 ? "the connection closed without a close frame"
                                     : (s_->why.empty() ? "the connection failed" : s_->why);
                    return;
                }
                frames_.add(buf, (size_t)n);
                continue;
            }

            switch (f.op)
            {
            case OpPing:
                write(encode_frame(OpPong, f.payload));
                continue;
            case OpPong:
                continue;
            case OpClose:
            {
                int         c = NoStatus;
                std::string reason;
                if (f.payload.size() == 1)
                {
                    fail_with(in, ProtocolError, "a close frame one byte long");
                    return;
                }
                if (f.payload.size() >= 2)
                {
                    c      = ((uint8_t)f.payload[0] << 8) | (uint8_t)f.payload[1];
                    reason = f.payload.substr(2);
                    if (!valid_close_code(c))
                    {
                        fail_with(in, ProtocolError, "a close frame with code " + std::to_string(c) +
                                                         ", which no close may carry");
                        return;
                    }
                    if (!valid_utf8(reason))
                    {
                        fail_with(in, InvalidPayload, "a close reason that is not UTF-8");
                        return;
                    }
                }
                // Echo it, as the RFC asks, unless this side closed first.
                close(c == NoStatus ? 0 : c, std::string());
                in.kind   = Incoming::Close;
                in.code   = c;
                in.reason = reason;
                return;
            }
            case OpText:
            case OpBinary:
                if (assembling_)
                {
                    fail_with(in, ProtocolError, "a new message began before the last one ended");
                    return;
                }
                assembling_ = true;
                binary_     = f.op == OpBinary;
                message_    = std::move(f.payload);
                break;
            case Continuation:
                if (!assembling_)
                {
                    fail_with(in, ProtocolError, "a continuation frame with no message to continue");
                    return;
                }
                if (message_.size() + f.payload.size() > max_)
                {
                    fail_with(in, TooBig, "a message over the limit");
                    return;
                }
                message_ += f.payload;
                break;
            }

            if (!f.fin)
                continue;
            assembling_ = false;
            if (!binary_ && !valid_utf8(message_))
            {
                fail_with(in, InvalidPayload, "a text message that is not UTF-8");
                return;
            }
            in.kind = binary_ ? Incoming::Binary : Incoming::Text;
            in.data = std::move(message_);
            message_.clear();
            return;
        }
    }

private:
    std::unique_ptr<h1::Stream> s_;
    h1::Reader                  rd_;
    FrameReader                 frames_;
    size_t                      max_;
    std::mutex                  write_lock_;
    bool                        sent_close_ = false;
    bool                        assembling_ = false;
    bool                        binary_     = false;
    std::string                 message_;

    bool write(const std::string& frame)
    {
        {
            std::lock_guard<std::mutex> lock(write_lock_);
            if (sent_close_)
                return false;   // nothing but the close goes after a close
        }
        return write_raw(frame);
    }

    bool write_raw(const std::string& frame)
    {
        std::lock_guard<std::mutex> lock(write_lock_);
        return s_->write((const uint8_t*)frame.data(), frame.size());
    }

    // A protocol failure: say so to the server with the code, and report it.
    void fail_with(Incoming& in, int code, const std::string& why)
    {
        close(code, std::string());
        in.kind = Incoming::Failed;
        in.err  = Error::Io;
        in.why  = why;
        in.code = code;
    }
};

} // namespace

Conn* open_over_stream(const Target& t, h1::Connector& c, const h1::Proxy& proxy, OpenError& e, Abort& abort)
{
    const Options& o    = t.options;
    const int      port = t.u.port ? t.u.port : (t.secure ? 443 : 80);

    backend::Transfer tr;
    tr.ctx       = &abort;
    tr.abortable = &set_abort;

    Response    tunnel;
    std::string why;
    Error       err = Error::None;
    h1::Stream* s   = h1::open(t.u.host, port, t.secure, o.tls, proxy, o.proxy_user, o.proxy_password,
                               o.connect_timeout_ms, 0, c, tunnel, err, why, &tr);
    if (!s)
    {
        e.status  = tunnel.status;
        e.headers = tunnel.headers;
        e.err     = tunnel.status == 407 ? Error::None : err;
        e.why     = why;
        return nullptr;
    }
    std::unique_ptr<StreamConn> conn(new StreamConn(s, o.max_message));
    abort.set(s, &close_stream);

    // The opening handshake (RFC 6455 4.1).
    const std::string key    = random_key();
    std::string       target = t.u.path.empty() ? "/" : t.u.path;
    if (!t.u.query.empty())
        target += "?" + t.u.query;
    const bool default_port = t.u.port == 0 || t.u.port == (t.secure ? 443 : 80);
    std::string req = "GET " + target + " HTTP/1.1\r\nHost: " + t.u.host +
                      (default_port ? std::string() : ":" + std::to_string(t.u.port)) +
                      "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key +
                      "\r\nSec-WebSocket-Version: 13\r\n";
    if (!o.origin.empty())
        req += "Origin: " + o.origin + "\r\n";
    if (!o.protocols.empty())
    {
        req += "Sec-WebSocket-Protocol: ";
        for (size_t i = 0; i < o.protocols.size(); ++i)
            req += (i ? ", " : "") + o.protocols[i];
        req += "\r\n";
    }
    std::string cookie = o.headers.value("Cookie");
    if (!t.cookie.empty())
        cookie = cookie.empty() ? t.cookie : cookie + "; " + t.cookie;
    if (!cookie.empty())
        req += "Cookie: " + cookie + "\r\n";
    for (const Headers::Entry& h : o.headers)
    {
        const std::string n = lowered(h.name);
        if (n == "host" || n == "upgrade" || n == "connection" || n == "cookie" ||
            n.compare(0, 14, "sec-websocket-") == 0)
            continue;
        req += h.name + ": " + h.value + "\r\n";
    }
    if (!o.headers.has("User-Agent"))
        req += "User-Agent: DIL/1.0\r\n";
    req += "\r\n";

    if (!h1::send_all(conn->stream(), req))
    {
        e.err = conn->stream().err;
        e.why = conn->stream().why.empty() ? "the handshake could not be sent" : conn->stream().why;
        abort.set(nullptr, nullptr);
        return nullptr;
    }

    int         status = 0;
    std::string text;
    Headers     h;
    if (!conn->reader().head(status, text, h, err, why))
    {
        e.err = err;
        e.why = why;
        abort.set(nullptr, nullptr);
        return nullptr;
    }
    e.status  = status;
    e.headers = h;
    abort.set(nullptr, nullptr);

    if (status != 101)
    {
        e.err = Error::Io;
        e.why = "the server answered " + std::to_string(status) + " " + text + " rather than switching to WebSocket";
        return nullptr;
    }
    if (lowered(h.value("Upgrade")) != "websocket" || !has_token(h.value("Connection"), "upgrade"))
    {
        e.err = Error::Io;
        e.why = "the server's 101 did not upgrade to websocket";
        return nullptr;
    }
    if (h.value("Sec-WebSocket-Accept") != accept_for(key))
    {
        e.err = Error::Io;
        e.why = "the server's Sec-WebSocket-Accept is wrong";
        return nullptr;
    }
    if (!h.value("Sec-WebSocket-Extensions").empty())
    {
        e.err = Error::Io;
        e.why = "the server agreed an extension nobody asked for";
        return nullptr;
    }
    const std::string chosen = h.value("Sec-WebSocket-Protocol");
    if (!chosen.empty())
    {
        bool offered = false;
        for (const std::string& p : o.protocols)
            offered = offered || p == chosen;
        if (!offered)
        {
            e.err = Error::Io;
            e.why = "the server chose a subprotocol that was not offered: " + chosen;
            return nullptr;
        }
    }

    conn->protocol = chosen;
    conn->headers  = h;
    return conn.release();
}

} // namespace detail
} // namespace ws
} // namespace net
} // namespace dil
