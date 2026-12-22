// dil::net::ws -- the portable half: the handle, the threads, the close
// handshake's clock, and the frame thread's end of every event.
//
// Two threads per socket, made at open() and gone when it closes. The reader
// opens the connection (the platform's detail::open()) and then blocks in
// receive(), turning each message into an event; the writer takes what the
// app queued and puts it on the wire in order, sends the pings, and watches
// two clocks: the handshake's (connect_timeout_ms, then the connection is
// broken off) and the close's (five seconds for the server's close after
// ours, then likewise).
//
// Every event goes through one queue to the frame thread, drained by a
// frame-task hook installed on the first open(), and handed to the socket's
// handlers there, in order -- the same rule as every other dil::net callback.
//
// Its own translation unit: an app that never names ws:: links none of it,
// and the platform's connection is another again (dil_net_ws_android.cpp over
// dil_net_ws_stream.cpp's framing, dil_net_ws_win32.cpp over WinHTTP).

#include "dil/net/dil_net_ws.h"
#include "dil/net/dil_net_ws_backend.h"

#include "dil/runtime/dil.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace dil {
namespace net {
namespace ws {

using detail::Conn;
using detail::Incoming;

const char* state_name(State s)
{
    switch (s)
    {
    case State::Connecting: return "connecting";
    case State::Open:       return "open";
    case State::Closing:    return "closing";
    case State::Closed:     return "closed";
    }
    return "?";
}

namespace {

using Clock = std::chrono::steady_clock;

std::atomic<int> g_open{ 0 };

// What another thread may break out of a blocked open(), under one lock.
// `fired` is atomic besides: the writer and the reader look at it under the
// socket's own lock, not this one.
struct AbortSlot : detail::Abort
{
    std::mutex m;
    void*      target  = nullptr;
    void (*fn)(void*)  = nullptr;
    std::atomic<bool> fired{ false };

    void set(void* t, void (*f)(void*)) override
    {
        std::lock_guard<std::mutex> lock(m);
        target = t;
        fn     = f;
        if (fired && t && f)
            f(t);   // too late to be let in: break it at once
    }

    void fire()
    {
        std::lock_guard<std::mutex> lock(m);
        fired = true;
        if (target && fn)
            fn(target);
    }
};

struct Outgoing
{
    enum Kind
    {
        Text,
        Binary,
        Ping,
        Close
    };
    Kind        kind = Text;
    std::string data;
    int         code = 0;
};

} // namespace

struct Impl
{
    std::mutex              m;
    std::condition_variable wake;   // the writer's

    // Facts, readable from the frame thread at any moment.
    State       state  = State::Connecting;
    std::string url;
    std::string protocol;
    int         status = 0;
    Headers     headers;
    int         close_code = Abnormal;
    std::string close_reason;
    int64_t     queued_bytes = 0;

    detail::Target target;
    Conn*          conn = nullptr;   // the reader's; set once open
    AbortSlot      abort;

    std::deque<Outgoing> out;
    bool                 close_asked  = false;   // the app called close()
    bool                 close_sent   = false;
    Clock::time_point    close_by;
    Clock::time_point    open_by;
    bool                 reader_done = false;
    bool                 counted     = true;     // in g_open

    // The frame thread's: the handlers, and whether anyone still holds the
    // socket (no handler runs once nobody does).
    std::function<void(const std::string&)>          on_open;
    std::function<void(const Message&)>              on_message;
    std::function<void(int, const std::string&)>     on_close;
    std::function<void(Error, const std::string&)>   on_error;
    bool                                             detached = false;

