// dil::net::tcp::Socket -- see dil_net_tcp.h. Plain BSD sockets on Android and
// Winsock on Windows; nothing here needs JNI, so it is one translation unit for
// both, as dil_net_udp.cpp is. Linked only by an app that names it.

#include "dil/net/dil_net_tcp.h"

#include "dil/runtime/dil.h"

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
static const int    kSendFlags = 0;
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
// A peer that has gone would otherwise raise SIGPIPE on the next write and
// kill the process.
static const int    kSendFlags = MSG_NOSIGNAL;
#endif

#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace dil {
namespace net {
namespace tcp {

namespace {

std::string error_text(int e)
{
#ifdef _WIN32
    switch (e)
    {
    case WSAECONNREFUSED: return "connection refused";
    case WSAETIMEDOUT:    return "timed out";
    case WSAECONNRESET:   return "connection reset";
    case WSAEHOSTUNREACH: return "host unreachable";
    case WSAENETUNREACH:  return "network unreachable";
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

// Waits for `fd` to be readable (and writable, when `want_write`), up to
// `timeout_ms`. Returns the poll bits that fired, 0 on a timeout, -1 on error.
int wait_fd(sock_t fd, bool want_read, bool want_write, int timeout_ms)
{
#ifdef _WIN32
    WSAPOLLFD pfd = {};
    pfd.fd        = fd;
    pfd.events    = (SHORT)((want_read ? POLLRDNORM : 0) | (want_write ? POLLWRNORM : 0));
    const int r   = ::WSAPoll(&pfd, 1, timeout_ms);
#else
    pollfd pfd  = {};
    pfd.fd      = fd;
    pfd.events  = (short)((want_read ? POLLIN : 0) | (want_write ? POLLOUT : 0));
    const int r = ::poll(&pfd, 1, timeout_ms);
#endif
    if (r < 0)
        return -1;
    return r == 0 ? 0 : (int)pfd.revents;
}

class Impl;

struct Registry
{
    std::mutex                       m;
    std::vector<std::weak_ptr<Impl>> all;
    bool                             hooked = false;
};

// Namespace scope: see the watchdog's Manager -- -fno-threadsafe-statics, and
// a socket may first be made on any thread.
Registry g_registry;

void frame_pump();

struct Event
{
    enum Kind { Connected, Data, Closed, Drained } kind;
    std::string text;
};

// "a.b.c.d:port" or "[v6]:port" for a socket address; "" when it cannot say.
std::string address_text(const sockaddr* sa)
{
    char host[64] = {};
    if (sa->sa_family == AF_INET)
    {
        const sockaddr_in* in = (const sockaddr_in*)sa;
        inet_ntop(AF_INET, (void*)&in->sin_addr, host, sizeof host);
        return std::string(host) + ":" + std::to_string(ntohs(in->sin_port));
    }
    if (sa->sa_family == AF_INET6)
    {
        const sockaddr_in6* in6 = (const sockaddr_in6*)sa;
        inet_ntop(AF_INET6, (void*)&in6->sin6_addr, host, sizeof host);
        return "[" + std::string(host) + "]:" + std::to_string(ntohs(in6->sin6_port));
    }
    return std::string();
}

std::string peer_of(sock_t s)
{
    sockaddr_storage ss = {};
#ifdef _WIN32
    int       len = (int)sizeof ss;
#else
    socklen_t len = sizeof ss;
#endif
    if (::getpeername(s, (sockaddr*)&ss, &len) != 0)
        return std::string();
    return address_text((const sockaddr*)&ss);
}

void set_options(sock_t s, bool no_delay, bool keep_alive)
{
    const int yes = 1;
    if (no_delay)
        ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&yes, sizeof yes);
    if (keep_alive)
        ::setsockopt(s, SOL_SOCKET, SO_KEEPALIVE, (const char*)&yes, sizeof yes);
#ifdef SO_NOSIGPIPE
    // Darwin: MSG_NOSIGNAL is not honoured everywhere the SDK defines it; the socket option is.
    ::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, (const char*)&yes, sizeof yes);
#endif
}

void ensure_winsock()
{
#ifdef _WIN32
    static std::once_flag once;
    std::call_once(once, [] {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
    });
#endif
}

class Impl : public Socket
{
public:
    std::string       host;
    int               port = 0;
    Options           opts;

