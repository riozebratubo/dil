// DILdbg's side of the live inspector -- see dildbg_inspect.h.
#include "dil/debugger/src/dildbg_inspect.h"

#include "dil/runtime/dil_after.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
using sock_t = SOCKET;
static const sock_t kNoSock = INVALID_SOCKET;
static void sock_close(sock_t s) { closesocket(s); }
static void sock_wake(sock_t s) { shutdown(s, SD_BOTH); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using sock_t = int;
static const sock_t kNoSock = -1;
static void sock_close(sock_t s) { close(s); }
static void sock_wake(sock_t s) { shutdown(s, SHUT_RDWR); }
#endif

namespace dildbg {
namespace insp {

namespace {

struct Conn
{
    sock_t                                             s = kNoSock;
    std::mutex                                         send_m;
    int                                                next_id = 1;
    std::map<int, std::function<void(const Json&)>>    waiting;   // frame thread only
    std::function<void(const Json&)>                   event;
    std::function<void()>                              closed;
    std::shared_ptr<std::atomic<bool>>                 alive;     // the reader's, cleared on disconnect
};

Conn& C()
{
    static Conn* c = new Conn;
    return *c;
}

bool send_line(const std::string& line)
{
    Conn& c = C();
    std::lock_guard<std::mutex> l(c.send_m);
    if (c.s == kNoSock)
        return false;
    const std::string out = line + "\n";
    size_t at = 0;
    while (at < out.size())
    {
        const int n = (int)send(c.s, out.data() + at, (int)(out.size() - at), 0);
        if (n <= 0)
            return false;
        at += (size_t)n;
    }
    return true;
}

// On the frame thread: an answer to its request, or an event.
void deliver(const std::string& line)
{
    Conn& c = C();
    Json  j;
    if (!dil::json::parse(line, j) || !j.is_object())
        return;
    if (j.has("ev"))
    {
        if (c.event)
            c.event(j);
        return;
    }
    const int id = (int)j.get("id").to_int();
    auto it = c.waiting.find(id);
    if (it == c.waiting.end())
        return;
    auto done = std::move(it->second);
    c.waiting.erase(it);
    if (done)
        done(j);
}

void dropped()
{
    Conn& c = C();
    std::map<int, std::function<void(const Json&)>> left;
    left.swap(c.waiting);
    Json gone;
    gone.set("ok", false);
    gone.set("error", "not connected");
    for (auto& w : left)
        if (w.second)
            w.second(gone);
    if (c.closed)
        c.closed();
}

// The socket is the reader's to close, never the frame thread's: closed under
// a recv() in flight, its number went straight to the next port's socket on
// Linux and macOS (the lowest free descriptor), and this thread then read --
// and threw away -- the new connection's bytes, its hello answer among them
// (dilc review 2026-11-04h). disconnect() only shuts it down, which wakes the
// recv(); while the number is not closed no other socket can take it.
void reader(sock_t s, std::shared_ptr<std::atomic<bool>> alive)
{
    std::string buf;
    char        chunk[8192];
    for (;;)
    {
        const int n = (int)recv(s, chunk, sizeof chunk, 0);
        if (n <= 0 || !alive->load())
            break;
        buf.append(chunk, (size_t)n);
        size_t nl;
        while ((nl = buf.find('\n')) != std::string::npos)
        {
            std::string line = buf.substr(0, nl);
            buf.erase(0, nl + 1);
            dil::post([line, alive] {
                if (alive->load())
                    deliver(line);
            });
        }
    }
    {
        Conn& c = C();
        std::lock_guard<std::mutex> l(c.send_m);
        if (c.s == s)
            c.s = kNoSock;   // nothing is sent to the number once it is closed
        sock_close(s);
    }
    // `alive` again on the frame thread: a disconnect() and a new connection
    // (connect()'s next port) can come between this post and its turn, and
    // this socket's end must not fail that one's requests.
    if (alive->load())
        dil::post([alive] {
            if (!alive->load())
                return;
            alive->store(false);
            dropped();
        });
}

sock_t open_port(int port)
{
#if defined(_WIN32)
    static bool wsa = false;
    if (!wsa)
    {
        WSADATA d;
        wsa = WSAStartup(MAKEWORD(2, 2), &d) == 0;
    }
#endif
    sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kNoSock)
        return kNoSock;
    sockaddr_in a{};
    a.sin_family      = AF_INET;
    a.sin_port        = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(s, (sockaddr*)&a, sizeof a) != 0)
    {
        sock_close(s);
        return kNoSock;
    }
    return s;
}

// The app connect() wants (its pid), 0 any.
int g_want_pid = 0;

void try_port(int port, int last, std::function<void(bool)> done)
{
    if (port > last)
    {
        done(false);
        return;
    }
    sock_t s = open_port(port);
    if (s == kNoSock)
    {
        try_port(port + 1, last, std::move(done));
        return;
    }
    Conn& c = C();
    {
        std::lock_guard<std::mutex> l(c.send_m);
        c.s = s;
    }
    c.alive = std::make_shared<std::atomic<bool>>(true);
    std::thread(reader, s, c.alive).detach();
    Json hello;
    hello.set("op", "hello");
    // Whichever comes first: the answer, or 2 s of silence -- something else
    // listening on the port that accepts and never says a word kept connect()
    // waiting for ever, and the ports after it untried.
    auto answered = std::make_shared<bool>(false);
    auto alive    = c.alive;
    request(hello, [done, port, last, answered](const Json& r) {
        if (*answered)
            return;
        *answered = true;
        const bool theirs = g_want_pid > 0 && r.get("pid").to_int() != g_want_pid;
        if (r.get("ok").to_bool() && !theirs)
            done(true);
        else
        {
            disconnect();
            try_port(port + 1, last, done);
        }
    });
    dil::after(2000, [done, port, last, answered, alive] {
        if (*answered || !alive->load())
            return;   // answered, or this connection is already gone
        *answered = true;
        disconnect();
        try_port(port + 1, last, done);
    });
}

} // namespace

void connect(int first, std::function<void(bool)> done, int pid)
{
    disconnect();
    g_want_pid = pid;
    try_port(first, first + 9, std::move(done));
}

void disconnect()
{
    Conn& c = C();
    if (c.alive)
        c.alive->store(false);
    {
        std::lock_guard<std::mutex> l(c.send_m);
        if (c.s != kNoSock)
            sock_wake(c.s);   // the reader closes it (see reader())
        c.s = kNoSock;
    }
    c.waiting.clear();
}

bool connected()
{
    Conn& c = C();
    std::lock_guard<std::mutex> l(c.send_m);
    return c.s != kNoSock;
}

void request(Json req, std::function<void(const Json&)> done)
{
    Conn& c  = C();
    const int id = c.next_id++;
    req.set("id", id);
    c.waiting[id] = std::move(done);
    if (!send_line(req.dump()))
    {
        auto d = std::move(c.waiting[id]);
        c.waiting.erase(id);
        Json gone;
        gone.set("ok", false);
        gone.set("error", "not connected");
        if (d)
            d(gone);
    }
}

void on_event(std::function<void(const Json&)> fn) { C().event = std::move(fn); }
void on_closed(std::function<void()> fn) { C().closed = std::move(fn); }

} // namespace insp
} // namespace dildbg
