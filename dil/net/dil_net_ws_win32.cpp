// dil::net::ws on Windows: WinHTTP's own WebSocket.
//
// The handshake is an ordinary WinHTTP request with
// WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, on the same asynchronous session (per
// proxy) that dil_net_win32.cpp's requests use -- so the system proxy, TLS,
// a CA of the app's own, pins (checked in SENDING_REQUEST, before a header is
// written) and a proxy's 407 all behave as they do for a request. Then
// WinHttpWebSocketCompleteUpgrade hands over a WebSocket handle and WinHTTP
// does the framing: masking, fragments, answering pings, keep-alive pings of
// its own (Options::ping_interval_ms, at least 15 s).
//
// Asynchronous, and waited on, as the request backend is: a synchronous
// WinHTTP call cannot be broken off from another thread, and abort() -- the
// core's close clock, or the app going away -- has to be able to. One receive
// and one send may be outstanding at once; each has its own event, and the
// callback tells them apart by what completed.
//
// Its own translation unit, reached only from dil_net_ws.cpp.

#include "dil/net/dil_net_win32_detail.h"
#include "dil/net/dil_net_ws_backend.h"

#include <atomic>
#include <mutex>

#pragma comment(lib, "winhttp.lib")

namespace dil {
namespace net {
namespace ws {
namespace detail {

namespace {

namespace w = ::dil::net::backend::win32;

// Everything the status callback reaches, for both handles: the request's
// (the handshake) and the WebSocket's.
struct Ctx
{
    HANDLE req_done   = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE read_done  = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE write_done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE req_closed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE ws_closed  = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    DWORD req_err   = 0;
    DWORD read_err  = 0;
    DWORD write_err = 0;
    DWORD read_n    = 0;
    WINHTTP_WEB_SOCKET_BUFFER_TYPE read_type = WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE;
    DWORD secure    = 0;

    // The TLS check, as the request backend makes it.
    const Request* tls_req     = nullptr;
    Response*      tls_out     = nullptr;
    bool           tls_checked = false;
    bool           tls_bad     = false;
    std::string    tls_why;

    // The handles, claimed by whoever closes them first -- and, apart, what
    // they were, which is how the callback knows which one it is hearing
    // about after the claim has cleared the first pair.
    std::atomic<HINTERNET> request{ nullptr };
    std::atomic<HINTERNET> socket{ nullptr };
    HINTERNET              req_h  = nullptr;
    HINTERNET              sock_h = nullptr;