    std::atomic<sock_t> fd{ kBad };
    std::atomic<bool>   stop{ false };
    std::atomic<bool>   connected{ false };   // the socket thread's view
    std::atomic<bool>   want_drained{ false };   // a send() left bytes behind
    bool                accepted = false;     // a Server's: connected from the start
    std::thread         thread;

    // The name lookup, which no stop flag can interrupt: getaddrinfo() may
    // take a DNS timeout's seconds on a bad network. A close() meanwhile marks
    // it abandoned and lets the thread go instead of joining it -- joining
    // held the frame thread for all of it (review 2026-11-04b) -- and the
    // thread, finding it abandoned, returns without touching this socket,
    // which may be gone by then. Shared, so the thread can still read it.
    struct Lookup
    {
        std::mutex m;
        bool       resolving = false;
        bool       abandoned = false;
    };
    std::shared_ptr<Lookup> lookup = std::make_shared<Lookup>();

    mutable std::mutex  m;                    // guards `events`, `handlers` and `peer_text`
    std::deque<Event>   events;
    Events              handlers;
    State               shown = State::Connecting;   // the frame thread's view
    std::string         peer_text;            // guarded by `m`

    mutable std::mutex  out_m;                // guards `pending` and every write
    std::string         pending;              // what the kernel would not take yet...
    size_t              sent = 0;             // ...from this offset on

    ~Impl() override { close(); }

    State state() const override { return shown; }

    void post(Event::Kind k, std::string text)
    {
        {
            std::lock_guard<std::mutex> lock(m);
            events.push_back(Event{ k, std::move(text) });
        }
        dil::wake_host();
    }

    // Writes what it can of `pending` without blocking. Called with out_m held.
    // False when the socket has failed.
    bool flush_locked()
    {
        const sock_t s = fd.load();
        while (sent < pending.size())
        {
            // What was sent is passed over, not erased: the kernel takes a
            // large write a buffer's worth at a time, and erasing each piece
            // moved the rest along every time. At most 1 GB a call, as send()
            // takes and returns an int.
            const size_t left = pending.size() - sent;
            const int    n    = (int)::send(s, pending.data() + sent,
                                            (int)(left < ((size_t)1 << 30) ? left : (size_t)1 << 30), kSendFlags);
            if (n > 0)
            {
                sent += (size_t)n;
                continue;
            }
            // Refused for now: what was sent goes once it is most of the buffer.
            if (sent > 64 * 1024 && sent * 2 > pending.size())
            {
                pending.erase(0, sent);
                sent = 0;
            }
            return n < 0 && would_block(sock_errno());
        }
        pending.clear();
        sent = 0;
        return true;
    }

    bool send(const std::string& bytes) override
    {
        if (shown != State::Connected || !connected.load() || bytes.empty())
            return false;
        std::lock_guard<std::mutex> lock(out_m);
        const bool queued_already = sent < pending.size();
        pending += bytes;
        // Behind bytes the kernel refused: the socket thread flushes those when
        // it can take more, and these go after them.
        if (queued_already)
            return true;
        const bool ok = flush_locked();
        if (ok && sent < pending.size())
            want_drained = true;
        return ok;
    }

    size_t queued() const override
    {
        std::lock_guard<std::mutex> lock(out_m);
        return pending.size() - sent;
    }

    std::string peer() const override
    {
        std::lock_guard<std::mutex> lock(m);
        return peer_text;
    }

    void set_events(Events ev) override
    {
        std::lock_guard<std::mutex> lock(m);
        if (!stop.load())
            handlers = std::move(ev);
    }

