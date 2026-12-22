// dil::net::sock -- see dil_net_sock.h. Plain BSD sockets on Android, Linux and
// macOS and Winsock on Windows; nothing here needs JNI, so it is one
// translation unit for all of them, as dil_net_tcp.cpp is.
//
// Every wait is a poll() on the one socket, so a timeout is a poll timeout and
// another thread's shutdown() or close() is seen by the waiter: shutdown()
// makes the socket readable and writable (each then fails at once), and the
// `down` flag is checked after each wake. Nothing blocks in recv(), send() or
// accept() themselves: the socket is non-blocking from the start.
//
// A close() from another thread shuts the socket down at once but releases it
// only when no call is still using it (Guarded below): released under a
// blocked recv(), its number could be handed to the next socket or file the
// process opens, and the late recv() would read that one's bytes.
//
// No socket here is inherited by a child process (WSA_FLAG_NO_HANDLE_INHERIT,
// SOCK_CLOEXEC): a program the app starts -- adb, which may start a server of
// its own that outlives everything -- would otherwise hold a Listener's port
// open after the app closed it, accepting connections nobody answers.

#include "dil/net/dil_net_sock.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
typedef SOCKET sock_t;
static const sock_t kBad = INVALID_SOCKET;
static void         close_sock(sock_t s) { closesocket(s); }
static int          sock_errno() { return WSAGetLastError(); }
static bool         would_block(int e) { return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
static bool         interrupted(int) { return false; }
static const int    kSendFlags = 0;
#define DIL_SHUT_BOTH SD_BOTH
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
static const sock_t kBad = -1;
static void         close_sock(sock_t s) { ::close(s); }
static int          sock_errno() { return errno; }
static bool         would_block(int e) { return e == EWOULDBLOCK || e == EAGAIN || e == EINPROGRESS; }
static bool         interrupted(int e) { return e == EINTR; }
// A peer that has gone would otherwise raise SIGPIPE on the next write and
// kill the process.
#ifdef MSG_NOSIGNAL
static const int kSendFlags = MSG_NOSIGNAL;
#else
static const int kSendFlags = 0;
#endif
#define DIL_SHUT_BOTH SHUT_RDWR
#endif

#include <chrono>
#include <cstring>
#include <mutex>

namespace dil {
namespace net {
namespace sock {

namespace {

void winsock_up()
{
#ifdef _WIN32
    static std::once_flag once;
    std::call_once(once, [] {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
    });
#endif
}

std::string error_text(int e)
{
#ifdef _WIN32
    switch (e)
    {
    case WSAECONNREFUSED: return "connection refused";
    case WSAETIMEDOUT:    return "timed out";
    case WSAECONNRESET:   return "connection reset";
    case WSAECONNABORTED: return "connection aborted";
    case WSAEHOSTUNREACH: return "host unreachable";
    case WSAENETUNREACH:  return "network unreachable";
    case WSAEADDRINUSE:   return "address in use";
    case WSAEACCES:       return "permission denied";
    default:              return "socket error " + std::to_string(e);
    }
#else
    return std::strerror(e);
#endif
}

void set_nonblocking(sock_t fd)
{
#ifdef _WIN32
    u_long on = 1;
    ioctlsocket(fd, FIONBIO, &on);
#else
    const int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
#endif
}

// Not passed on to a child process (where socket() and accept() take no
// flag for it).
[[maybe_unused]] void no_inherit(sock_t fd)
{
#ifdef _WIN32
    SetHandleInformation((HANDLE)fd, HANDLE_FLAG_INHERIT, 0);
#else
    fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif
}

// socket(), never inherited: with the flag at creation where there is one, so
// a fork on another thread cannot come in between.
sock_t make_socket(int family, int type, int protocol)
{
#ifdef _WIN32
    return ::WSASocketW(family, type, protocol, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
#elif defined(SOCK_CLOEXEC)
    return ::socket(family, type | SOCK_CLOEXEC, protocol);
#else
    const sock_t fd = ::socket(family, type, protocol);
    if (fd != kBad)
        no_inherit(fd);
    return fd;
#endif
}

sock_t accept_socket(sock_t listener, sockaddr* sa, socklen_t* sl)
{
#if defined(__linux__) && defined(SOCK_CLOEXEC)
    return ::accept4(listener, sa, sl, SOCK_CLOEXEC);
#else
    const sock_t c = ::accept(listener, sa, sl);
    if (c != kBad)
        no_inherit(c);
    return c;
#endif
}

void no_sigpipe(sock_t fd)
{
#ifdef SO_NOSIGPIPE
    // Darwin: SIGPIPE is turned off per socket.
    const int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof yes);
#else
    (void)fd;
#endif
}

// Waits for `fd` to be readable (or writable), up to `timeout_ms` (< 0 for
// ever). 1 ready (or in error: the call that follows says which), 0 timed out,
// -1 poll failed.
int wait_fd(sock_t fd, bool for_write, int timeout_ms)
{
    for (;;)
    {
#ifdef _WIN32
        WSAPOLLFD pfd = {};
        pfd.fd        = fd;
        pfd.events    = (SHORT)(for_write ? POLLWRNORM : POLLRDNORM);
        const int r   = ::WSAPoll(&pfd, 1, timeout_ms);
#else
        pollfd pfd  = {};
        pfd.fd      = fd;
        pfd.events  = (short)(for_write ? POLLOUT : POLLIN);
        const int r = ::poll(&pfd, 1, timeout_ms);
#endif
        if (r < 0 && interrupted(sock_errno()))
            continue;   // a signal; the timeout restarts, which is near enough
        if (r < 0)
            return -1;
        return r == 0 ? 0 : 1;
    }
}

// Waits for a connect() that was left in progress: 1 when it has finished (or
// failed -- SO_ERROR says which), 0 on a timeout, -1 when the wait failed.
// Windows: select() rather than WSAPoll, which before Windows 10 2004 never
// reported a refused connect, so a refusal waited out the whole timeout (an
// hour for none) -- as dil_net_tcp.cpp's connect does.
int wait_connected(sock_t fd, int timeout_ms)
{
#ifdef _WIN32
    fd_set wr, ex;
    FD_ZERO(&wr);
    FD_ZERO(&ex);
    FD_SET(fd, &wr);
    FD_SET(fd, &ex);
    timeval tv = { (long)(timeout_ms / 1000), (long)(timeout_ms % 1000) * 1000 };
    const int n = ::select(0, nullptr, &wr, &ex, &tv);
    return n < 0 ? -1 : n == 0 ? 0 : 1;
#else
    return wait_fd(fd, true, timeout_ms);
#endif
}

std::string host_of(const sockaddr* sa)
{
    char buf[INET6_ADDRSTRLEN] = {};
    if (sa->sa_family == AF_INET)
        inet_ntop(AF_INET, (void*)&((const sockaddr_in*)sa)->sin_addr, buf, sizeof buf);
    else if (sa->sa_family == AF_INET6)
        inet_ntop(AF_INET6, (void*)&((const sockaddr_in6*)sa)->sin6_addr, buf, sizeof buf);
    return buf;
}

int port_of(const sockaddr* sa)
{
    if (sa->sa_family == AF_INET)
        return ntohs(((const sockaddr_in*)sa)->sin_port);
    if (sa->sa_family == AF_INET6)
        return ntohs(((const sockaddr_in6*)sa)->sin6_port);
    return 0;
}

// How long a wait may go without looking at `down`. poll() on Linux, Android
// and macOS returns when another thread shuts the socket down; WSAPoll does
// not, and a close() from another thread only shuts it down while a call is
// using it (Guarded), so on Windows the waits look often.
#ifdef _WIN32
const int kSliceMs = 50;
#else
const int kSliceMs = 250;
#endif

bool is_loopback(const std::string& host)
{
    return host.compare(0, 4, "127.") == 0 || host == "::1" || host.compare(0, 11, "::ffff:127.") == 0;
}

// The socket of a Stream, Listener or Datagram, and how many calls are using
// it. A call takes the number with enter() and gives it back with leave(); a
// release() while one is out shuts the socket down (which wakes the call) and
// leaves the closing to the last leave(). `fd` is only read or written under
// `m`, so another thread's close() is never a data race either.
struct Guarded
{
    std::atomic<bool>  down{ false };
    mutable std::mutex m;   // fd, ops, closing, error
    sock_t             fd      = kBad;
    int                ops     = 0;
    bool               closing = false;
    std::string        error;

    ~Guarded() { release(); }

    void fail(const std::string& why)
    {
        std::lock_guard<std::mutex> hold(m);
        error = why;
    }

    // The socket for one call, or kBad when it is closed or shut down.
    sock_t enter()
    {
        std::lock_guard<std::mutex> hold(m);
        if (fd == kBad || closing || down)
            return kBad;
        ++ops;
        return fd;
    }

    void leave()
    {
        std::lock_guard<std::mutex> hold(m);
        if (--ops == 0 && closing)
        {
            close_sock(fd);
            fd      = kBad;
            closing = false;
        }
    }

    bool open() const
    {
        std::lock_guard<std::mutex> hold(m);
        return fd != kBad && !closing;
    }

    void shut()
    {
        down = true;
        std::lock_guard<std::mutex> hold(m);
        if (fd != kBad && !closing)
            ::shutdown(fd, DIL_SHUT_BOTH);
    }

    void release()
    {
        down = true;
        std::lock_guard<std::mutex> hold(m);
        if (fd == kBad || closing)
            return;
        ::shutdown(fd, DIL_SHUT_BOTH);
        if (ops > 0)
        {
            closing = true;   // the last call out closes it
            return;
        }
        close_sock(fd);
        fd = kBad;
    }
};

// One call's hold on a Guarded socket.
struct Use
{
    Guarded& g;
    sock_t   fd;
    explicit Use(Guarded& g_) : g(g_), fd(g_.enter()) {}
    ~Use()
    {
        if (fd != kBad)
            g.leave();
    }
    Use(const Use&)            = delete;
    Use& operator=(const Use&) = delete;
};

} // namespace

//-----------------------------------------------------------------------------
// Stream
//-----------------------------------------------------------------------------

struct Stream::Impl : Guarded
{
    int         read_ms  = 0;
    int         write_ms = 0;
    std::string peer_host;
    int         peer_port = 0;

    std::string why_unusable()
    {
        std::lock_guard<std::mutex> hold(m);
        return fd == kBad && !down ? "not connected" : "shut down";
    }

    // 1 ready, 0 failed (error set). In slices: a shutdown() from another
    // thread wakes poll() on Linux, but WSAPoll goes on waiting for a peer
    // that may never speak, so `down` is looked at between slices.
    bool wait(sock_t s, bool for_write)
    {
        const int  ms       = for_write ? write_ms : read_ms;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms > 0 ? ms : 0);
        for (;;)
        {
            int slice = kSliceMs;
            if (ms > 0)
            {
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
                                      deadline - std::chrono::steady_clock::now())
                                      .count();
                if (left <= 0)
                {
                    fail("timed out");
                    return false;
                }
                if (left < slice)
                    slice = (int)left;
            }
            const int r = wait_fd(s, for_write, slice);
            if (down)
            {
                fail("shut down");
                return false;
            }
            if (r < 0)
            {
                fail(error_text(sock_errno()));
                return false;
            }
            if (r > 0)
                return true;
        }
    }

    long read_some(void* out, size_t n)
    {
        // Nothing asked: recv() of 0 bytes answers 0, which below is the peer
        // closing -- error() said "closed" on a stream still open (review
        // 2026-11-21 M5).
        if (n == 0)
            return 0;
        Use u(*this);
        if (u.fd == kBad)
        {
            fail(why_unusable());
            return -1;
        }
        for (;;)
        {
            const int  chunk = n > 0x40000000u ? 0x40000000 : (int)n;
            const long r     = (long)::recv(u.fd, (char*)out, chunk, 0);
            if (r > 0)
                return r;
            if (r == 0)
            {
                fail(down ? "shut down" : "closed");
                return 0;
            }
            const int e = sock_errno();
            if (interrupted(e))
                continue;
            if (!would_block(e))
            {
                fail(down ? "shut down" : error_text(e));
                return -1;
            }
            if (!wait(u.fd, false))
                return -1;
        }
    }

    bool write_all(const void* data, size_t n)
    {
        Use u(*this);
        if (u.fd == kBad)
        {
            fail(why_unusable());
            return false;
        }
        const char* p = (const char*)data;
        while (n > 0)
        {
            const int  chunk = n > 0x40000000u ? 0x40000000 : (int)n;
            const long r     = (long)::send(u.fd, p, chunk, kSendFlags);
            if (r > 0)
            {
                p += r;
                n -= (size_t)r;
                continue;
            }
            const int e = sock_errno();
            if (r < 0 && interrupted(e))
                continue;
            if (r < 0 && !would_block(e))
            {
                fail(down ? "shut down" : error_text(e));
                return false;
            }
            if (!wait(u.fd, true))
                return false;
        }
        return true;
    }
};

Stream::Stream() {}
Stream::Stream(std::shared_ptr<Impl> impl) : impl_(std::move(impl)) {}
Stream::~Stream() { close(); }
Stream::Stream(Stream&& o) noexcept : impl_(std::move(o.impl_)) {}
Stream& Stream::operator=(Stream&& o) noexcept
{
    if (this != &o)
    {
        close();
        impl_ = std::move(o.impl_);
    }
    return *this;
}

Stream Stream::connect(const std::string& host, int port, int timeout_ms, std::string* error)
{
    winsock_up();
    auto say = [&](const std::string& why) {
        if (error)
            *error = why;
        return Stream();
    };

    addrinfo hints = {};
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* list    = nullptr;
    const std::string service = std::to_string(port);
    if (::getaddrinfo(host.c_str(), service.c_str(), &hints, &list) != 0 || !list)
        return say("cannot resolve " + host);

    std::string last = "cannot connect to " + host;
    const auto  deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms > 0 ? timeout_ms : 3600000);
    for (addrinfo* a = list; a; a = a->ai_next)
    {
        sock_t fd = make_socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd == kBad)
        {
            last = error_text(sock_errno());
            continue;
        }
        set_nonblocking(fd);
        no_sigpipe(fd);
        int r = ::connect(fd, a->ai_addr, (int)a->ai_addrlen);
        if (r != 0 && would_block(sock_errno()))
        {
            const auto left =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now())
                    .count();
            const int w = wait_connected(fd, left > 0 ? (int)left : 0);
            int       so = 0;
            socklen_t sl = sizeof so;
            if (w == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, (char*)&so, &sl) == 0 && so == 0)
                r = 0;
            else
                last = w == 0 ? "timed out" : error_text(so ? so : sock_errno());
        }
        else if (r != 0)
            last = error_text(sock_errno());
        if (r != 0)
        {
            close_sock(fd);
            continue;
        }

        auto impl       = std::make_shared<Impl>();
        impl->fd        = fd;
        impl->peer_host = host_of(a->ai_addr);
        impl->peer_port = port;
        ::freeaddrinfo(list);
        Stream s(impl);
        s.set_no_delay(true);
        const int yes = 1;
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, (const char*)&yes, sizeof yes);
        return s;
    }
    ::freeaddrinfo(list);
    return say(last);
}

