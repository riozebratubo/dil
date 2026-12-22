// dil::net::tcp::Server (dil/net/dil_net_tcp.cpp): listening, handing each
// connection over as a Socket before it reads, a connection nobody keeps being
// closed, a port in use failing in listen() itself, and a Socket's queued(),
// peer() and on_drained.
//
//   .\tests\net-core\tcp-server-test.ps1
//
// send() is made to take at most 16 KB a call and now and then refuse
// (WSAEWOULDBLOCK), as tcp_send_test.cpp does, so a large write leaves bytes
// queued and on_drained has something to report.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include "dil/net/dil_net_tcp.h"

#include <stdio.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace dil {
void (*g_frame_hook)() = nullptr;
void wake_host() {}
void add_frame_task_hook(void (*f)()) { g_frame_hook = f; }
} // namespace dil

namespace {

typedef int(WSAAPI* SendFn)(SOCKET, const char*, int, int);

std::atomic<int> g_calls{ 0 };

int WSAAPI piecewise_send(SOCKET s, const char* buf, int len, int flags)
{
    static const SendFn real = (SendFn)::GetProcAddress(::GetModuleHandleW(L"ws2_32.dll"), "send");
    if (++g_calls % 7 == 0)
    {
        ::WSASetLastError(WSAEWOULDBLOCK);
        return SOCKET_ERROR;
    }
    return real(s, buf, len < 16384 ? len : 16384, flags);
}

int checks = 0, failures = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

// Runs the frame task until `done` or 10 s; false on the timeout.
template <class F> bool pump_until(F done)
{
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!done())
    {
        if (dil::g_frame_hook)
            dil::g_frame_hook();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (std::chrono::steady_clock::now() > give_up)
            return false;
    }
    return true;
}

using namespace dil::net;

void echo_and_drain()
{
    std::vector<std::shared_ptr<tcp::Socket>> kept;
    std::string                               server_got;
    std::string                               server_peer;
    int                                       drained = 0;
    std::string err;
    auto server = tcp::Server::listen(0, tcp::ServerOptions(), [&](std::shared_ptr<tcp::Socket> c) {
        check(c->state() == tcp::State::Connected, "an accepted connection is Connected");
        server_peer = c->peer();
        tcp::Events ev;
        ev.on_data = [&, raw = c.get()](const std::string& b) {
            server_got += b;
            if (server_got == "ping")
                raw->send("pong");
            if (server_got == "pingbig")
            {
                // 4 MB through a send() that takes 16 KB at a time: queued
                // until the socket thread has flushed it.
                raw->send(std::string((size_t)4 << 20, 'x'));
                check(raw->queued() > 0, "a large write is left queued");
            }
        };
        ev.on_drained = [&] { ++drained; };
        c->set_events(ev);
        kept.push_back(c);
    }, &err);
    check(server != nullptr, "listen on port 0 (" + err + ")");
    if (!server)
        return;
    check(server->port() > 0, "port 0 picks a port");
    check(server->address() == "127.0.0.1", "loopback by default");

    std::string client_got;
    bool        up = false;
    tcp::Events ev;
    ev.on_connected = [&] { up = true; };
    ev.on_data      = [&](const std::string& b) { client_got += b; };
    auto client     = tcp::Socket::connect("127.0.0.1", server->port(), {}, ev);
    check(pump_until([&] { return up; }), "the client connects");
    check(client->peer() == "127.0.0.1:" + std::to_string(server->port()), "the client's peer is the server: " + client->peer());
    client->send("ping");
    check(pump_until([&] { return client_got == "pong"; }), "the server hears the client and answers");
    check(kept.size() == 1, "on_accept ran once");
    check(server_peer.rfind("127.0.0.1:", 0) == 0, "the server's peer is the client: " + server_peer);

    client->send("big");
    check(pump_until([&] { return client_got.size() == 4 + ((size_t)4 << 20); }), "4 MB arrives");
    check(pump_until([&] { return drained == 1; }), "on_drained once the queue empties");
    check(kept[0]->queued() == 0, "nothing queued after on_drained");

    // The server closing its end: the client hears it.
    std::string why = "-";
    client->set_events(tcp::Events{ nullptr, nullptr, [&](const std::string& w) { why = w; }, nullptr });
    kept.clear();
    check(pump_until([&] { return why != "-"; }), "dropping the server's Socket closes the connection");
    server->close();
}

void unkept_connection_is_closed()
{
    auto server = tcp::Server::listen(0, tcp::ServerOptions(), [](std::shared_ptr<tcp::Socket>) {});
    check(server != nullptr, "listen");
    if (!server)
        return;
    bool        closed = false;
    tcp::Events ev;
    ev.on_closed = [&](const std::string&) { closed = true; };
    auto client  = tcp::Socket::connect("127.0.0.1", server->port(), {}, ev);
    check(pump_until([&] { return closed; }), "a connection on_accept does not keep is closed");
}

void port_in_use()
{
    auto first = tcp::Server::listen(0, tcp::ServerOptions(), [](std::shared_ptr<tcp::Socket>) {});
    check(first != nullptr, "listen");
    if (!first)
        return;
    std::string err;
    auto second = tcp::Server::listen(first->port(), tcp::ServerOptions(), [](std::shared_ptr<tcp::Socket>) {}, &err);
    check(second == nullptr, "a second listen on the same port fails");
    check(err.find("in use") != std::string::npos, "and says the port is in use: " + err);
    tcp::ServerOptions bad;
    bad.address = "not-an-address";
    check(tcp::Server::listen(0, bad, [](std::shared_ptr<tcp::Socket>) {}, &err) == nullptr, "a bad address fails");

    // Closed, the port is free again and nothing more is accepted.
    const int port = first->port();
    first->close();
    first.reset();
    auto again = tcp::Server::listen(port, tcp::ServerOptions(), [](std::shared_ptr<tcp::Socket>) {}, &err);
    check(again != nullptr, "the port is free once the server closed (" + err + ")");
}

} // namespace

extern "C" SendFn __imp_send = &piecewise_send;

int main()
{
    echo_and_drain();
    unkept_connection_is_closed();
    port_in_use();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