    void close() override
    {
        if (stop.exchange(true))
            return;
        // Only a socket that finished connecting is shut down from here:
        // during connect_now() the thread opens and closes candidates itself,
        // and a shutdown from this thread could land on a number the kernel
        // has already handed to somebody else. Once `connected` is up the
        // thread never closes the descriptor, so it is stable until the join;
        // while connecting, the thread reads `stop` every 50 ms slice anyway.
        if (connected.load())
        {
            const sock_t s = fd.load();
            if (s != kBad)
            {
#ifdef _WIN32
                ::shutdown(s, SD_BOTH);
#else
                ::shutdown(s, SHUT_RDWR);
#endif
            }
        }
        bool let_go = false;
        {
            std::lock_guard<std::mutex> lock(lookup->m);
            if (lookup->resolving)
            {
                lookup->abandoned = true;
                let_go            = true;
            }
        }
        if (thread.joinable())
        {
            if (let_go)
                thread.detach();   // still in getaddrinfo(): it leaves on its own
            else
                thread.join();
        }
        const sock_t left = fd.exchange(kBad);
        if (left != kBad)
            close_sock(left);
        shown = State::Closed;
        std::lock_guard<std::mutex> lock(m);
        events.clear();
        handlers = Events();
    }

    // The socket's own thread: look the name up, connect, then read until it
    // ends or close() says stop.
    void run()
    {
        if (!accepted)
        {
            bool              gone = false;
            const std::string why  = connect_now(gone);
            if (gone)
                return;   // closed during the lookup: this socket may be freed
            if (!why.empty() || stop.load())
            {
                if (!stop.load())
                    post(Event::Closed, why);
                return;
            }
            const std::string p = peer_of(fd.load());
            {
                std::lock_guard<std::mutex> lock(m);
                peer_text = p;
            }
            connected = true;
            post(Event::Connected, std::string());
        }

        std::string buf(65536, '\0');
        const sock_t s = fd.load();
        while (!stop.load())
        {
            bool want_write;
            {
                std::lock_guard<std::mutex> lock(out_m);
                want_write = sent < pending.size();
            }
            const int r = wait_fd(s, true, want_write, 50);
            if (r < 0)
            {
                connected = false;
                post(Event::Closed, error_text(sock_errno()));
                return;
            }
            if (r == 0)
                continue;
            if (want_write)
            {
                bool drained = false;
                {
                    std::lock_guard<std::mutex> lock(out_m);
                    if (!flush_locked())
                    {
                        connected = false;
                        post(Event::Closed, error_text(sock_errno()));
                        return;
                    }
                    drained = sent >= pending.size();
                }
                if (drained && want_drained.exchange(false))
                    post(Event::Drained, std::string());
            }
            const int n = (int)::recv(s, &buf[0], (int)buf.size(), 0);
            if (n > 0)
            {
                post(Event::Data, std::string(buf.data(), (size_t)n));
                continue;
            }
            if (n == 0)
            {
                connected = false;
                if (!stop.load())
                    post(Event::Closed, std::string());
                return;
            }
            const int e = sock_errno();
            if (would_block(e))
                continue;
            connected = false;
            if (!stop.load())
                post(Event::Closed, error_text(e));
            return;
        }
    }

    // "" on success, else why not. `gone`: close() let this thread go while it
    // was looking the name up, and nothing of the socket may be touched.
    std::string connect_now(bool& gone)
    {
        using clock        = std::chrono::steady_clock;
        const auto started = clock::now();
        auto left_ms       = [&]() -> int {
            const long long used =
                std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - started).count();
            return (int)(opts.connect_timeout_ms - used);
        };

        addrinfo hints  = {};
        hints.ai_family   = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        addrinfo* found   = nullptr;
        // Copies: the socket may be freed while the lookup runs.
        const std::string             name      = host;
        const std::string             port_text = std::to_string(port);
        const std::shared_ptr<Lookup> look      = lookup;
        {
            std::lock_guard<std::mutex> lock(look->m);
            if (stop.load())
                return "closed";
            look->resolving = true;
        }
        const int resolved = ::getaddrinfo(name.c_str(), port_text.c_str(), &hints, &found);
        {
            std::lock_guard<std::mutex> lock(look->m);
            look->resolving = false;
            if (look->abandoned)
            {
                if (found)
                    ::freeaddrinfo(found);
                gone = true;
                return "closed";
            }
        }
        if (resolved != 0 || !found)
        {
            if (found)
                ::freeaddrinfo(found);
            return "cannot resolve " + name;
        }