    ~Ctx()
    {
        for (HANDLE h : { req_done, read_done, write_done, req_closed, ws_closed })
            if (h)
                CloseHandle(h);
    }
};

void close_request(Ctx* c)
{
    if (HINTERNET h = c->request.exchange(nullptr))
        WinHttpCloseHandle(h);
}

void close_socket(Ctx* c)
{
    if (HINTERNET h = c->socket.exchange(nullptr))
        WinHttpCloseHandle(h);
}

void CALLBACK callback(HINTERNET handle, DWORD_PTR context, DWORD status, LPVOID info, DWORD len)
{
    Ctx* c = (Ctx*)context;
    if (!c)
        return;
    const bool on_socket = handle == c->sock_h;

    switch (status)
    {
    case WINHTTP_CALLBACK_STATUS_SENDING_REQUEST:
        if (c->tls_req && !c->tls_checked)
        {
            c->tls_checked = true;
            std::string why;
            if (!w::check_tls(handle, *c->tls_req, *c->tls_out, why))
            {
                c->tls_bad = true;
                c->tls_why = why;
                close_request(c);
            }
        }
        break;
    case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
    case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
        c->req_err = 0;
        SetEvent(c->req_done);
        break;
    case WINHTTP_CALLBACK_STATUS_SECURE_FAILURE:
        c->secure = info ? *(DWORD*)info : 0;
        break;
    case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
        if (on_socket && info)
        {
            const WINHTTP_WEB_SOCKET_STATUS* st = (const WINHTTP_WEB_SOCKET_STATUS*)info;
            c->read_n    = st->dwBytesTransferred;
            c->read_type = st->eBufferType;
            c->read_err  = 0;
            SetEvent(c->read_done);
        }
        break;
    case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE:
    case WINHTTP_CALLBACK_STATUS_CLOSE_COMPLETE:
    case WINHTTP_CALLBACK_STATUS_SHUTDOWN_COMPLETE:
        c->write_err = 0;
        SetEvent(c->write_done);
        break;
    case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
        if (on_socket && info)
        {
            const WINHTTP_WEB_SOCKET_ASYNC_RESULT* r = (const WINHTTP_WEB_SOCKET_ASYNC_RESULT*)info;
            if (r->Operation == WINHTTP_WEB_SOCKET_RECEIVE_OPERATION)
            {
                c->read_err = r->AsyncResult.dwError;
                SetEvent(c->read_done);
            }
            else
            {
                c->write_err = r->AsyncResult.dwError;
                SetEvent(c->write_done);
            }
        }
        else
        {
            const WINHTTP_ASYNC_RESULT* r = (const WINHTTP_ASYNC_RESULT*)info;
            c->req_err = r ? r->dwError : (DWORD)ERROR_WINHTTP_INTERNAL_ERROR;
            SetEvent(c->req_done);
        }
        break;
    case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
        SetEvent(on_socket ? c->ws_closed : c->req_closed);
        break;
    default:
        break;
    }
    (void)len;
}

// Waits for one completion, or for the handle closing under it.
bool wait_for(HANDLE done, HANDLE closed, DWORD& err, DWORD fail_with = ERROR_WINHTTP_OPERATION_CANCELLED)
{
    HANDLE      both[2] = { done, closed };
    const DWORD which   = WaitForMultipleObjects(2, both, FALSE, INFINITE);
    if (which == WAIT_OBJECT_0)
        return err == 0;
    err = fail_with;
    return false;
}

class WinConn : public Conn
{
public:
    explicit WinConn(Ctx* c, size_t max_message)
        : c_(c)
        , max_(max_message)
    {
    }

    ~WinConn() override
    {
        close_socket(c_);
        WaitForSingleObject(c_->ws_closed, 5000);
        delete c_;
    }

    bool send(bool binary, const std::string& data) override
    {
        std::lock_guard<std::mutex> lock(write_lock_);
        HINTERNET s = c_->socket.load();
        if (!s || sent_close_)
            return false;
        const DWORD e = WinHttpWebSocketSend(s,
                                             binary ? WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE
                                                    : WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
                                             data.empty() ? nullptr : (PVOID)data.data(), (DWORD)data.size());
        if (e != NO_ERROR)
            return false;
        return wait_for(c_->write_done, c_->ws_closed, c_->write_err);
    }

    bool ping(const std::string&) override { return false; }

    bool close(int code, const std::string& reason) override
    {
        std::lock_guard<std::mutex> lock(write_lock_);
        if (sent_close_)
            return true;
        sent_close_ = true;
        HINTERNET s = c_->socket.load();
        if (!s)
            return false;
        const std::string r = utf8_prefix(reason, 123);
        // Shutdown sends the close frame without waiting for the server's;
        // the reader hears that one, and the core's clock minds the wait.
        const DWORD e = WinHttpWebSocketShutdown(s, (USHORT)(code > 0 ? code : WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS),
                                                 r.empty() ? nullptr : (PVOID)r.data(), (DWORD)r.size());
        if (e != NO_ERROR && e != ERROR_IO_PENDING)
            return false;
        return wait_for(c_->write_done, c_->ws_closed, c_->write_err);
    }

    void abort() override { close_socket(c_); }