    void closed_now()
    {
        // With the lock held.
        if (state != State::Closed)
        {
            state = State::Closed;
            if (counted)
            {
                counted = false;
                g_open.fetch_sub(1);
            }
        }
    }
};

namespace {

//-----------------------------------------------------------------------------
// Events to the frame thread
//-----------------------------------------------------------------------------

struct Event
{
    enum Kind
    {
        Opened,
        Got,
        Failed,
        Closed
    };
    std::shared_ptr<Impl> s;
    Kind                  kind = Got;
    Message               msg;
    int                   code = 0;
    std::string           text;
    Error                 err = Error::None;
};

std::mutex         g_events_lock;
std::deque<Event>  g_events;
bool               g_hooked = false;

void post(Event e)
{
    {
        std::lock_guard<std::mutex> lock(g_events_lock);
        g_events.push_back(std::move(e));
    }
    dil::wake_host();
}

void pump()
{
    std::deque<Event> now;
    {
        std::lock_guard<std::mutex> lock(g_events_lock);
        now.swap(g_events);
    }
    for (Event& e : now)
    {
        Impl& s = *e.s;
        if (s.detached)
            continue;
        // Each called through a copy, as tcp's and udp's are: a handler that
        // sets its own again (sock.on_message(next)) would otherwise destroy
        // the function it is running in (review 2026-11-04b).
        switch (e.kind)
        {
        case Event::Opened:
            if (auto f = s.on_open)
                f(e.text);
            break;
        case Event::Got:
            if (auto f = s.on_message)
                f(e.msg);
            break;
        case Event::Failed:
            if (auto f = s.on_error)
                f(e.err, e.text);
            break;
        case Event::Closed:
            if (auto f = s.on_close)
                f(e.code, e.text);
            break;
        }
    }
}

//-----------------------------------------------------------------------------
// The threads
//-----------------------------------------------------------------------------

void reader(std::shared_ptr<Impl> s)
{
    detail::OpenError e;
    Conn*             conn = detail::open(s->target, e, s->abort);

    if (!conn)
    {
        bool        by_app;
        int         code;
        std::string reason;
        {
            std::lock_guard<std::mutex> lock(s->m);
            s->status  = e.status;
            s->headers = e.headers;
            by_app     = s->close_asked;
            code       = by_app ? s->close_code : (int)Abnormal;
            reason     = by_app ? s->close_reason : std::string();
            s->closed_now();
            s->reader_done = true;
        }
        s->wake.notify_all();
        if (!by_app)
        {
            Event f;
            f.s    = s;
            f.kind = Event::Failed;
            f.err  = e.status == 407 ? Error::None : e.err;
            f.text = e.why;
            post(std::move(f));
        }
        Event c;
        c.s    = s;
        c.kind = Event::Closed;
        c.code = code;
        c.text = reason;
        post(std::move(c));
        return;
    }

    if (s->target.options.use_cookies)
    {
        std::string http = s->target.url;
        http.replace(0, s->target.secure ? 3 : 2, s->target.secure ? "https" : "http");
        net::detail::store_cookies(http, conn->headers, s->target.options.cookie_jar.get());
    }

    {
        std::lock_guard<std::mutex> lock(s->m);
        s->conn     = conn;
        s->protocol = conn->protocol;
        s->headers  = conn->headers;
        s->status   = 101;
        if (s->state == State::Connecting)
            s->state = State::Open;
    }
    s->wake.notify_all();
    {
        Event o;
        o.s    = s;
        o.kind = Event::Opened;
        o.text = conn->protocol;
        post(std::move(o));
    }

    for (;;)
    {
        Incoming in;
        conn->receive(in);
        if (in.kind == Incoming::Text || in.kind == Incoming::Binary)
        {
            Event g;
            g.s          = s;
            g.kind       = Event::Got;
            g.msg.binary = in.kind == Incoming::Binary;
            g.msg.data   = std::move(in.data);
            post(std::move(g));
            continue;
        }

        int         code;
        std::string reason;
        bool        report_error = false;
        {
            std::lock_guard<std::mutex> lock(s->m);
            if (in.kind == Incoming::Close)
            {
                code   = in.code;
                reason = in.reason;
            }
            else
            {
                // Gone without a close: after ours, the server's answer never
                // came (the clock broke it off), which is still a close; else
                // a failure.
                code         = in.code ? in.code : (int)Abnormal;
                report_error = !(s->close_sent && s->abort.fired);
            }
            s->close_code   = code;
            s->close_reason = reason;
            s->closed_now();
            s->reader_done = true;
        }
        s->wake.notify_all();
        if (report_error)
        {
            Event f;
            f.s    = s;
            f.kind = Event::Failed;
            f.err  = in.err;
            f.text = in.why;
            post(std::move(f));
        }
        Event c;
        c.s    = s;
        c.kind = Event::Closed;
        c.code = code;
        c.text = reason;
        post(std::move(c));
        break;
    }
}

void writer(std::shared_ptr<Impl> s)
{
    const int         ping_ms   = s->target.options.ping_interval_ms;
    Clock::time_point last_sent = Clock::now();

    std::unique_lock<std::mutex> lock(s->m);
    for (;;)
    {
        if (s->reader_done)
            break;

        // The handshake's clock.
        if (s->state == State::Connecting && !s->conn && Clock::now() >= s->open_by)
        {
            lock.unlock();
            s->abort.fire();
            lock.lock();
            s->wake.wait_for(lock, std::chrono::milliseconds(50));
            continue;
        }

        // Asked to close before it was open: break the connect off.
        if (s->close_asked && !s->conn)
        {
            lock.unlock();
            s->abort.fire();
            lock.lock();
            s->wake.wait_for(lock, std::chrono::milliseconds(50));
            continue;
        }

        // The close's clock: the server had its five seconds.
        if (s->close_sent && Clock::now() >= s->close_by)
        {
            Conn* c = s->conn;
            s->abort.fired = true;   // what follows is ours, not a failure
            lock.unlock();
            if (c)
                c->abort();
            lock.lock();
            s->wake.wait_for(lock, std::chrono::milliseconds(50));
            continue;
        }

        if (s->conn && !s->out.empty() && !s->close_sent)
        {
            Outgoing o = std::move(s->out.front());
            s->out.pop_front();
            if (o.kind != Outgoing::Close)   // a Close's reason was never counted in
                s->queued_bytes -= (int64_t)o.data.size();
            Conn* c = s->conn;
            if (o.kind == Outgoing::Close)
            {
                s->close_sent = true;
                s->close_by   = Clock::now() + std::chrono::seconds(5);
                if (s->state == State::Open)
                    s->state = State::Closing;
            }
            lock.unlock();
            bool ok = true;
            switch (o.kind)
            {
            case Outgoing::Text:   ok = c->send(false, o.data); break;
            case Outgoing::Binary: ok = c->send(true, o.data); break;
            case Outgoing::Ping:   ok = c->ping(o.data); break;
            case Outgoing::Close:  ok = c->close(o.code, o.data); break;
            }
            last_sent = Clock::now();
            lock.lock();
            if (!ok && o.kind != Outgoing::Ping)
            {
                // The connection is going; the reader will say how.
                Conn* dead = s->conn;
                lock.unlock();
                if (dead)
                    dead->abort();
                lock.lock();
            }
            continue;
        }

        // Quiet: a keep-alive ping when it is due.
        if (ping_ms > 0 && s->conn && s->state == State::Open &&
            Clock::now() - last_sent >= std::chrono::milliseconds(ping_ms))
        {
            Conn* c = s->conn;
            lock.unlock();
            c->ping(std::string());
            last_sent = Clock::now();
            lock.lock();
            continue;
        }

        // Nothing to do: asleep until the next clock that can run out -- the
        // handshake's, the close's, the next ping -- or until woken. Every
        // change the loop above looks at is made under `m` and followed by a
        // notify (queue(), close(), ~Owner, the reader's open, its end), so no
        // wake is missed. It woke ten times a second for as long as a socket
        // was open, on a phone too (review 2026-11-21d).
        bool              timed = false;
        Clock::time_point until{};
        const auto        sooner = [&](Clock::time_point t) {
            if (!timed || t < until)
                until = t;
            timed = true;
        };
        if (s->state == State::Connecting && !s->conn)
            sooner(s->open_by);
        if (s->close_sent)
            sooner(s->close_by);
        if (ping_ms > 0 && s->conn && s->state == State::Open)
            sooner(last_sent + std::chrono::milliseconds(ping_ms));
        if (timed)
            s->wake.wait_until(lock, until);
        else
            s->wake.wait(lock);
    }

    // Both threads are done with the connection now: the reader stopped
    // receiving, and nothing more will be written.
    Conn* c = s->conn;
    s->conn = nullptr;
    lock.unlock();
    delete c;
}

void install_pump()
{
    if (g_hooked)
        return;
    g_hooked = true;
    dil::add_frame_task_hook(&pump);
}

bool queue(Impl* s, Outgoing o)
{
    if (!s)
        return false;
    {
        std::lock_guard<std::mutex> lock(s->m);
        if (s->close_asked || (s->state != State::Open && s->state != State::Connecting))
            return false;
        s->queued_bytes += (int64_t)o.data.size();
        s->out.push_back(std::move(o));
    }
    s->wake.notify_all();
    return true;
}

} // namespace

//-----------------------------------------------------------------------------
// The handle
//-----------------------------------------------------------------------------

// What the app's copies share. When the last goes, the socket closes and its
// handlers are forgotten; the threads keep the Impl for as long as they need.
struct Socket::Owner
{
    std::shared_ptr<Impl> s;
    ~Owner()
    {
        s->detached = true;
        std::lock_guard<std::mutex> lock(s->m);
        if (!s->close_asked && s->state != State::Closed)
        {
            s->close_asked  = true;
            s->close_code   = GoingAway;
            Outgoing o;
            o.kind = Outgoing::Close;
            o.code = GoingAway;
            s->out.push_back(o);
        }
        s->wake.notify_all();
    }
};

Impl* Socket::impl() const { return o_ ? o_->s.get() : nullptr; }

Socket Socket::open(const std::string& url, const Options& options)
{
    install_pump();

    std::shared_ptr<Impl> s = std::make_shared<Impl>();
    s->url                  = url;
    s->target.url           = url;
    s->target.options       = options;
    s->open_by = Clock::now() + std::chrono::milliseconds(options.connect_timeout_ms > 0 ? options.connect_timeout_ms
                                                                                          : 15000);
    g_open.fetch_add(1);

    Socket out;
    out.o_.reset(new Owner());
    out.o_->s = s;

    // What the handshake will need, worked out here, on the frame thread.
    Url&        u  = s->target.u;
    const bool  ok = Url::parse(url, u) && (u.scheme == "ws" || u.scheme == "wss");
    s->target.secure = u.scheme == "wss";
    // As a request's (perform_hops): a space or UTF-8 in the path went onto the
    // handshake's request line raw ("GET /a b HTTP/1.1"). The backends that take
    // the URL whole (curl, Android) get it escaped too.
    if (ok && net::detail::escape_wire(u))
        s->target.url = u.str();

    // Refused before any thread starts: Failed, then Closed, on the next frame.
    auto refuse = [&](Error err, const std::string& why) {
        std::lock_guard<std::mutex> lock(s->m);
        s->closed_now();
        s->reader_done = true;
        Event f;
        f.s    = s;
        f.kind = Event::Failed;
        f.err  = err;
        f.text = why;
        post(std::move(f));
        Event c;
        c.s    = s;
        c.kind = Event::Closed;
        c.code = Abnormal;
        post(std::move(c));
    };
    if (!ok)
    {
        refuse(Error::BadUrl, "not a ws:// or wss:// URL: " + url);
        return out;
    }
    if (!s->target.secure && !options.tls.allow_cleartext)
    {
        // The same rule as a request: plain text is asked for, not assumed.
        refuse(Error::Unsupported, "plain ws:// is off; set tls.allow_cleartext for " + u.host);
        return out;
    }

    // Nothing the app hands over may break the handshake's head apart: a line
    // break in a value would start a header of its own. The same rule a
    // request is held to (perform_hops), for every backend alike. A
    // subprotocol is a token (RFC 6455 4.1), so it is checked as a name.
    for (const Headers::Entry& h : options.headers)
        if (!net::detail::header_fits(h.name, h.value))
        {
            refuse(Error::Unsupported, "the header \"" + h.name.substr(0, 60) +
                                           "\" has a line break or a character no header may carry");
            return out;
        }
    if (!net::detail::header_fits("Origin", options.origin))
    {
        refuse(Error::Unsupported, "the origin has a line break or a control character");
        return out;
    }
    for (const std::string& p : options.protocols)
        if (!net::detail::header_fits(p, std::string()))
        {
            refuse(Error::Unsupported, "the subprotocol \"" + p.substr(0, 60) + "\" is not a token");
            return out;
        }

    // Proxy credentials: split out of the proxy string, or the stored ones.
    {
        Request probe;
        probe.proxy          = options.proxy;
        probe.proxy_user     = options.proxy_user;
        probe.proxy_password = options.proxy_password;
        net::detail::fill_proxy_credentials(probe);
        s->target.options.proxy          = probe.proxy;
        s->target.options.proxy_user     = probe.proxy_user;
        s->target.options.proxy_password = probe.proxy_password;
    }

    if (options.use_cookies)
    {
        Headers           h;
        const std::string http = (s->target.secure ? "https" : "http") + url.substr(s->target.secure ? 3 : 2);
        net::detail::apply_cookies(http, h, options.cookie_jar.get());
        s->target.cookie = h.value("Cookie");
    }

    std::thread(reader, s).detach();
    std::thread(writer, s).detach();
    return out;
}

void Socket::on_open(std::function<void(const std::string&)> f)
{
    if (Impl* s = impl())
        s->on_open = std::move(f);
}

void Socket::on_message(std::function<void(const Message&)> f)
{
    if (Impl* s = impl())
        s->on_message = std::move(f);
}

void Socket::on_close(std::function<void(int, const std::string&)> f)
{
    if (Impl* s = impl())
        s->on_close = std::move(f);
}

void Socket::on_error(std::function<void(Error, const std::string&)> f)
{
    if (Impl* s = impl())
        s->on_error = std::move(f);
}

bool Socket::send_text(std::string utf8)
{
    Outgoing o;
    o.kind = Outgoing::Text;
    o.data = std::move(utf8);
    return queue(impl(), std::move(o));
}

bool Socket::send_binary(std::string bytes)
{
    Outgoing o;
    o.kind = Outgoing::Binary;
    o.data = std::move(bytes);
    return queue(impl(), std::move(o));
}

bool Socket::ping(std::string payload)
{
    // WinHTTP sends its own and offers no way to send one of ours.
    if (!detail::can_ping())
        return false;
    Outgoing o;
    o.kind = Outgoing::Ping;
    o.data = payload.substr(0, 125);
    return queue(impl(), std::move(o));
}

void Socket::close(int code, const std::string& reason)
{
    Impl* s = impl();
    if (!s)
        return;
    {
        std::lock_guard<std::mutex> lock(s->m);
        if (s->close_asked || s->state == State::Closed)
            return;
        s->close_asked  = true;
        s->close_code   = code;
        s->close_reason = reason;
        Outgoing o;
        o.kind = Outgoing::Close;
        o.code = code;
        o.data = reason;
        s->out.push_back(std::move(o));
    }
    s->wake.notify_all();
}

State Socket::state() const
{
    Impl* s = impl();
    if (!s)
        return State::Closed;
    std::lock_guard<std::mutex> lock(s->m);
    return s->state;
}

std::string Socket::url() const
{
    Impl* s = impl();
    return s ? s->url : std::string();
}

std::string Socket::protocol() const
{
    Impl* s = impl();
    if (!s)
        return std::string();
    std::lock_guard<std::mutex> lock(s->m);
    return s->protocol;
}

int Socket::handshake_status() const
{
    Impl* s = impl();
    if (!s)
        return 0;
    std::lock_guard<std::mutex> lock(s->m);
    return s->status;
}

Headers Socket::handshake_headers() const
{
    // A copy under the lock: the reader thread assigns s->headers while the
    // handshake answers, and a reference would be read right through that.
    Impl* s = impl();
    if (!s)
        return Headers();
    std::lock_guard<std::mutex> lock(s->m);
    return s->headers;
}

int64_t Socket::buffered() const
{
    Impl* s = impl();
    if (!s)
        return 0;
    std::lock_guard<std::mutex> lock(s->m);
    return s->queued_bytes;
}

int Socket::close_code() const
{
    Impl* s = impl();
    if (!s)
        return 0;
    std::lock_guard<std::mutex> lock(s->m);
    return s->close_code;
}

std::string Socket::close_reason() const
{
    Impl* s = impl();
    if (!s)
        return std::string();
    std::lock_guard<std::mutex> lock(s->m);
    return s->close_reason;
}

int open_count() { return g_open.load(); }

} // namespace ws
} // namespace net
} // namespace dil