        std::string why = "cannot connect";
        for (addrinfo* ai = found; ai && !stop.load(); ai = ai->ai_next)
        {
#ifdef _WIN32
            // Not inherited: a program the app starts must not hold it open.
            const sock_t s = ::WSASocketW(ai->ai_family, ai->ai_socktype, ai->ai_protocol, nullptr, 0,
                                          WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
#elif defined(SOCK_CLOEXEC)
            const sock_t s = ::socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, ai->ai_protocol);
#else
            const sock_t s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
            if (s != kBad)
                fcntl(s, F_SETFD, FD_CLOEXEC);
#endif
            if (s == kBad)
            {
                why = error_text(sock_errno());
                continue;
            }
            set_nonblocking(s);
#ifdef SO_NOSIGPIPE
            {
                // Darwin: MSG_NOSIGNAL is not honoured everywhere the SDK defines it; the socket option is.
                const int one = 1;
                ::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
            }
#endif
            fd = s;

            int r = ::connect(s, ai->ai_addr, (int)ai->ai_addrlen);
            if (r != 0 && !would_block(sock_errno()))
            {
                why = error_text(sock_errno());
                fd  = kBad;
                close_sock(s);
                continue;
            }
            // Waited in slices, so close() is heard within one.
            bool done = r == 0;
            while (!done && !stop.load())
            {
                const int budget = left_ms();
                if (budget <= 0)
                    break;
#ifdef _WIN32
                // select() rather than WSAPoll here: before Windows 10 2004,
                // WSAPoll never reported a refused connect at all.
                fd_set wr, ex;
                FD_ZERO(&wr);
                FD_ZERO(&ex);
                FD_SET(s, &wr);
                FD_SET(s, &ex);
                const int slice = budget < 50 ? budget : 50;
                timeval tv      = { 0, slice * 1000 };
                const int n     = ::select(0, nullptr, &wr, &ex, &tv);
                if (n > 0)
                    done = true;
#else
                const int slice = budget < 50 ? budget : 50;
                if (wait_fd(s, false, true, slice) != 0)
                    done = true;
#endif
            }
            if (!done)
            {
                why = stop.load() ? std::string("closed") : std::string("timed out");
                fd  = kBad;
                close_sock(s);
                if (left_ms() <= 0)
                    break;
                continue;
            }
            int       err = 0;
#ifdef _WIN32
            int       len = (int)sizeof err;
#else
            socklen_t len = sizeof err;
#endif
            ::getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &len);
            if (err != 0)
            {
                why = error_text(err);
                fd  = kBad;
                close_sock(s);
                continue;
            }
            set_options(s, opts.no_delay, opts.keep_alive);
            ::freeaddrinfo(found);
            return std::string();
        }
        ::freeaddrinfo(found);
        return why;
    }