    void receive(Incoming& in) override
    {
        std::string message;
        for (;;)
        {
            HINTERNET s = c_->socket.load();
            if (!s)
            {
                in.kind = Incoming::Failed;
                in.err  = Error::Cancelled;
                in.why  = "closed";
                return;
            }
            char        buf[16384];
            const DWORD e = WinHttpWebSocketReceive(s, buf, sizeof buf, nullptr, nullptr);
            if (e != NO_ERROR && e != ERROR_IO_PENDING)
            {
                failed(in, e);
                return;
            }
            // The data lands in `buf` before the completion is signalled.
            if (!wait_for(c_->read_done, c_->ws_closed, c_->read_err))
            {
                failed(in, c_->read_err);
                return;
            }
            const WINHTTP_WEB_SOCKET_BUFFER_TYPE type = c_->read_type;
            if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE)
            {
                USHORT status = 0;
                char   reason[WINHTTP_WEB_SOCKET_MAX_CLOSE_REASON_LENGTH] = {};
                DWORD  got    = 0;
                if (WinHttpWebSocketQueryCloseStatus(c_->socket.load(), &status, reason, sizeof reason, &got) !=
                    NO_ERROR)
                    status = NoStatus;
                // Echo it, unless this side closed first.
                close(status == NoStatus ? Normal : status, std::string());
                in.kind   = Incoming::Close;
                in.code   = status ? status : (int)NoStatus;
                in.reason = std::string(reason, got);
                return;
            }
            message.append(buf, c_->read_n);
            if (message.size() > max_)
            {
                close(TooBig, std::string());
                in.kind = Incoming::Failed;
                in.err  = Error::Io;
                in.why  = "a message over the limit";
                in.code = TooBig;
                return;
            }
            if (type == WINHTTP_WEB_SOCKET_BINARY_FRAGMENT_BUFFER_TYPE ||
                type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE)
                continue;
            in.kind = type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE ? Incoming::Binary : Incoming::Text;
            in.data = std::move(message);
            return;
        }
    }

private:
    Ctx*       c_;
    size_t     max_;
    std::mutex write_lock_;
    bool       sent_close_ = false;

    void failed(Incoming& in, DWORD e)
    {
        in.kind = Incoming::Failed;
        in.err  = w::classify(e);
        in.why  = w::message_for(e, "reading from the WebSocket");
    }
};

// A core-side Abort pointing at the request handle during the handshake.
void abort_request(void* ctx) { close_request((Ctx*)ctx); }

} // namespace

Conn* open(const Target& t, OpenError& e, Abort& abort)
{
    const Options& o = t.options;

    HINTERNET sess = w::session(o.proxy);
    if (!sess)
    {
        e.err = Error::Internal;
        e.why = w::message_for(GetLastError(), "WinHTTP would not start");
        return nullptr;
    }
    const int  port = t.u.port ? t.u.port : (t.secure ? 443 : 80);
    HINTERNET  conn = WinHttpConnect(sess, w::widen(t.u.host).c_str(), (INTERNET_PORT)port, 0);
    if (!conn)
    {
        e.err = w::classify(GetLastError());
        e.why = w::message_for(GetLastError(), "connecting");
        return nullptr;
    }
    std::string target = t.u.path.empty() ? "/" : t.u.path;
    if (!t.u.query.empty())
        target += "?" + t.u.query;

    Ctx*      c   = new Ctx();
    HINTERNET req = WinHttpOpenRequest(conn, L"GET", w::widen(target).c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, t.secure ? WINHTTP_FLAG_SECURE : 0);
    if (!req)
    {
        e.err = w::classify(GetLastError());
        e.why = w::message_for(GetLastError(), "opening the handshake");
        WinHttpCloseHandle(conn);
        delete c;
        return nullptr;
    }
    c->request = req;
    c->req_h   = req;
    WinHttpSetStatusCallback(req, &callback, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS |
                                                 WINHTTP_CALLBACK_FLAG_SECURE_FAILURE |
                                                 WINHTTP_CALLBACK_FLAG_HANDLES | WINHTTP_CALLBACK_FLAG_SEND_REQUEST,
                             0);
    DWORD_PTR ctx = (DWORD_PTR)c;
    WinHttpSetOption(req, WINHTTP_OPTION_CONTEXT_VALUE, &ctx, sizeof ctx);
    WinHttpSetOption(req, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0);
    DWORD feature = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &feature, sizeof feature);
    const int cms = o.connect_timeout_ms > 0 ? o.connect_timeout_ms : 15000;
    WinHttpSetTimeouts(req, cms, cms, cms, cms);
#ifdef WINHTTP_OPTION_WEB_SOCKET_KEEPALIVE_INTERVAL
    if (o.ping_interval_ms > 0)
    {
        DWORD every = (DWORD)(o.ping_interval_ms < 15000 ? 15000 : o.ping_interval_ms);
        WinHttpSetOption(req, WINHTTP_OPTION_WEB_SOCKET_KEEPALIVE_INTERVAL, &every, sizeof every);
    }
#endif
    if (!o.tls.ca_pem.empty() || !o.tls.verify)
    {
        DWORD relax = SECURITY_FLAG_IGNORE_UNKNOWN_CA;
        if (!o.tls.verify)
            relax |= SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID |
                     SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
        WinHttpSetOption(req, WINHTTP_OPTION_SECURITY_FLAGS, &relax, sizeof relax);
    }
    Request  tls_probe;
    tls_probe.tls = o.tls;
    Response tls_out;
    c->tls_req    = &tls_probe;
    c->tls_out    = &tls_out;

