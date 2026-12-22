// dil::net::sock -- blocking sockets, for a thread of the app's own.
//
// dil::net::tcp and dil::net::udp deliver everything on the frame thread, which
// is right for a screen that chats with a device. It is wrong for what moves
// gigabytes or runs where there is no frame at all -- a server's sessions, a
// dil::work task syncing in the background, a headless desktop process. This is
// the other shape: plain calls that block, with timeouts, that the caller makes
// from whatever thread it started.
//
//     std::string err;
//     sock::Listener l = sock::Listener::listen(47800, "", &err);
//     for (;;) {
//         sock::Stream s = l.accept(1000);          // invalid on a timeout
//         if (!s.valid()) { if (l.closed()) break; continue; }
//         std::thread([c = std::move(s)]() mutable {
//             char hdr[12];
//             while (c.read_exact(hdr, sizeof hdr)) { ... c.write_all(reply.data(), reply.size()); }
//         }).detach();
//     }
//
//     sock::Stream c = sock::Stream::connect("192.168.0.10", 47800, 4000, &err);
//
// IPv4 and IPv6 for a Stream's connect (the name is looked up on the calling
// thread); a Listener listens on IPv4 (`address` "" is every interface). A
// Datagram is IPv4, with broadcast, for a LAN discovery.
//
// Thread rules: one thread reads and one writes a Stream at a time (they may be
// different threads). shutdown() and close() may come from any thread and wake
// a read, write or accept blocked on another; the blocked call then fails.
// A Stream, Listener or Datagram is a move-only handle; destroying it closes it.
//
// Plain BSD sockets on Android, Linux and macOS, Winsock on Windows, in one
// translation unit; linked only by an app that names it.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace dil {
namespace net {
namespace sock {

class Stream
{
public:
    Stream();
    ~Stream();
    Stream(Stream&& o) noexcept;
    Stream& operator=(Stream&& o) noexcept;
    Stream(const Stream&)            = delete;
    Stream& operator=(const Stream&) = delete;

    // Connects, waiting up to `timeout_ms` (name lookup not included in the
    // wait: a dotted address needs none). An invalid Stream, `*error` saying
    // why, when it could not.
    static Stream connect(const std::string& host, int port, int timeout_ms, std::string* error = nullptr);

    bool valid() const;

    // How long one read or write may wait for the peer before it fails with
    // "timed out"; 0 waits for ever (the default). Set before the first use.
    void set_timeouts(int read_ms, int write_ms);
    // TCP_NODELAY (on by default) and the kernel's buffer sizes (0 leaves them).
    void set_no_delay(bool on);
    void set_buffers(int send_bytes, int recv_bytes);

    // Exactly `n` bytes, or false: the peer closed (error() is "closed"), the
    // link failed, a timeout passed, or another thread shut it down.
    bool read_exact(void* out, size_t n);
    // What has arrived, up to `n`, waiting for at least one byte: > 0 bytes,
    // 0 when the peer closed cleanly, -1 on an error or a timeout. Asked for
    // 0 bytes it reads nothing and answers 0 at once, the stream left as it is
    // (error() untouched).
    long read_some(void* out, size_t n);
    // All of it, or false.
    bool write_all(const void* data, size_t n);
    bool write_all(const std::string& bytes) { return write_all(bytes.data(), bytes.size()); }

    // Both directions off: a read or write blocked on another thread returns
    // false. The handle stays valid until close() or destruction. Any thread.
    void shutdown();
    // Shuts down and releases the socket. Any thread; safe twice.
    void close();

    // The other end, as a dotted address (or IPv6 text), and its port.
    const std::string& peer_host() const;
    int                peer_port() const;
    // 127.0.0.0/8 or ::1: the peer is this machine (an `adb reverse` arrives so).
    bool               peer_is_loopback() const;

    // Why the last call failed: "closed", "timed out", "shut down", or the
    // system's words.
    std::string error() const;

    struct Impl;

private:
    explicit Stream(std::shared_ptr<Impl> impl);
    friend class Listener;
    std::shared_ptr<Impl> impl_;
};

class Listener
{
public:
    Listener();
    ~Listener();
    Listener(Listener&& o) noexcept;
    Listener& operator=(Listener&& o) noexcept;
    Listener(const Listener&)            = delete;
    Listener& operator=(const Listener&) = delete;

    // Binds and listens. `port` 0 is any free port (local_port() says which);
    // `address` "" is every IPv4 interface, "127.0.0.1" this machine alone.
    // SO_REUSEADDR is set (not on Windows, where it means sharing the port),
    // so a server restarted at once gets its port back.
    static Listener listen(int port, const std::string& address = std::string(), std::string* error = nullptr,
                           int backlog = 16);

    bool valid() const;
    int  local_port() const;

    // The next connection, waiting up to `timeout_ms` (< 0 for ever). An
    // invalid Stream on a timeout, an error, or after close() -- closed()
    // tells the last apart.
    Stream accept(int timeout_ms);

    // Stops listening and wakes an accept() blocked on another thread. Any
    // thread; safe twice.
    void close();
    bool closed() const;

    std::string error() const;

    struct Impl;

private:
    std::shared_ptr<Impl> impl_;
};

// A UDP socket that blocks: a LAN discovery's question and its answers.
class Datagram
{
public:
    Datagram();
    ~Datagram();
    Datagram(Datagram&& o) noexcept;
    Datagram& operator=(Datagram&& o) noexcept;
    Datagram(const Datagram&)            = delete;
    Datagram& operator=(const Datagram&) = delete;

    // `port` 0 is any free port. `broadcast` allows sending to a broadcast
    // address (255.255.255.255 or an interface's own). `reuse` shares the port.
    static Datagram open(int port, bool broadcast, bool reuse = false, std::string* error = nullptr);

    bool valid() const;
    int  local_port() const;

    // `host` a dotted IPv4 address.
    bool send_to(const std::string& host, int port, const std::string& bytes);
    // One datagram, waiting up to `timeout_ms` (< 0 for ever). False on a
    // timeout, an error, or after close().
    bool receive(std::string& bytes, std::string& from_host, int& from_port, int timeout_ms);

    // Any thread; wakes a receive() blocked on another. Safe twice.
    void close();

    std::string error() const;

    struct Impl;

private:
    std::shared_ptr<Impl> impl_;
};

} // namespace sock
} // namespace net
} // namespace dil