bool Stream::valid() const { return impl_ && impl_->open(); }

void Stream::set_timeouts(int read_ms, int write_ms)
{
    if (!impl_)
        return;
    impl_->read_ms  = read_ms;
    impl_->write_ms = write_ms;
}

void Stream::set_no_delay(bool on)
{
    if (!impl_)
        return;
    Use u(*impl_);
    if (u.fd == kBad)
        return;
    const int v = on ? 1 : 0;
    setsockopt(u.fd, IPPROTO_TCP, TCP_NODELAY, (const char*)&v, sizeof v);
}

void Stream::set_buffers(int send_bytes, int recv_bytes)
{
    if (!impl_)
        return;
    Use u(*impl_);
    if (u.fd == kBad)
        return;
    if (send_bytes > 0)
        setsockopt(u.fd, SOL_SOCKET, SO_SNDBUF, (const char*)&send_bytes, sizeof send_bytes);
    if (recv_bytes > 0)
        setsockopt(u.fd, SOL_SOCKET, SO_RCVBUF, (const char*)&recv_bytes, sizeof recv_bytes);
}

bool Stream::read_exact(void* out, size_t n)
{
    if (!impl_)
        return false;
    char* p = (char*)out;
    while (n > 0)
    {
        const long r = impl_->read_some(p, n);
        if (r <= 0)
            return false;
        p += r;
        n -= (size_t)r;
    }
    return true;
}

