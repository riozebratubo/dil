// HTTP/1.1 over a byte stream: a request through a proxy that wants to be
// answered, the CONNECT tunnel, and the reading of a response.
//
// What Android's HttpURLConnection cannot do for us: answer a proxy with
// anything but Basic, since NTLM's challenge belongs to the connection and
// Digest's to a conversation the platform does not let us have. So a request
// that carries proxy credentials comes here instead, and so does every
// WebSocket, which needs the connection itself after the handshake.
//
// Deliberately small: one exchange per connection (the connection is closed
// after the answer), no pipelining, no Accept-Encoding sent -- so no body ever
// needs inflating -- and chunked, length-framed and close-framed bodies read.
// A request's body goes out with its Content-Length when the length is known
// and chunked when it is not.
//
// Portable: it knows only h1::Stream and h1::Connector. The phone's connector
// is java.net.Socket and SSLSocket (dil_net_socket_android.cpp); the host
// suite's is Winsock (tests/net-http).

#include "dil/net/dil_net_proxy.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <memory>

namespace dil {
namespace net {
namespace detail {
namespace h1 {

namespace {

constexpr size_t kBlock = 16 * 1024;

char lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

std::string lowered(std::string s)
{
    for (char& c : s)
        c = lc(c);
    return s;
}

std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t'))
        ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r'))
        --b;
    return s.substr(a, b - a);
}

// A registration with the core's abort, so a cancel from the frame thread
// closes whatever stream this hop is blocked on. Taken down before the
// stream goes.
void close_stream(void* s) { ((Stream*)s)->close(); }

struct Abortable
{
    backend::Transfer* t = nullptr;

