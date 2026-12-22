// The host stand-in for the phone's sockets: an h1::Connector over
// Winsock, so the portable HTTP/1.1 client, the CONNECT tunnel, the proxy
// authentication and the WebSocket framing run on this machine against
// tests/net-http's Python servers.
//
// secure() is the one thing it cannot do -- there is no TLS here -- so it
// hands the plain stream back and records that it was asked. A test of the
// tunnel therefore asks for https://127.0.0.1:<plain port>/: the CONNECT, the
// proxy's 407s and the request inside the tunnel are all real; only the
// handshake is skipped. TLS itself is the platform's and is checked on the
// phone.
#pragma once

#include "dil/net/dil_net_proxy.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
// The same connector over BSD sockets (Linux, the Mac): the names Winsock uses, mapped.
#include <errno.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define SD_BOTH SHUT_RDWR
#define WSAETIMEDOUT EAGAIN
inline int closesocket(SOCKET s) { return ::close(s); }
inline int WSAGetLastError() { return errno == EWOULDBLOCK ? EAGAIN : errno; }
#endif

#include <atomic>
#include <string>

namespace winsock {

using namespace dil::net;
using namespace dil::net::detail;

class Stream : public h1::Stream
{
public:
    explicit Stream(SOCKET s)
        : s_(s)
    {
    }
    ~Stream() override
    {
        const SOCKET s = s_.exchange(INVALID_SOCKET);
        if (s != INVALID_SOCKET)
            closesocket(s);
    }

    long read(uint8_t* buf, size_t n) override
    {
        const int got = recv(s_, (char*)buf, (int)n, 0);
        if (got >= 0)
            return got;
        const int e = WSAGetLastError();
        err = e == WSAETIMEDOUT ? Error::Timeout : Error::Io;
        why = closed_ ? "closed" : "recv failed: " + std::to_string(e);
        return -1;
    }

    bool write(const uint8_t* data, size_t n) override
    {
        size_t at = 0;
        while (at < n)
        {
            const int k = send(s_, (const char*)data + at, (int)(n - at), 0);
            if (k <= 0)
            {
                err = Error::Io;
                why = "send failed: " + std::to_string(WSAGetLastError());
                return false;
            }
            at += (size_t)k;
        }
        return true;
    }

    // From another thread too. On Windows only closesocket() wakes a recv
    // blocked in another thread (shutdown() does not), which is also what
    // java.net.Socket.close() does on the phone.
    void close() override
    {
        closed_        = true;
        const SOCKET s = s_.exchange(INVALID_SOCKET);
        if (s != INVALID_SOCKET)
        {
            shutdown(s, SD_BOTH);
            closesocket(s);
        }
    }

private:
    std::atomic<SOCKET> s_;
    std::atomic<bool> closed_{ false };
};

class Connector : public h1::Connector
{
public:
    int secured = 0;   // how many times TLS was asked for (and skipped)

    h1::Stream* connect(const std::string& host, int port, int connect_ms, int read_ms, Error& err,
                        std::string& why) override
    {
#ifdef _WIN32
        static bool started = false;
        if (!started)
        {
            WSADATA d;
            WSAStartup(MAKEWORD(2, 2), &d);
            started = true;
        }
#endif
        addrinfo hints = {};
        hints.ai_family   = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* res     = nullptr;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res)
        {
            err = Error::Resolve;
            why = "cannot resolve " + host;
            return nullptr;
        }
        SOCKET s = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
        (void)connect_ms;
        if (s == INVALID_SOCKET || ::connect(s, res->ai_addr, (int)res->ai_addrlen) != 0)
        {
            freeaddrinfo(res);
            if (s != INVALID_SOCKET)
                closesocket(s);
            err = Error::Connect;
            why = "cannot connect to " + host + ":" + std::to_string(port);
            return nullptr;
        }
        freeaddrinfo(res);
        if (read_ms > 0)
        {
#ifdef _WIN32
            DWORD t = (DWORD)read_ms;
#else
            timeval t{ read_ms / 1000, (read_ms % 1000) * 1000 };
#endif
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&t, sizeof t);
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
