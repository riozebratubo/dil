// dil::net::tcp::Socket's writes (dil/net/dil_net_tcp.cpp) when the kernel takes
// them a piece at a time, as Android's does once its send buffer is full: every
// byte arrives, once and in order, whether it was one large write or many queued
// behind ones the kernel refused for now.
//
//   .\tests\net-core\tcp-send-test.ps1
//
// Windows' loopback takes any write whole, so send() is made to act like that
// kernel here: every call through ws2_32's import (__imp_send, which a call to
// send() compiles to) goes to piecewise_send(), which passes on at most 16 KB and
// now and then says WSAEWOULDBLOCK. A plain socket on 127.0.0.1 reads it all.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include "dil/net/dil_net_tcp.h"

#include <stdio.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace dil {
// What dil_net_tcp.cpp needs of the runtime: waking the host, and the frame
// task that delivers its events, which this test runs by hand.
void (*g_frame_hook)() = nullptr;
void wake_host() {}
void add_frame_task_hook(void (*f)()) { g_frame_hook = f; }
} // namespace dil

namespace {

typedef int(WSAAPI* SendFn)(SOCKET, const char*, int, int);

std::atomic<int> g_calls{ 0 };
std::atomic<int> g_refused{ 0 };

int WSAAPI piecewise_send(SOCKET s, const char* buf, int len, int flags)
{
    static const SendFn real = (SendFn)::GetProcAddress(::GetModuleHandleW(L"ws2_32.dll"), "send");
    if (++g_calls % 7 == 0)
    {
        ++g_refused;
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

// The byte at offset i of everything written: no two nearby offsets alike, so a
// piece sent twice, dropped or out of order shows.
char byte_at(size_t i) { return (char)(i * 7 + i / 251); }

// Connects a Socket to a listener on 127.0.0.1, writes `total` bytes in writes
// of `chunk`, and reads them back on the other end.
void round_trip(size_t total, size_t chunk, const std::string& what)
{
    SOCKET ls = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a = {};
    a.sin_family      = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ::bind(ls, (sockaddr*)&a, sizeof(a));
    ::listen(ls, 1);
    int al = sizeof(a);
    ::getsockname(ls, (sockaddr*)&a, &al);

    std::atomic<size_t> got{ 0 };
    std::atomic<bool>   bad{ false };
    std::thread reader([&] {
        SOCKET c = ::accept(ls, nullptr, nullptr);
        std::vector<char> b(8192);
        size_t at = 0;
        while (at < total)
        {
            const int n = ::recv(c, b.data(), (int)b.size(), 0);
            if (n <= 0)
                break;
            for (int i = 0; i < n; ++i, ++at)
                if (b[(size_t)i] != byte_at(at))
                    bad = true;
            got = at;
        }
        ::closesocket(c);
    });

    std::atomic<bool> up{ false };
    dil::net::tcp::Events ev;
    ev.on_connected = [&] { up = true; };
    auto s = dil::net::tcp::Socket::connect("127.0.0.1", ntohs(a.sin_port), {}, ev);
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    auto pump = [&] {
        if (dil::g_frame_hook)
            dil::g_frame_hook();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return std::chrono::steady_clock::now() < give_up;
    };
    while (!up && pump())
    {
    }
    check(up, what + ": connects");

    std::string data(total, '\0');
    for (size_t i = 0; i < total; ++i)
        data[i] = byte_at(i);
    const int calls_before = g_calls;
    bool sent = true;
    for (size_t at = 0; at < total; at += chunk)
        sent = s->send(data.substr(at, chunk)) && sent;
    check(sent, what + ": every write is taken");
    while (got < total && pump())
    {
    }
    reader.join();
    s->close();
    ::closesocket(ls);

    check(got == total, what + ": every byte arrives (" + std::to_string(got) + " of " + std::to_string(total) + ")");
    check(!bad, what + ": once each, in order");
    check(g_calls - calls_before > (int)(total / 16384), what + ": in pieces, some refused");
}

// A name lookup that takes its time, as getaddrinfo() does on a bad network:
// "slow.invalid" answers after 3 s, anything else as it would.
typedef int(WSAAPI* LookupFn)(PCSTR, PCSTR, const ADDRINFOA*, PADDRINFOA*);
std::atomic<int> g_slow_done{ 0 };

int WSAAPI slow_getaddrinfo(PCSTR name, PCSTR service, const ADDRINFOA* hints, PADDRINFOA* out)
{
    static const LookupFn real = (LookupFn)::GetProcAddress(::GetModuleHandleW(L"ws2_32.dll"), "getaddrinfo");
    if (name && std::string(name) == "slow.invalid")
    {
        std::this_thread::sleep_for(std::chrono::seconds(3));
        ++g_slow_done;
        return real("127.0.0.1", service, hints, out);
    }
    return real(name, service, hints, out);
}

// close() while the socket's thread is inside the lookup: back at once, not
// after the lookup (review 2026-11-04b: it joined the thread, holding the
// frame thread for a DNS timeout), and the thread, let go, touches nothing of
// the freed socket when the lookup comes back.
void close_during_lookup()
{
    bool heard = false;
    dil::net::tcp::Events ev;
    ev.on_closed = [&](const std::string&) { heard = true; };
    auto s = dil::net::tcp::Socket::connect("slow.invalid", 9, {}, ev);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));   // inside the lookup by now
    const auto t0 = std::chrono::steady_clock::now();
    s->close();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    s.reset();   // the socket is freed while its thread still waits on the name
    check(ms < 500, "close() during a slow lookup returns at once (" + std::to_string(ms) + " ms)");
    // The lookup comes back to a socket that is gone: nothing may happen.
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (g_slow_done == 0 && std::chrono::steady_clock::now() < give_up)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    if (dil::g_frame_hook)
        dil::g_frame_hook();
    check(g_slow_done == 1, "the abandoned lookup finished on its own");
    check(!heard, "...and said nothing: the socket was closed by the app");
}

} // namespace

// Every call of send() in this program goes through this pointer.
extern "C" SendFn __imp_send = &piecewise_send;
extern "C" LookupFn __imp_getaddrinfo = &slow_getaddrinfo;

int main()
{
    WSADATA w;
    ::WSAStartup(MAKEWORD(2, 2), &w);

    round_trip((size_t)8 << 20, (size_t)8 << 20, "8 MB in one write");
    round_trip((size_t)2 << 20, 10000, "2 MB in writes of 10,000");
    round_trip(100, 1, "100 writes of a byte");
    check(g_refused > 0, "the kernel refused some (WSAEWOULDBLOCK)");
    close_during_lookup();

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