    // Frame thread.
    void drain()
    {
        for (;;)
        {
            Event  ev;
            Events h;
            {
                std::lock_guard<std::mutex> lock(m);
                if (events.empty() || stop.load())
                    return;
                ev = std::move(events.front());
                events.pop_front();
                h  = handlers;
            }
            // Each may close() this socket; the loop then finds it stopped.
            switch (ev.kind)
            {
            case Event::Connected:
                shown = State::Connected;
                if (h.on_connected)
                    h.on_connected();
                break;
            case Event::Data:
                if (h.on_data)
                    h.on_data(ev.text);
                break;
            case Event::Closed:
                shown = State::Closed;
                if (h.on_closed)
                    h.on_closed(ev.text);
                break;
            case Event::Drained:
                if (h.on_drained)
                    h.on_drained();
                break;
            }
        }
    }
};

void server_pump();

void frame_pump()
{
    server_pump();
    std::vector<std::shared_ptr<Impl>> live;
    {
        Registry&                   r = g_registry;
        std::lock_guard<std::mutex> lock(r.m);
        for (size_t i = 0; i < r.all.size();)
        {
            if (std::shared_ptr<Impl> p = r.all[i].lock())
            {
                live.push_back(std::move(p));
                ++i;
            }
            else
                r.all.erase(r.all.begin() + (long)i);
        }
    }
    for (auto& p : live)
        p->drain();
}

void hook_frame_pump()
{
    Registry&                   r = g_registry;
    std::lock_guard<std::mutex> lock(r.m);
    if (!r.hooked)
    {
        r.hooked = true;
        dil::add_frame_task_hook(&frame_pump);
    }
}

void register_socket(const std::shared_ptr<Impl>& s)
{
    {
        Registry&                   r = g_registry;
        std::lock_guard<std::mutex> lock(r.m);
        r.all.push_back(s);
    }
    hook_frame_pump();
}

// --- Server ------------------------------------------------------------------

class ServerImpl;

struct ServerRegistry
{
    std::mutex                             m;
    std::vector<std::weak_ptr<ServerImpl>> all;
};

ServerRegistry g_servers;

class ServerImpl : public Server
{
public:
    ServerOptions     opts;
    int               bound_port = 0;
    sock_t            fd         = kBad;
    std::atomic<bool> stop{ false };
    std::thread       thread;
    std::function<void(std::shared_ptr<Socket>)> on_accept;   // frame thread only

    std::mutex         m;       // guards `ready`
    std::deque<sock_t> ready;   // accepted, not handed over yet

    ~ServerImpl() override { close(); }

    int port() const override { return bound_port; }
    const std::string& address() const override { return opts.address; }

    void close() override
    {
        if (stop.exchange(true))
            return;
        if (thread.joinable())
            thread.join();
        if (fd != kBad)
        {
            close_sock(fd);
            fd = kBad;
        }
        std::lock_guard<std::mutex> lock(m);
        for (sock_t s : ready)
            close_sock(s);
        ready.clear();
        on_accept = nullptr;
    }

    // The listening thread: accept, waiting in 50 ms slices so close() is heard.
    void run()
    {
        while (!stop.load())
        {
            if (wait_fd(fd, true, false, 50) <= 0)
                continue;
            sockaddr_storage ss = {};
#ifdef _WIN32
            int          len = (int)sizeof ss;
            const sock_t c   = ::accept(fd, (sockaddr*)&ss, &len);
            // Not passed on to a program the app starts (accept() takes no flag).
            if (c != kBad)
                SetHandleInformation((HANDLE)c, HANDLE_FLAG_INHERIT, 0);
#elif defined(__linux__) && defined(SOCK_CLOEXEC)
            socklen_t    len = sizeof ss;
            const sock_t c   = ::accept4(fd, (sockaddr*)&ss, &len, SOCK_CLOEXEC);
#else
            socklen_t    len = sizeof ss;
            const sock_t c   = ::accept(fd, (sockaddr*)&ss, &len);
            if (c != kBad)
                fcntl(c, F_SETFD, FD_CLOEXEC);
#endif
            if (c == kBad)
                continue;
            set_nonblocking(c);
            set_options(c, opts.no_delay, opts.keep_alive);
            {
                std::lock_guard<std::mutex> lock(m);
                ready.push_back(c);
            }
            dil::wake_host();
        }
    }

    // Frame thread: each accepted connection becomes a Socket, goes to
    // on_accept, and only then starts reading -- so the events on_accept sets
    // hear everything.
    void drain()
    {
        for (;;)
        {
            sock_t c;
            {
                std::lock_guard<std::mutex> lock(m);
                if (ready.empty() || stop.load())
                    return;
                c = ready.front();
                ready.pop_front();
            }
            auto s             = std::make_shared<Impl>();
            s->accepted        = true;
            s->opts.no_delay   = opts.no_delay;
            s->opts.keep_alive = opts.keep_alive;
            s->fd              = c;
            s->connected       = true;
            s->shown           = State::Connected;
            s->peer_text       = peer_of(c);
            register_socket(s);
            auto cb = on_accept;   // a copy: on_accept may close this server
            if (cb)
                cb(s);
            if (!s->stop.load())
                s->thread = std::thread([p = s.get()] { p->run(); });
            // `s` going out of scope here closes it, unless on_accept kept it.
        }
    }
};

void server_pump()
{
    std::vector<std::shared_ptr<ServerImpl>> live;
    {
        ServerRegistry&             r = g_servers;
        std::lock_guard<std::mutex> lock(r.m);
        for (size_t i = 0; i < r.all.size();)
        {
            if (std::shared_ptr<ServerImpl> p = r.all[i].lock())
            {
                live.push_back(std::move(p));
                ++i;
            }
            else
                r.all.erase(r.all.begin() + (long)i);
        }
    }
    for (auto& p : live)
        p->drain();
}

} // namespace

