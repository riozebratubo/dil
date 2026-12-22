// dil::net::tcp -- a client stream socket.
//
// What a protocol of its own needs and HTTP cannot give it: one long-lived
// connection, bytes both ways, told the moment it drops. Optional, like the
// rest of dil::net: an app that names nothing here links none of it.
//
//     tcp::Events ev;
//     ev.on_connected = [] { ... };                        // the link is up
//     ev.on_data      = [](const std::string& bytes) { ... };
//     ev.on_closed    = [](const std::string& why) { ... };  // refused, timed out, dropped
//     auto sock = dil::net::tcp::Socket::connect("127.0.0.1", 47653, {}, ev);
//     sock->send(frame);
//     ...
//     sock->close();                                       // or drop the last reference
//
// Everything an event does runs on the frame thread (through the same
// frame-task hook the rest of dil::net uses); the socket's own thread only
// connects, reads and queues. `on_closed` comes exactly once, whether the
// connect failed or an open link dropped, and never after close().
//
// A socket connects once. Reconnecting -- with whatever backoff the protocol
// wants -- is making another one, which keeps the policy with the app.
//
// The other end of the same thing, for an app that is the server -- a desktop
// companion a phone connects to:
//
//     tcp::ServerOptions so;                               // 127.0.0.1 unless told otherwise
//     std::string err;
//     auto server = tcp::Server::listen(47653, so, [&](std::shared_ptr<tcp::Socket> conn) {
//         tcp::Events ev;
//         ev.on_data   = [c = conn.get()](const std::string& bytes) { ... c->send(reply); };
//         ev.on_closed = [](const std::string& why) { ... };
//         conn->set_events(ev);
//         sessions.push_back(conn);                        // dropped, the connection closes
//     }, &err);
//
// listen() binds before it returns, so a port in use is an error there and
// then, not an event. Each accepted connection is a Socket already Connected
// that reads nothing until on_accept has returned, so the events it sets there
// hear everything the peer sent. A connection on_accept keeps no reference to
// is closed. No socket here is inherited by a program the app starts.
#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>

namespace dil {
namespace net {
namespace tcp {

struct Options
{
    // How long the connect may take, name lookup included. A route that drops
    // packets silently would otherwise leave it connecting for the OS's own
    // minutes.
    int  connect_timeout_ms = 4000;

    // TCP_NODELAY: small writes go out at once rather than waiting up to 40 ms
    // for company. On by default -- a stream an app speaks a protocol over is
    // usually one where a short message is late when it waits.
    bool no_delay   = true;

    // SO_KEEPALIVE.
    bool keep_alive = true;
};

struct Events
{
    std::function<void()>                   on_connected;
    std::function<void(const std::string&)> on_data;     // a chunk, as it arrived
    std::function<void(const std::string&)> on_closed;   // why; "" for the peer closing cleanly

    // Everything send() queued has been taken by the kernel, after a send()
    // that could not hand all of it over at once. For a sender that paces
    // itself by queued() -- one large piece at a time -- this is when the next
    // may go.
    std::function<void()>                   on_drained;
};

enum class State
{
    Connecting,
    Connected,
    Closed,
};

class Socket
{
public:
    // Starts connecting and returns at once; the outcome arrives as an event.
    // `host` is a dotted address or a name, looked up on the socket's thread.
    // Never null.
    static std::shared_ptr<Socket> connect(const std::string& host, int port, const Options& options,
                                           Events events);

    virtual ~Socket() {}

    // As the frame thread last heard it.
    virtual State state() const = 0;

    // Queues the bytes and starts them on their way, in order. False when the
    // socket is not connected. Frame thread.
    virtual bool send(const std::string& bytes) = 0;

    // Shuts the connection and stops the thread; after it returns no event
    // runs again. Safe to call twice; the destructor calls it.
    virtual void close() = 0;

    // Bytes send() accepted that the kernel has not taken yet: 0 when
    // everything has gone. Any thread.
    virtual size_t queued() const = 0;

    // The other end, "address:port" ("[v6]:port" for IPv6); "" until connected.
    virtual std::string peer() const = 0;

    // Replaces the events. Frame thread. What an accepted connection is given
    // in on_accept, and how a client hands its events to an object made later.
    virtual void set_events(Events events) = 0;
};

struct ServerOptions
{
    // The address to listen on: "127.0.0.1" (the default) takes connections
    // from this machine only, "0.0.0.0" or "" from every interface. IPv4.
    std::string address    = "127.0.0.1";
    int         backlog    = 16;
    bool        no_delay   = true;   // for each accepted connection, as Options'
    bool        keep_alive = true;
};

class Server
{
public:
    // Binds and starts listening; null, with `error` saying why, when the
    // address cannot be had (a port another program holds, an address this
    // machine does not have). `port` 0 picks a free one -- see port().
    // `on_accept` runs on the frame thread, once per connection.
    static std::shared_ptr<Server> listen(int port, const ServerOptions& options,
                                          std::function<void(std::shared_ptr<Socket>)> on_accept,
                                          std::string* error = nullptr);

    virtual ~Server() {}

    // The port it listens on.
    virtual int port() const = 0;

    // The address it was asked to listen on, as given.
    virtual const std::string& address() const = 0;

    // Stops listening; no on_accept runs after it returns. Connections already
    // accepted stay open -- they are the app's. Safe to call twice; the
    // destructor calls it.
    virtual void close() = 0;
};

} // namespace tcp
} // namespace net
} // namespace dil