    void set(Stream* s)
    {
        if (t && t->abortable)
            t->abortable(t->ctx, s, s ? &close_stream : nullptr);
    }
    ~Abortable() { set(nullptr); }
};

std::string host_port(const std::string& host, int port)
{
    return host + ":" + std::to_string(port);
}

void fail(Response& out, Error e, const std::string& why)
{
    out.error   = e;
    out.message = why;
    out.status  = 0;
    out.status_text.clear();
    out.body.clear();
}

// Content-Length as the other backends read it (dil_net_curl.cpp,
// dil_net_win32.cpp): digits, and spaces round them; anything else, or a
// number no transfer reaches, is no length at all (-1: to the end). atoll()
// read "abc" as 0 -- an empty body -- and is undefined past int64 (review
// 2026-11-04b).
int64_t content_length_of(const std::string* v)
{
    if (!v)
        return -1;
    int64_t n      = 0;
    bool    digits = false;
    for (char c : *v)
    {
        if (c == ' ' || c == '\t')
            continue;
        if (c < '0' || c > '9' || n > (INT64_MAX - 9) / 10)
            return -1;
        digits = true;
        n      = n * 10 + (c - '0');
    }
    return digits ? n : -1;
}

} // namespace

//-----------------------------------------------------------------------------
// Odds and ends
//-----------------------------------------------------------------------------

bool parse_proxy(const std::string& text, Proxy& out)
{
    std::string rest = text;
    const size_t scheme = rest.find("://");
    if (scheme != std::string::npos)
        rest = rest.substr(scheme + 3);
    const size_t at = rest.rfind('@');
    if (at != std::string::npos)
        rest = rest.substr(at + 1);
    const size_t slash = rest.find('/');
    if (slash != std::string::npos)
        rest.resize(slash);
    const size_t colon = rest.rfind(':');
    if (colon == std::string::npos || colon == 0)
        return false;
    out.host = rest.substr(0, colon);
    out.port = atoi(rest.c_str() + colon + 1);
    return out.port > 0 && out.port <= 65535;
}

bool send_all(Stream& s, const std::string& bytes)
{
    return bytes.empty() || s.write((const uint8_t*)bytes.data(), bytes.size());
}

//-----------------------------------------------------------------------------
// Reading
//-----------------------------------------------------------------------------

bool Reader::fill(Error& err, std::string& why)
{
    if (at_ > 0 && at_ >= buf_.size())
    {
        buf_.clear();
        at_ = 0;
    }
    uint8_t tmp[kBlock];
    const long n = s_.read(tmp, sizeof tmp);
    if (n < 0)
    {
        err = s_.err;
        why = s_.why.empty() ? "the connection failed" : s_.why;
        return false;
    }
    if (n == 0)
    {
        err = Error::Io;
        why = "the connection closed";
        return false;
    }
    buf_.append((const char*)tmp, (size_t)n);
    return true;
}

bool Reader::line(std::string& out, Error& err, std::string& why)
{
    for (;;)
    {
        const size_t nl = buf_.find('\n', at_);
        if (nl != std::string::npos)
        {
            out = buf_.substr(at_, nl - at_);
            if (!out.empty() && out.back() == '\r')
                out.pop_back();
            at_ = nl + 1;
            return true;
        }
        if (buf_.size() - at_ > 64 * 1024)
        {
            err = Error::Io;
            why = "a header line longer than 64 KB";
            return false;
        }
        if (!fill(err, why))
            return false;
    }
}

bool Reader::head(int& status, std::string& text, Headers& headers, Error& err, std::string& why)
{
    // Each line was held to 64 KB, but not how many lines a head has nor how
    // many interim answers come before the real one: a server that never
    // ends its head -- broken or hostile -- had it all kept, without end, and
    // one that only ever says 100 Continue kept this loop going for as long
    // as it did (review 2026-11-05d). 256 KB of head is Chromium's limit
    // (curl's is 300 KB); 32 interim answers is far more than any sends.
    constexpr size_t kMaxHead    = 256 * 1024;
    constexpr int    kMaxInterim = 32;
    for (int interim = 0;; ++interim)
    {
        if (interim > kMaxInterim)
        {
            err = Error::Io;
            why = "more than " + std::to_string(kMaxInterim) + " interim (1xx) answers";
            return false;
        }
        size_t      head_bytes = 0;
        std::string first;
        if (!line(first, err, why))
            return false;
        if (first.compare(0, 5, "HTTP/") != 0)
        {
            err = Error::Io;
            why = "not an HTTP answer: " + first.substr(0, 60);
            return false;
        }
        const size_t sp = first.find(' ');
        status          = sp == std::string::npos ? 0 : atoi(first.c_str() + sp + 1);
        const size_t sp2 = sp == std::string::npos ? std::string::npos : first.find(' ', sp + 1);
        text             = sp2 == std::string::npos ? std::string() : first.substr(sp2 + 1);
        headers.clear();

        // Gathered before they are added, so that a folded line can join the
        // header before it: removing that header by name and adding it back
        // took every other header of the name with it (a second Set-Cookie).
        std::vector<std::pair<std::string, std::string>> got;
        for (;;)
        {
            std::string l;
            if (!line(l, err, why))
                return false;
            if (l.empty())
                break;
            head_bytes += l.size() + 2;
            if (head_bytes > kMaxHead)
            {
                err = Error::Io;
                why = "a head of headers longer than 256 KB";
                return false;
            }
            if ((l[0] == ' ' || l[0] == '\t') && !got.empty())
            {
                // An obsolete folded line: part of the last header's value.
                got.back().second += " " + trimmed(l);
                continue;
            }
            const size_t colon = l.find(':');
            if (colon == std::string::npos)
                continue;
            got.emplace_back(trimmed(l.substr(0, colon)), trimmed(l.substr(colon + 1)));
        }
        for (const auto& h : got)
            headers.add(h.first, h.second);

        if (status >= 100 && status < 200 && status != 101)
            continue;   // 100 Continue and friends: the answer is still to come
        if (status < 100 || status > 999)
        {
            err = Error::Io;
            why = "a status line with no status: " + first.substr(0, 60);
            return false;
        }
        return true;
    }
}

long Reader::raw(uint8_t* buf, size_t n)
{
    if (at_ < buf_.size())
    {
        const size_t k = buf_.size() - at_ < n ? buf_.size() - at_ : n;
        memcpy(buf, buf_.data() + at_, k);
        at_ += k;
        return (long)k;
    }
    return s_.read(buf, n);
}

bool Reader::keeps_alive(const Headers& h)
{
    const std::string c = lowered(h.value("Connection")) + "," + lowered(h.value("Proxy-Connection"));
    return c.find("close") == std::string::npos;
}

bool Reader::body(const std::string& method, int status, const Headers& headers,
                  bool (*push)(void* ctx, const uint8_t* data, size_t n), void* ctx, Error& err,
                  std::string& why, int64_t* total_out,
                  void (*progress)(void* ctx, int64_t n, int64_t total), bool (*cancelled)(void* ctx))
{
    if (total_out)
        *total_out = -1;
    if (method == "HEAD" || status == 204 || status == 304 || (method == "CONNECT" && status / 100 == 2))
        return true;

    int64_t got = 0;
    auto    give = [&](const uint8_t* p, size_t n, int64_t total) -> bool {
        got += (int64_t)n;
        if (push && !push(ctx, p, n))
            return false;
        if (progress)
            progress(ctx, got, total);
        return true;
    };

    const bool chunked = lowered(headers.value("Transfer-Encoding")).find("chunked") != std::string::npos;
    if (chunked)
    {
        for (;;)
        {
            if (cancelled && cancelled(ctx))
                return true;
            std::string size_line;
            if (!line(size_line, err, why))
                return false;
            // Not a number at all is an error, not the last chunk: read as 0,
            // it ended the body there and said nothing of the rest.
            char* digits_end = nullptr;
            const long long size = strtoll(size_line.c_str(), &digits_end, 16);
            if (size < 0 || digits_end == size_line.c_str())
            {
                err = Error::Io;
                why = "a chunk of no size";
                return false;
            }
            if (size == 0)
            {
                // The trailer, up to its blank line.
                std::string t;
                do
                {
                    if (!line(t, err, why))
                        return false;
                } while (!t.empty());
                return true;
            }
            long long left = size;
            while (left > 0)
            {
                if (at_ >= buf_.size() && !fill(err, why))
                    return false;
                const size_t k = (size_t)((long long)(buf_.size() - at_) < left ? (long long)(buf_.size() - at_) : left);
                if (!give((const uint8_t*)buf_.data() + at_, k, -1))
                    return true;
                at_ += k;
                left -= (long long)k;
            }
            std::string crlf;
            if (!line(crlf, err, why))
                return false;
        }
    }

    const int64_t length = content_length_of(headers.find("Content-Length"));
    if (total_out)
        *total_out = length;

    uint8_t tmp[kBlock];
    for (;;)
    {
        if (length >= 0 && got >= length)
            return true;
        if (cancelled && cancelled(ctx))
            return true;
        size_t want = sizeof tmp;
        if (length >= 0 && (int64_t)want > length - got)
            want = (size_t)(length - got);
        const long n = raw(tmp, want);
        if (n < 0)
        {
            err = s_.err;
            why = s_.why.empty() ? "the connection failed" : s_.why;
            return false;
        }
        if (n == 0)
        {
            if (length < 0)
                return true;   // close-framed: the end of the connection is the end
            err = Error::Io;
            why = "the connection closed " + std::to_string(length - got) + " bytes short";
            return false;
        }
        if (!give(tmp, (size_t)n, length))
            return true;
    }
}

//-----------------------------------------------------------------------------
// The tunnel
//-----------------------------------------------------------------------------

namespace {

// Drains a refused answer's body so the connection can carry the next try,
// and says whether it can. A body framed by nothing but the end of the
// connection used it up: a 407 with neither a length nor chunks, the proxy
// closing after it, was taken for a live connection when it named no
// `Connection: close`, and the next try went out on the dead one and failed
// instead of opening another (review 2026-11-05f).
bool drain(Reader& rd, const std::string& method, int status, const Headers& h)
{
    Error       e;
    std::string why;
    if (!rd.body(method, status, h, nullptr, nullptr, e, why))
        return false;
    const bool bodiless = method == "HEAD" || status == 204 || status == 304;
    const bool framed   = bodiless || lowered(h.value("Transfer-Encoding")).find("chunked") != std::string::npos ||
                          content_length_of(h.find("Content-Length")) >= 0;
    return framed && Reader::keeps_alive(h);
}

} // namespace

Stream* open(const std::string& host, int port, bool secure, const Tls& tls, const Proxy& proxy,
             const std::string& proxy_user, const std::string& proxy_password, int connect_timeout_ms,
             int read_timeout_ms, Connector& c, Response& out, Error& err, std::string& why,
             backend::Transfer* t)
{
    Abortable abort;
    abort.t = t;

    const std::string where = proxy.empty() ? host : proxy.host;
    const int         wport = proxy.empty() ? port : proxy.port;

    std::unique_ptr<Stream> s(c.connect(where, wport, connect_timeout_ms, read_timeout_ms, err, why));
    if (!s)
        return nullptr;
    abort.set(s.get());

    if (!proxy.empty())
    {
        ProxyAuth         auth(proxy_user, proxy_password);
        const std::string target = host_port(host, port);
        std::string       answer;
        for (int round = 0;; ++round)
        {
            std::string req = "CONNECT " + target + " HTTP/1.1\r\nHost: " + target +
                              "\r\nProxy-Connection: keep-alive\r\n";
            if (!answer.empty())
                req += "Proxy-Authorization: " + answer + "\r\n";
            req += "\r\n";
            if (!send_all(*s, req))
            {
                err = s->err;
                why = s->why.empty() ? "the proxy closed the connection" : s->why;
                return nullptr;
            }

            Reader      rd(*s);
            int         status = 0;
            std::string text;
            Headers     h;
            if (!rd.head(status, text, h, err, why))
            {
                why = "the proxy said nothing sensible: " + why;
                return nullptr;
            }
            if (status / 100 == 2)
                break;   // the tunnel is up; the stream is the server's now

            if (status == 407)
            {
                answer = round < 4 ? auth.next(h, "CONNECT", target) : std::string();
                if (answer.empty())
                {
                    // Nothing (more) to say: the 407 is the answer.
                    out.status      = 407;
                    out.status_text = text;
                    out.headers     = h;
                    err             = Error::None;
                    why             = "the proxy wants credentials it was not given, or refused them";
                    return nullptr;
                }
                if (!drain(rd, "CONNECT", status, h))
                {
                    // It closed the connection: open another, if the scheme
                    // does not need this one.
                    if (auth.connection_bound() && round > 0)
                    {
                        err = Error::Connect;
                        why = "the proxy closed the connection in the middle of NTLM";
                        return nullptr;
                    }
                    abort.set(nullptr);
                    s.reset(c.connect(where, wport, connect_timeout_ms, read_timeout_ms, err, why));
                    if (!s)
                        return nullptr;
                    abort.set(s.get());
                }
                continue;
            }

            err = Error::Connect;
            why = "the proxy would not open a tunnel to " + target + ": " + std::to_string(status) + " " + text;
            return nullptr;
        }
    }

    if (secure)
    {
        abort.set(nullptr);
        Stream* tls_stream = c.secure(s.release(), host, port, tls, read_timeout_ms, out, err, why);
        if (!tls_stream)
            return nullptr;
        return tls_stream;
    }
    abort.set(nullptr);
    return s.release();
}

//-----------------------------------------------------------------------------
// One request through a proxy
//-----------------------------------------------------------------------------

namespace {

// What the request line asks for: the origin form, or the absolute form a
// plain-http proxy is asked in. Digest's `uri` is this, exactly.
std::string request_target(const Url& u, bool absolute)
{
    std::string target;
    if (absolute)
        target = u.scheme + "://" + u.host + (u.port ? ":" + std::to_string(u.port) : std::string());
    target += u.path.empty() ? "/" : u.path;
    if (!u.query.empty())
        target += "?" + u.query;
    return target;
}

// The request's head: the request line (origin or absolute form), Host, the
// request's own headers, and how the body is framed.
std::string request_head(const Request& r, const Url& u, bool absolute, int64_t length,
                         const std::string& proxy_answer)
{
    const std::string target = request_target(u, absolute);

    std::string h = std::string(method_name(r.method)) + " " + target + " HTTP/1.1\r\n";
    h += "Host: " + u.host + (u.port ? ":" + std::to_string(u.port) : std::string()) + "\r\n";
    for (const Headers::Entry& e : r.headers)
    {
        const std::string n = lowered(e.name);
        if (n == "host" || n == "content-length" || n == "transfer-encoding" || n == "connection" ||
            n == "proxy-connection" || n == "proxy-authorization" || n == "accept-encoding")
            continue;
        h += e.name + ": " + e.value + "\r\n";
    }
    if (!r.headers.has("User-Agent"))
        h += "User-Agent: DIL/1.0\r\n";
    if (!proxy_answer.empty())
        h += "Proxy-Authorization: " + proxy_answer + "\r\n";
    if (absolute)
        h += "Proxy-Connection: keep-alive\r\n";

    const bool may_have_body = r.method == Method::Post || r.method == Method::Put || r.method == Method::Patch;
    if (length > 0 || (length == 0 && may_have_body))
        h += "Content-Length: " + std::to_string(length) + "\r\n";
    else if (length < 0)
        h += "Transfer-Encoding: chunked\r\n";
    h += "\r\n";
    return h;
}

// The body, pulled from the core a block at a time, framed as the head said.
bool send_body(Stream& s, backend::Transfer& t, int64_t length)
{
    if (length == 0 || !t.pull)
        return true;
    uint8_t buf[kBlock];
    int64_t sent = 0;
    for (;;)
    {
        if (t.cancelled && t.cancelled(t.ctx))
            return false;
        const size_t n = t.pull(t.ctx, buf, sizeof buf);
        if (n == 0)
        {
            // A body that could not be read ends here unfinished, not with
            // the last chunk that would make it look whole.
            if (t.cancelled && t.cancelled(t.ctx))
                return false;
            break;
        }
        if (length < 0)
        {
            char head[24];
            snprintf(head, sizeof head, "%zx\r\n", n);
            if (!send_all(s, head) || !s.write(buf, n) || !send_all(s, "\r\n"))
                return false;
        }
        else if (!s.write(buf, n))
            return false;
        sent += (int64_t)n;
        if (t.sent)
            t.sent(t.ctx, sent, length);
    }
    return length >= 0 || send_all(s, "0\r\n\r\n");
}

} // namespace

void perform(const Request& r, Response& out, backend::Transfer& t, Connector& c, const Proxy& proxy)
{
    Url u;
    if (!Url::parse(r.url, u))
    {
        fail(out, Error::BadUrl, "not a URL: " + r.url);
        return;
    }
    const bool secure = u.secure();
    const int  port   = u.effective_port();

    Error       err = Error::None;
    std::string why;

    Abortable abort;
    abort.t = &t;

    std::unique_ptr<Stream> s;
    std::string             answer;   // for plain http, what to say to the proxy
    ProxyAuth               auth(r.proxy_user, r.proxy_password);

    for (int round = 0;; ++round)
    {
        if (!s)
        {
            if (secure)
            {
                // https: a tunnel -- answering the proxy there -- and TLS
                // over it, and then the request goes to the server itself.
                Response tunnel;
                s.reset(open(u.host, port, true, r.tls, proxy, r.proxy_user, r.proxy_password,
                             r.connect_timeout_ms, r.read_timeout_ms, c, tunnel, err, why, &t));
                if (!s)
                {
                    if (tunnel.status == 407)
                    {
                        out.status      = 407;
                        out.status_text = tunnel.status_text;
                        out.headers     = tunnel.headers;
                        if (t.answering)
                            t.answering(t.ctx);
                        return;
                    }
                    fail(out, err, why);
                    return;
                }
                out.peer_pin  = tunnel.peer_pin;
                out.peer_cert = tunnel.peer_cert;
            }
            else
            {
                // Plain http: straight to the proxy, which is asked for the
                // whole URL -- or to the server, when there is no proxy.
                s.reset(proxy.empty()
                            ? c.connect(u.host, port, r.connect_timeout_ms, r.read_timeout_ms, err, why)
                            : c.connect(proxy.host, proxy.port, r.connect_timeout_ms, r.read_timeout_ms, err, why));
                if (!s)
                {
                    fail(out, err, why);
                    return;
                }
            }
            abort.set(s.get());
        }

        if (t.cancelled && t.cancelled(t.ctx))
            return;

        const bool        absolute = !secure && !proxy.empty();
        const std::string head = request_head(r, u, absolute, t.length, absolute ? answer : std::string());
        if (!send_all(*s, head) || !send_body(*s, t, t.length))
        {
            if (t.cancelled && t.cancelled(t.ctx))
                return;
            fail(out, s->err == Error::None ? Error::Io : s->err,
                 s->why.empty() ? "the request could not be sent" : s->why);
            return;
        }

        Reader      rd(*s);
        int         status = 0;
        std::string text;
        Headers     h;
        if (!rd.head(status, text, h, err, why))
        {
            if (t.cancelled && t.cancelled(t.ctx))
                return;
            fail(out, err, why);
            return;
        }

        // A plain-http proxy that wants credentials: answer on this
        // connection if it stays open, on a new one otherwise, with the body
        // sent again from its start.
        if (absolute && status == 407 && round < 4)
        {
            // Digest's uri is what the request line said, not the URL as the
            // app spelled it (a fragment, user info, a capital in the host).
            const std::string next = auth.next(h, method_name(r.method), request_target(u, absolute));
            if (!next.empty() && t.rewind && t.rewind(t.ctx))
            {
                answer = next;
                if (!drain(rd, method_name(r.method), status, h))
                {
                    if (auth.connection_bound() && round > 0)
                    {
                        fail(out, Error::Connect, "the proxy closed the connection in the middle of NTLM");
                        return;
                    }
                    abort.set(nullptr);
                    s.reset();
                }
                continue;
            }
        }

        out.status      = status;
        out.status_text = text;
        out.headers     = h;
        if (out.url.empty())
            out.url = r.url;
        if (t.answering)
            t.answering(t.ctx);

        const int64_t total = content_length_of(h.find("Content-Length"));
        if (t.received)
            t.received(t.ctx, 0, total);

        if (!rd.body(method_name(r.method), status, h, t.push, t.ctx, err, why, nullptr, t.received,
                     t.cancelled))
        {
            if (t.cancelled && t.cancelled(t.ctx))
                return;
            // The status is true; what came of the body is a fragment.
            out.error   = err;
            out.message = why;
            out.body.clear();
        }
        abort.set(nullptr);
        s->close();
        return;
    }
}

} // namespace h1
} // namespace detail
} // namespace net
} // namespace dil