long Stream::read_some(void* out, size_t n) { return impl_ ? impl_->read_some(out, n) : -1; }

bool Stream::write_all(const void* data, size_t n) { return impl_ && impl_->write_all(data, n); }

void Stream::shutdown()
{
    if (impl_)
        impl_->shut();
}

void Stream::close()
{
    if (impl_)
        impl_->release();
}

// Made before main, not on first use: a function's own static has no lock in a
// DIL build (-fno-threadsafe-statics), and streams live on worker threads.
const std::string kNoPeer;

const std::string& Stream::peer_host() const
{
    return impl_ ? impl_->peer_host : kNoPeer;
}

int Stream::peer_port() const { return impl_ ? impl_->peer_port : 0; }

bool Stream::peer_is_loopback() const { return impl_ && is_loopback(impl_->peer_host); }

std::string Stream::error() const
{
    if (!impl_)
        return "not connected";
    std::lock_guard<std::mutex> hold(impl_->m);
    return impl_->error;
}

//-----------------------------------------------------------------------------
// Listener
//-----------------------------------------------------------------------------

struct Listener::Impl : Guarded
{
    int port = 0;
};

Listener::Listener() {}
Listener::~Listener() { close(); }
Listener::Listener(Listener&& o) noexcept : impl_(std::move(o.impl_)) {}
Listener& Listener::operator=(Listener&& o) noexcept
{
    if (this != &o)
    {
        close();
        impl_ = std::move(o.impl_);
    }
    return *this;
}