    std::string h = "Sec-WebSocket-Version: 13\r\n";
    if (!o.origin.empty())
        h += "Origin: " + o.origin + "\r\n";
    if (!o.protocols.empty())
    {
        h += "Sec-WebSocket-Protocol: ";
        for (size_t i = 0; i < o.protocols.size(); ++i)
            h += (i ? ", " : "") + o.protocols[i];
        h += "\r\n";
    }
    std::string cookie = o.headers.value("Cookie");
    if (!t.cookie.empty())
        cookie = cookie.empty() ? t.cookie : cookie + "; " + t.cookie;
    if (!cookie.empty())
        h += "Cookie: " + cookie + "\r\n";
    for (const Headers::Entry& x : o.headers)
        if (!Headers::same_name(x.name, "Cookie"))
            h += x.name + ": " + x.value + "\r\n";
    const std::wstring wh = w::widen(h);

    abort.set(c, &abort_request);
    auto give_up = [&](Error err, const std::string& why) -> Conn* {
        abort.set(nullptr, nullptr);
        close_request(c);
        WaitForSingleObject(c->req_closed, 5000);
        WinHttpCloseHandle(conn);
        delete c;
        e.err = err;
        e.why = why;
        return nullptr;
    };

    const bool proxy_creds = !o.proxy_user.empty();
    DWORD      status      = 0;
    for (int round = 0;; ++round)
    {
        HINTERNET r = c->request.load();
        if (!r)
            return give_up(Error::Cancelled, "cancelled");
        // Each round may ride a new TLS connection -- answering a proxy's 407
        // is when WinHTTP makes the one through its tunnel -- so the pins and
        // the app's own CA are checked per round, as the request backend does.
        c->tls_checked = false;
        if (!WinHttpSendRequest(r, wh.c_str(), (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, (DWORD_PTR)c))
            c->req_err = GetLastError();
        else
            wait_for(c->req_done, c->req_closed, c->req_err);
        if (c->tls_bad)
            return give_up(Error::Tls, c->tls_why);
        if (c->req_err)
        {
            const Error err = w::classify(c->req_err);
            return give_up(err, err == Error::Tls && c->secure
                                    ? "the secure connection failed: " + w::secure_text(c->secure)
                                    : w::message_for(c->req_err, "sending the handshake"));
        }
        // Normally checked already, in the callback; the backstop for a
        // WinHTTP that did not say SENDING_REQUEST.
        if (!c->tls_checked)
        {
            c->tls_checked = true;
            std::string why;
            if (!w::check_tls(r, *c->tls_req, *c->tls_out, why))
                return give_up(Error::Tls, why);
        }
        r = c->request.load();
        if (!r || !WinHttpReceiveResponse(r, nullptr))
            c->req_err = r ? GetLastError() : (DWORD)ERROR_WINHTTP_OPERATION_CANCELLED;
        else
            wait_for(c->req_done, c->req_closed, c->req_err);
        if (c->req_err)
            return give_up(w::classify(c->req_err), w::message_for(c->req_err, "waiting for the handshake's answer"));

        DWORD size = sizeof status;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &status, &size, WINHTTP_NO_HEADER_INDEX);
        if (status == 407 && proxy_creds && round < 3)
        {
            DWORD supported = 0, first = 0, target_ = 0;
            DWORD scheme    = 0;
            if (WinHttpQueryAuthSchemes(r, &supported, &first, &target_) && target_ == WINHTTP_AUTH_TARGET_PROXY)
                scheme = (supported & WINHTTP_AUTH_SCHEME_NEGOTIATE) ? WINHTTP_AUTH_SCHEME_NEGOTIATE
                         : (supported & WINHTTP_AUTH_SCHEME_NTLM)    ? WINHTTP_AUTH_SCHEME_NTLM
                         : (supported & WINHTTP_AUTH_SCHEME_DIGEST)  ? WINHTTP_AUTH_SCHEME_DIGEST
                         : (supported & WINHTTP_AUTH_SCHEME_BASIC)   ? WINHTTP_AUTH_SCHEME_BASIC
                                                                     : 0;
            if (scheme && WinHttpSetCredentials(r, WINHTTP_AUTH_TARGET_PROXY, scheme, w::widen(o.proxy_user).c_str(),
                                                w::widen(o.proxy_password).c_str(), nullptr))
                continue;
        }
        break;
    }