std::shared_ptr<Socket> Socket::connect(const std::string& host, int port, const Options& options,
                                        Events events)
{
    ensure_winsock();

    auto s      = std::make_shared<Impl>();
    s->host     = host;
    s->port     = port;
    s->opts     = options;
    s->handlers = std::move(events);
    s->thread   = std::thread([p = s.get()] { p->run(); });
    register_socket(s);
    return s;
}

std::shared_ptr<Server> Server::listen(int port, const ServerOptions& options,
                                       std::function<void(std::shared_ptr<Socket>)> on_accept,
                                       std::string* error)
{
    ensure_winsock();
    auto fail = [&](const std::string& why) -> std::shared_ptr<Server> {
        if (error)
            *error = why;
        return nullptr;
    };
    if (port < 0 || port > 65535)
        return fail("port " + std::to_string(port) + " is out of range");

    sockaddr_in sa = {};
    sa.sin_family  = AF_INET;
    sa.sin_port    = htons((unsigned short)port);
    const std::string& a = options.address;
    if (a.empty() || a == "0.0.0.0")
        sa.sin_addr.s_addr = htonl(INADDR_ANY);
    else if (inet_pton(AF_INET, a.c_str(), &sa.sin_addr) != 1)
        return fail("not an IPv4 address: " + a);

#ifdef _WIN32
    const sock_t fd = ::WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0,
                                   WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
#elif defined(SOCK_CLOEXEC)
    const sock_t fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
#else
    const sock_t fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd != kBad)
        fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif
    if (fd == kBad)
        return fail(error_text(sock_errno()));
    const int yes = 1;
#ifdef _WIN32
    // Windows' SO_REUSEADDR lets another process take the port from under this
    // one; exclusive use is what the other systems give by default.
    ::setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&yes, sizeof yes);
#else
    // A restarted server binds while the last one's connections sit in TIME_WAIT.
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
#endif
    if (::bind(fd, (const sockaddr*)&sa, sizeof sa) != 0)
    {
        const int e = sock_errno();
        close_sock(fd);
#ifdef _WIN32
        if (e == WSAEADDRINUSE || e == WSAEACCES)
#else
        if (e == EADDRINUSE)
#endif
            return fail("port " + std::to_string(port) + " is in use");
        return fail(error_text(e));
    }
    if (::listen(fd, options.backlog > 0 ? options.backlog : 16) != 0)
    {
        const int e = sock_errno();
        close_sock(fd);
        return fail(error_text(e));
    }
    set_nonblocking(fd);

    sockaddr_in got = {};
#ifdef _WIN32
    int       len = (int)sizeof got;
#else
    socklen_t len = sizeof got;
#endif
    ::getsockname(fd, (sockaddr*)&got, &len);

    auto s        = std::make_shared<ServerImpl>();
    s->opts       = options;
    s->bound_port = ntohs(got.sin_port);
    s->fd         = fd;
    s->on_accept  = std::move(on_accept);
    s->thread     = std::thread([p = s.get()] { p->run(); });
    {
        ServerRegistry&             r = g_servers;
        std::lock_guard<std::mutex> lock(r.m);
        r.all.push_back(s);
    }
    hook_frame_pump();
    if (error)
        error->clear();
    return s;
}

} // namespace tcp
} // namespace net
} // namespace dil