Listener Listener::listen(int port, const std::string& address, std::string* error, int backlog)
{
    winsock_up();
    auto say = [&](const std::string& why) {
        if (error)
            *error = why;
        return Listener();
    };

    sockaddr_in sa = {};
    sa.sin_family  = AF_INET;
    sa.sin_port    = htons((unsigned short)port);
    if (address.empty())
        sa.sin_addr.s_addr = htonl(INADDR_ANY);
    else if (inet_pton(AF_INET, address.c_str(), &sa.sin_addr) != 1)
        return say("not an IPv4 address: " + address);

    sock_t fd = make_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == kBad)
        return say(error_text(sock_errno()));
#ifdef _WIN32
    // Windows' SO_REUSEADDR lets a second process take the port; exclusive is
    // what a server wants there.
    const BOOL excl = TRUE;
    setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&excl, sizeof excl);
#else
    const int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
#endif
    if (::bind(fd, (const sockaddr*)&sa, sizeof sa) != 0 || ::listen(fd, backlog > 0 ? backlog : 16) != 0)
    {
        const std::string why = error_text(sock_errno());
        close_sock(fd);
        return say(why);
    }
    set_nonblocking(fd);

    sockaddr_in got = {};
    socklen_t   gl  = sizeof got;
    getsockname(fd, (sockaddr*)&got, &gl);

    Listener l;
    l.impl_       = std::make_shared<Impl>();
    l.impl_->fd   = fd;
    l.impl_->port = ntohs(got.sin_port);
    return l;
}

