// dil::net::udp::Socket -- see dil_net_udp.h. Plain BSD sockets on Android and
// Winsock on Windows; nothing here needs JNI, so it is one translation unit for
// both. Linked only by an app that names it.

#include "dil/net/dil_net_udp.h"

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
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
typedef int sock_t;
static const sock_t kBad = -1;
static void         close_sock(sock_t s) { ::close(s); }
#endif

#include <atomic>
#include <deque>
#include <mutex>
#include <thread>

namespace dil {
namespace net {
namespace udp {

namespace {

std::string last_error()
{
#ifdef _WIN32
    return "socket error " + std::to_string(WSAGetLastError());
#else
    return "socket error " + std::to_string(errno);
#endif
}

bool make_addr(const std::string& host, int port, sockaddr_in& a)
{
    a                 = sockaddr_in();
    a.sin_family      = AF_INET;
    a.sin_port        = htons((unsigned short)port);
    return inet_pton(AF_INET, host.c_str(), &a.sin_addr) == 1;
}

class Impl;

// The sockets that are open, for the frame hook. Weak: dropping the last
// reference closes a socket.
struct Registry
{
    std::mutex                 m;
    std::vector<std::weak_ptr<Impl>> all;
    bool                       hooked = false;
};

// Namespace scope: see the watchdog's Manager -- -fno-threadsafe-statics, and
// a socket may first be made on any thread.
Registry g_registry;

Registry& registry() { return g_registry; }

void frame_pump();

class Impl : public Socket
{
public:
    sock_t                 fd = kBad;
    Handler                handler;
    int                    port = 0;
    std::atomic<bool>      stop{ false };
    std::thread            thread;
    std::mutex             m;             // guards `queue`
    std::deque<Datagram>   queue;

    ~Impl() override { close(); }

    int local_port() const override { return port; }

    bool send(const std::string& host, int port_, const std::string& bytes) override
    {
        sockaddr_in to;
        if (fd == kBad || !make_addr(host, port_, to))
            return false;
        const int n = (int)::sendto(fd, bytes.data(), (int)bytes.size(), 0, (const sockaddr*)&to,
                                    (int)sizeof to);
        return n == (int)bytes.size();
    }

    void close() override
    {
        if (stop.exchange(true))
            return;
        if (thread.joinable())
            thread.join();
        if (fd != kBad)
            close_sock(fd);
        fd = kBad;
        std::lock_guard<std::mutex> lock(m);
        queue.clear();
        handler = nullptr;
    }

    void read_loop()
    {
        std::string buf(65536, '\0');
        while (!stop.load())
        {
            // poll() rather than select(): an fd_set holds descriptors below
            // FD_SETSIZE (1024) only, and an app with files, a database and
            // other sockets open can hand this one a higher number -- which
            // FD_SET writes past the set, or bionic's fortify aborts on.
#ifdef _WIN32
            WSAPOLLFD pfd = {};
            pfd.fd        = fd;
            pfd.events    = POLLRDNORM;
            const int r   = ::WSAPoll(&pfd, 1, 50);
#else
            pollfd pfd = {};
            pfd.fd     = fd;
            pfd.events = POLLIN;
            const int r = ::poll(&pfd, 1, 50);
#endif
            if (r <= 0)
                continue;
            sockaddr_in from;
#ifdef _WIN32
            int len = (int)sizeof from;
#else
            socklen_t len = sizeof from;
#endif
            const int n = (int)::recvfrom(fd, &buf[0], (int)buf.size(), 0, (sockaddr*)&from, &len);
            if (n < 0)
                continue;
            Datagram d;
            char     host[64] = {};
            inet_ntop(AF_INET, &from.sin_addr, host, sizeof host);
            d.from_host = host;
            d.from_port = ntohs(from.sin_port);
            d.bytes.assign(buf.data(), (size_t)n);
            {
                std::lock_guard<std::mutex> lock(m);
                if (queue.size() < 256)   // a flood is not kept
                    queue.push_back(std::move(d));
            }
            dil::wake_host();
        }
    }

    // Frame thread.
    void drain()
    {
        for (;;)
        {
            Datagram d;
            Handler  h;
            {
                std::lock_guard<std::mutex> lock(m);
                if (queue.empty() || !handler)
                    return;
                d = std::move(queue.front());
                queue.pop_front();
                h = handler;
            }
            h(d);   // may close() this socket; the loop then finds no handler
        }
    }
};

void frame_pump()
{
    std::vector<std::shared_ptr<Impl>> live;
    {
        Registry&                   r = registry();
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

} // namespace

std::shared_ptr<Socket> Socket::open(const Options& o, Handler on_datagram, std::string* error)
{
    auto fail = [&](const std::string& why) -> std::shared_ptr<Socket> {
        if (error)
            *error = why;
        return nullptr;
    };

#ifdef _WIN32
    static std::once_flag once;
    std::call_once(once, [] {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
    });
#endif

    // Not inherited: a program the app starts must not hold the port open.
#ifdef _WIN32
    sock_t fd = ::WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0,
                             WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
#elif defined(SOCK_CLOEXEC)
    sock_t fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_UDP);
#else
    sock_t fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd != kBad)
        fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif
    if (fd == kBad)
        return fail(last_error());

    const int yes = 1;
#ifdef SO_NOSIGPIPE
    // Darwin: SIGPIPE is turned off per socket (the POSIX audit's Mac column).
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, (const char*)&yes, sizeof yes);
#endif
    if (o.reuse)
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof yes);
    if (o.broadcast)
        ::setsockopt(fd, SOL_SOCKET, SO_BROADCAST, (const char*)&yes, sizeof yes);

    sockaddr_in local;
    if (!make_addr(o.bind_address.empty() ? "0.0.0.0" : o.bind_address, o.bind_port, local))
    {
        close_sock(fd);
        return fail("bad bind address '" + o.bind_address + "'");
    }
    if (::bind(fd, (const sockaddr*)&local, (int)sizeof local) != 0)
    {
        const std::string why = last_error();
        close_sock(fd);
        return fail("bind failed: " + why);
    }

    if (!o.join_group.empty())
    {
        ip_mreq mreq = {};
        if (inet_pton(AF_INET, o.join_group.c_str(), &mreq.imr_multiaddr) != 1 ||
            (!o.join_interface.empty() &&
             inet_pton(AF_INET, o.join_interface.c_str(), &mreq.imr_interface) != 1))
        {
            close_sock(fd);
            return fail("bad multicast address");
        }
        if (o.join_interface.empty())
            mreq.imr_interface.s_addr = htonl(INADDR_ANY);
        if (::setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char*)&mreq, sizeof mreq) != 0)
        {
            const std::string why = last_error();
            close_sock(fd);
            return fail("could not join " + o.join_group + ": " + why);
        }
    }

    sockaddr_in bound;
#ifdef _WIN32
    int blen = (int)sizeof bound;
#else
    socklen_t blen = sizeof bound;
#endif
    ::getsockname(fd, (sockaddr*)&bound, &blen);

    auto s     = std::make_shared<Impl>();
    s->fd      = fd;
    s->port    = ntohs(bound.sin_port);
    s->handler = std::move(on_datagram);
    s->thread  = std::thread([p = s.get()] { p->read_loop(); });

    Registry&                   r = registry();
    std::lock_guard<std::mutex> lock(r.m);
    r.all.push_back(s);
    if (!r.hooked)
    {
        r.hooked = true;
        dil::add_frame_task_hook(&frame_pump);
    }
    return s;
}

} // namespace udp
} // namespace net
} // namespace dil
