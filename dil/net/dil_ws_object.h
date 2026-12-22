// `WebSocket { }` -- the declarative face of dil::net::ws.
//
// dil/controls/common/web_socket.dil declares it as a `native object` over
// this class, so a .dil writes
//
//     WebSocket {
//         id: live
//         url: "wss://echo.example.org"
//         active: true
//         onTextMessageReceived: { log.text += message }
//         onStatusChanged: { if status == 4 { note.text = live.errorString } }
//     }
//     Button { onClicked: live.sendTextMessage("hi") }
//
// and dilc builds one of these with the component that holds it, reads its
// properties through the getters below every frame they are read, writes them
// through the setters, and connects its handlers to the signals. Everything
// runs on the frame thread: the signals are raised from dil::net::ws's
// handlers, which run there.
//
// A WebSocket, near enough: `url`, `active`, `status`,
// `errorString`, sendTextMessage(), sendBinaryMessage(), and the
// textMessageReceived / binaryMessageReceived / statusChanged signals. A
// binary message is base64 in DIL, which has no byte type.
//
// Its own translation unit (dil_ws_object.cpp): an app that writes no
// `WebSocket { }` links none of it, and none of dil::net::ws.
#pragma once

#include "dil/net/dil_net_ws.h"

#include <functional>
#include <string>
#include <vector>

namespace dil {

// A signal in the shape dilc's native objects expect: members with
// connect(std::function<void(Args...)>).
template <typename... A>
struct WsSignal
{
    std::vector<std::function<void(A...)>> slots;

    int connect(std::function<void(A...)> f)
    {
        slots.push_back(std::move(f));
        return (int)slots.size();
    }
    void operator()(A... a) const
    {
        for (const auto& f : slots)
            f(a...);
    }
};

class WebSocketClient
{
public:
    // What `status` reads as, in a fixed order.
    enum Status
    {
        Connecting = 0,
        Open       = 1,
        Closing    = 2,
        Closed     = 3,
        Error      = 4
    };

    WebSocketClient();
    ~WebSocketClient();
    WebSocketClient(const WebSocketClient&)            = delete;
    WebSocketClient& operator=(const WebSocketClient&) = delete;

    //-- properties the .dil writes -----------------------------------------------

    // Where to connect. Changed while active: the old connection closes and
    // the new one opens.
    std::string getUrl() const { return url_; }
    void        setUrl(const std::string& url);

    // true opens (once there is a url), false closes. Starts false, as
    // usual.
    bool getActive() const { return active_; }
    void setActive(bool on);

    // Sec-WebSocket-Protocol, "a, b": offered at the next open.
    std::string getRequestedProtocols() const { return protocols_; }
    void        setRequestedProtocols(const std::string& list) { protocols_ = list; }

    std::string getOrigin() const { return origin_; }
    void        setOrigin(const std::string& origin) { origin_ = origin; }

    // Plain ws:// is refused unless this says otherwise, as for a request.
    bool getCleartext() const { return cleartext_; }
    void setCleartext(bool on) { cleartext_ = on; }

    // A keep-alive ping every this many ms while quiet (0: none).
    int  getPingInterval() const { return ping_ms_; }
    void setPingInterval(int ms) { ping_ms_ = ms; }

    // As Request::proxy: "" is the system's; credentials may be written in it.
    std::string getProxy() const { return proxy_; }
    void        setProxy(const std::string& proxy) { proxy_ = proxy; }

    //-- what it reports ---------------------------------------------------------------

    int         getStatus() const { return status_; }
    std::string getStatusText() const;
    std::string getErrorString() const { return error_; }
    std::string getProtocol() const { return protocol_; }
    int         getCloseCode() const { return close_code_; }
    std::string getCloseReason() const { return close_reason_; }
    int         getBufferedAmount() const { return (int)sock_.buffered(); }
    int         getHandshakeStatus() const { return sock_.valid() ? sock_.handshake_status() : 0; }

    //-- what a handler calls ------------------------------------------------------------

    // Open now (with the current url), whatever `active` says; close with a
    // code and reason; send. A send while not open is refused (false).
    void open();
    void close();
    void closeWith(int code, const std::string& reason);
    bool sendTextMessage(const std::string& text);
    bool sendBinaryMessage(const std::string& base64);

    // A header for the next handshake ("" removes it).
    void setHeader(const std::string& name, const std::string& value);

    //-- signals -------------------------------------------------------------------------

    WsSignal<std::string>      opened;                  // the subprotocol chosen
    WsSignal<std::string>      textMessageReceived;
    WsSignal<std::string>      binaryMessageReceived;   // base64
    WsSignal<int, std::string> closed;                  // code, reason
    WsSignal<std::string>      errorOccurred;
    WsSignal<int>              statusChanged;

private:
    net::ws::Socket sock_;
    std::string     url_;
    bool            active_    = false;
    std::string     protocols_;
    std::string     origin_;
    bool            cleartext_ = false;
    int             ping_ms_   = 0;
    std::string     proxy_;
    net::Headers    headers_;

    int         status_     = Closed;
    std::string error_;
    std::string protocol_;
    int         close_code_ = 0;
    std::string close_reason_;
    unsigned    generation_ = 0;   // which socket the handlers belong to

    void set_status(int s);
    void start();
    void stop(int code, const std::string& reason);
};

} // namespace dil