bool Listener::valid() const { return impl_ && impl_->open(); }
int  Listener::local_port() const { return impl_ ? impl_->port : 0; }
bool Listener::closed() const { return !impl_ || impl_->down; }

Stream Listener::accept(int timeout_ms)
{
    if (!impl_)
        return Stream();
    Use u(*impl_);
    if (u.fd == kBad)
        return Stream();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    for (;;)
    {
        if (impl_->down)
            return Stream();
        sockaddr_storage ss = {};
        socklen_t        sl = sizeof ss;
        sock_t           c  = accept_socket(u.fd, (sockaddr*)&ss, &sl);
        if (c != kBad)
        {
            set_nonblocking(c);
            no_sigpipe(c);
            auto impl       = std::make_shared<Stream::Impl>();
            impl->fd        = c;
            impl->peer_host = host_of((const sockaddr*)&ss);
            impl->peer_port = port_of((const sockaddr*)&ss);
            Stream s(impl);
            s.set_no_delay(true);
            const int yes = 1;
            setsockopt(c, SOL_SOCKET, SO_KEEPALIVE, (const char*)&yes, sizeof yes);
            return s;
        }
        const int e = sock_errno();
        if (!would_block(e) && !interrupted(e))
        {
            impl_->fail(impl_->down ? "closed" : error_text(e));
            return Stream();
        }
        // In slices, so a close() on a platform whose poll() a shutdown does
        // not wake is still seen soon.
        int slice = kSliceMs;
        if (timeout_ms >= 0)
        {
            const auto left =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now())
                    .count();
            if (left <= 0)
                return Stream();
            if (left < slice)
                slice = (int)left;
        }
        if (wait_fd(u.fd, false, slice) < 0 && !impl_->down)
        {
            impl_->fail(error_text(sock_errno()));
            return Stream();
        }
    }
}

void Listener::close()
{
    if (impl_)
        impl_->release();
}

std::string Listener::error() const
{
    if (!impl_)
        return "not listening";
    std::lock_guard<std::mutex> hold(impl_->m);
    return impl_->error;
}