    HINTERNET r = c->request.load();
    Headers   answer;
    if (r)
        w::parse_headers(w::query_header(r, WINHTTP_QUERY_RAW_HEADERS_CRLF), answer);
    e.status  = (int)status;
    e.headers = answer;
    if (status != 101)
    {
        std::string text;
        if (r)
        {
            const std::wstring raw = w::query_header(r, WINHTTP_QUERY_STATUS_TEXT);
            text                   = w::narrow(raw.c_str(), raw.size());
        }
        return give_up(status == 407 ? Error::None : Error::Io,
                       "the server answered " + std::to_string(status) + " " + text +
                           " rather than switching to WebSocket");
    }

    // The handshake is WinHTTP's to check (Sec-WebSocket-Accept); a chosen
    // subprotocol is ours to check against what was offered.
    const std::string chosen = answer.value("Sec-WebSocket-Protocol");
    if (!chosen.empty())
    {
        bool offered = false;
        for (const std::string& p : o.protocols)
            offered = offered || p == chosen;
        if (!offered)
            return give_up(Error::Io, "the server chose a subprotocol that was not offered: " + chosen);
    }

    HINTERNET sock = WinHttpWebSocketCompleteUpgrade(r, (DWORD_PTR)c);
    if (!sock)
        return give_up(w::classify(GetLastError()), w::message_for(GetLastError(), "completing the upgrade"));
    c->sock_h = sock;
    c->socket = sock;
    WinHttpSetStatusCallback(sock, &callback, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0);

    // The request handle is done with; the WebSocket handle carries on.
    abort.set(nullptr, nullptr);
    close_request(c);
    WaitForSingleObject(c->req_closed, 5000);
    WinHttpCloseHandle(conn);

    WinConn* out  = new WinConn(c, o.max_message);
    out->protocol = chosen;
    out->headers  = answer;
    return out;
}

bool can_ping() { return false; }

} // namespace detail
} // namespace ws
} // namespace net
} // namespace dil
