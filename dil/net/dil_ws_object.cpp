// `WebSocket { }` -- see dil_ws_object.h.

#include "dil/net/dil_ws_object.h"

namespace dil {

WebSocketClient::WebSocketClient() = default;

// The Socket goes with the object, and a Socket whose last handle goes closes
// its connection (1001) and runs no handler again -- which is what a screen
// that leaves wants.
WebSocketClient::~WebSocketClient() = default;

std::string WebSocketClient::getStatusText() const
{
    switch (status_)
    {
    case Connecting: return "connecting";
    case Open:       return "open";
    case Closing:    return "closing";
    case Closed:     return "closed";
    case Error:      return "error";
    }
    return "?";
}

void WebSocketClient::set_status(int s)
{
    if (s == status_)
        return;
    status_ = s;
    statusChanged(s);
}

void WebSocketClient::setUrl(const std::string& url)
{
    if (url == url_)
        return;
    url_ = url;
    if (active_)
    {
        stop(net::ws::GoingAway, std::string());
        start();
    }
}

void WebSocketClient::setActive(bool on)
{
    if (on == active_)
        return;
    active_ = on;
    if (on)
        start();
    else
        stop(net::ws::Normal, std::string());
}

void WebSocketClient::open()
{
    stop(net::ws::GoingAway, std::string());
    start();
}

void WebSocketClient::close() { stop(net::ws::Normal, std::string()); }

void WebSocketClient::closeWith(int code, const std::string& reason) { stop(code, reason); }

bool WebSocketClient::sendTextMessage(const std::string& text)
{
    return sock_.valid() && status_ == Open && sock_.send_text(text);
}

bool WebSocketClient::sendBinaryMessage(const std::string& base64)
{
    std::string bytes;
    if (!net::base64_decode(base64, bytes))
        return false;
    return sock_.valid() && status_ == Open && sock_.send_binary(std::move(bytes));
}

void WebSocketClient::setHeader(const std::string& name, const std::string& value)
{
    if (value.empty())
        headers_.remove(name);
    else
        headers_.set(name, value);
}

void WebSocketClient::start()
{
    if (url_.empty())
        return;

    net::ws::Options o;
    o.headers              = headers_;
    o.origin               = origin_;
    o.tls.allow_cleartext  = cleartext_;
    o.ping_interval_ms     = ping_ms_;
    o.proxy                = proxy_;
    size_t at = 0;
    while (at <= protocols_.size())
    {
        size_t comma = protocols_.find(',', at);
        if (comma == std::string::npos)
            comma = protocols_.size();
        std::string p = protocols_.substr(at, comma - at);
        while (!p.empty() && p.front() == ' ')
            p.erase(p.begin());
        while (!p.empty() && p.back() == ' ')
            p.pop_back();
        if (!p.empty())
            o.protocols.push_back(p);
        at = comma + 1;
    }

    error_.clear();
    protocol_.clear();
    close_code_ = 0;
    close_reason_.clear();

    // A generation, so that what the last socket still says as it goes --
    // its close, a late message -- is not taken for this one's.
    const unsigned gen = ++generation_;
    sock_              = net::ws::Socket::open(url_, o);
    set_status(Connecting);

    sock_.on_open([this, gen](const std::string& protocol) {
        if (gen != generation_)
            return;
        protocol_ = protocol;
        set_status(Open);
        opened(protocol);
    });
    sock_.on_message([this, gen](const net::ws::Message& m) {
        if (gen != generation_)
            return;
        if (m.binary)
            binaryMessageReceived(net::base64_encode(m.data));
        else
            textMessageReceived(m.data);
    });
    sock_.on_error([this, gen](net::Error, const std::string& message) {
        if (gen != generation_)
            return;
        error_ = message;
        errorOccurred(message);
    });
    sock_.on_close([this, gen](int code, const std::string& reason) {
        if (gen != generation_)
            return;
        close_code_   = code;
        close_reason_ = reason;
        set_status(error_.empty() ? Closed : Error);
        closed(code, reason);
    });
}

void WebSocketClient::stop(int code, const std::string& reason)
{
    if (!sock_.valid())
        return;
    if (status_ == Connecting || status_ == Open)
    {
        sock_.close(code, reason);
        set_status(Closing);
    }
}

} // namespace dil