//-----------------------------------------------------------------------------
// Datagram
//-----------------------------------------------------------------------------

struct Datagram::Impl : Guarded
{
    int port = 0;
};

Datagram::Datagram() {}
Datagram::~Datagram() { close(); }
Datagram::Datagram(Datagram&& o) noexcept : impl_(std::move(o.impl_)) {}
Datagram& Datagram::operator=(Datagram&& o) noexcept
{
    if (this != &o)
    {
        close();
        impl_ = std::move(o.impl_);
    }
    return *this;
}

Datagram Datagram::open(int port, bool broadcast, bool reuse, std::string* error)
{
    winsock_up();
    auto say = [&](const std::string& why) {
        if (error)
            *error = why;
        return Datagram();
    };
    sock_t fd = make_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd == kBad)
        return say(error_text(sock_errno()));
    const int yes = 1;
    if (broadcast)
        setsockopt(fd, SOL_SOCKET, SO_BROADCAST, (const char*)&yes, sizeof yes);
    if (reuse)
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof yes);
    sockaddr_in sa     = {};
    sa.sin_family      = AF_INET;
    sa.sin_port        = htons((unsigned short)port);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(fd, (const sockaddr*)&sa, sizeof sa) != 0)
    {
        const std::string why = error_text(sock_errno());
        close_sock(fd);
        return say(why);
    }
    set_nonblocking(fd);
    sockaddr_in got = {};
    socklen_t   gl  = sizeof got;
    getsockname(fd, (sockaddr*)&got, &gl);

    Datagram d;
    d.impl_       = std::make_shared<Impl>();
    d.impl_->fd   = fd;
    d.impl_->port = ntohs(got.sin_port);
    return d;
}

bool Datagram::valid() const { return impl_ && impl_->open(); }
int  Datagram::local_port() const { return impl_ ? impl_->port : 0; }

bool Datagram::send_to(const std::string& host, int port, const std::string& bytes)
{
    if (!impl_)
        return false;
    Use u(*impl_);
    if (u.fd == kBad)
        return false;
    sockaddr_in sa = {};
    sa.sin_family  = AF_INET;
    sa.sin_port    = htons((unsigned short)port);
    if (inet_pton(AF_INET, host.c_str(), &sa.sin_addr) != 1)
    {
        impl_->fail("not an IPv4 address: " + host);
        return false;
    }
    const long r = (long)::sendto(u.fd, bytes.data(), (int)bytes.size(), kSendFlags, (const sockaddr*)&sa,
                                  sizeof sa);
    if (r < 0)
    {
        impl_->fail(error_text(sock_errno()));
        return false;
    }
    return true;
}

bool Datagram::receive(std::string& bytes, std::string& from_host, int& from_port, int timeout_ms)
{
    if (!impl_)
        return false;
    Use u(*impl_);
    if (u.fd == kBad)
        return false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    char       buf[65536];
    for (;;)
    {
        if (impl_->down)
            return false;
        sockaddr_in from = {};
        socklen_t   fl   = sizeof from;
        const long  r    = (long)::recvfrom(u.fd, buf, sizeof buf, 0, (sockaddr*)&from, &fl);
        if (r >= 0)
        {
            bytes.assign(buf, (size_t)r);
            from_host = host_of((const sockaddr*)&from);
            from_port = ntohs(from.sin_port);
            return true;
        }
        const int e = sock_errno();
#ifdef _WIN32
        // A port-unreachable answer to an earlier send surfaces as a reset on
        // the next receive; it says nothing about this socket.
        if (e == WSAECONNRESET)
            continue;
#endif
        if (!would_block(e) && !interrupted(e))
        {
            impl_->fail(error_text(e));
            return false;
        }
        int slice = kSliceMs;
        if (timeout_ms >= 0)
        {
            const auto left =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now())
                    .count();
            if (left <= 0)
                return false;
            if (left < slice)
                slice = (int)left;
        }
        if (wait_fd(u.fd, false, slice) < 0 && !impl_->down)
        {
            impl_->fail(error_text(sock_errno()));
            return false;
        }
    }
}

void Datagram::close()
{
    if (impl_)
        impl_->release();
}

std::string Datagram::error() const
{
    if (!impl_)
        return "not open";
    std::lock_guard<std::mutex> hold(impl_->m);
    return impl_->error;
}

} // namespace sock
} // namespace net
} // namespace dil
