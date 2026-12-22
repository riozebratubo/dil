// tests/net-http/winsock_connector.h for Linux: an h1::Connector over POSIX sockets, so the portable HTTP/1.1
// client, the CONNECT tunnel, the proxy authentication and the WebSocket framing run on this machine against
// tests/net-http's Python servers. It keeps the namespace (`winsock`) and the class names so the suites in
// tests/net-http build unchanged: this directory is first on their include path.
//
// secure() hands the plain stream back and counts the call, as the original does: a test of the tunnel asks
// for https://127.0.0.1:<plain port>/ and gets the CONNECT, the proxy's 407s and the request inside the tunnel
// for real, with the handshake skipped. The TLS stream the Linux backend really has (libcurl, in
// dil_net_curl.cpp) is tested by net_curl_local_dtest against a TLS server.
#pragma once

#include "dil/net/dil_net_proxy.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <string>

namespace winsock {

using namespace dil::net;
using namespace dil::net::detail;

class Stream : public h1::Stream
{
public:
    explicit Stream(int s) : s_(s) {}
    ~Stream() override
    {
        const int s = s_.exchange(-1);
        if (s >= 0)
            ::close(s);
    }

    long read(uint8_t* buf, size_t n) override
    {
        for (;;)
        {
            const ssize_t got = ::recv(s_, buf, n, 0);
            if (got >= 0)
                return (long)got;
            if (errno == EINTR)
                continue;
            err = (errno == EAGAIN || errno == EWOULDBLOCK) ? Error::Timeout : Error::Io;
            why = closed_ ? "closed" : "recv failed: " + std::to_string(errno);
            return -1;
        }
    }

    bool write(const uint8_t* data, size_t n) override
    {
        size_t at = 0;
        while (at < n)
        {
            const ssize_t k = ::send(s_, data + at, n - at, MSG_NOSIGNAL);
            if (k < 0 && errno == EINTR)
                continue;
            if (k <= 0)
            {
                err = Error::Io;
                why = "send failed: " + std::to_string(errno);
                return false;
            }
            at += (size_t)k;
        }
        return true;
    }

    // From another thread too: shutdown() wakes a recv() blocked in this one on Linux (the descriptor itself is
    // closed by the destructor, so its number is not reused under the reader).
    void close() override
    {
        closed_ = true;
        const int s = s_.load();
        if (s >= 0)
            ::shutdown(s, SHUT_RDWR);
    }

private:
    std::atomic<int>  s_;
    std::atomic<bool> closed_{ false };
};

class Connector : public h1::Connector
{
public:
    int secured = 0;   // how many times TLS was asked for (and skipped)

    h1::Stream* connect(const std::string& host, int port, int connect_ms, int read_ms, Error& err,
                        std::string& why) override
    {
        (void)connect_ms;
        addrinfo hints  = {};
        hints.ai_family   = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* res     = nullptr;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res)
        {
            err = Error::Resolve;
            why = "cannot resolve " + host;
            return nullptr;
        }
        int s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
        if (s < 0 || ::connect(s, res->ai_addr, res->ai_addrlen) != 0)
        {
            freeaddrinfo(res);
            if (s >= 0)
                ::close(s);
            err = Error::Connect;
            why = "cannot connect to " + host + ":" + std::to_string(port);
            return nullptr;
        }
        freeaddrinfo(res);
        if (read_ms > 0)
        {
            timeval t;
            t.tv_sec  = read_ms / 1000;
            t.tv_usec = (read_ms % 1000) * 1000;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
        }
        return new Stream(s);
    }

    h1::Stream* secure(h1::Stream* plain, const std::string&, int, const Tls&, int, Response&, Error&,
                       std::string&) override
    {
        ++secured;
        return plain;
    }
};

} // namespace winsock
