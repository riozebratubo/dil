// dil::net::udp::interfaces() -- the device's IPv4 interface addresses.
// getifaddrs on Android (API 24+, the DIL minimum) and GetAdaptersAddresses on
// Windows. Linked only by an app that calls it.

#include "dil/net/dil_net_udp.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace dil {
namespace net {
namespace udp {

namespace {

std::string dotted(uint32_t network_order)
{
    char        buf[32] = {};
    in_addr     a;
    a.s_addr = network_order;
    inet_ntop(AF_INET, &a, buf, sizeof buf);
    return buf;
}

uint32_t mask_of(unsigned prefix)
{
    return prefix == 0 ? 0 : htonl(prefix >= 32 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> prefix));
}

} // namespace

std::vector<Interface> interfaces()
{
    std::vector<Interface> out;

#ifdef _WIN32
    ULONG size = 16 * 1024;
    std::vector<char> buf;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 3 && rc == ERROR_BUFFER_OVERFLOW; ++tries)
    {
        buf.assign(size, 0);
        rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                               GAA_FLAG_SKIP_DNS_SERVER,
                                  nullptr, (IP_ADAPTER_ADDRESSES*)buf.data(), &size);
    }
    if (rc != NO_ERROR)
        return out;
    for (IP_ADAPTER_ADDRESSES* a = (IP_ADAPTER_ADDRESSES*)buf.data(); a; a = a->Next)
    {
        for (IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u; u = u->Next)
        {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET)
                continue;
            const uint32_t addr = ((sockaddr_in*)u->Address.lpSockaddr)->sin_addr.s_addr;
            const uint32_t mask = mask_of(u->OnLinkPrefixLength);
            Interface      i;
            char           name[256] = {};
            WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, name, sizeof name - 1, nullptr, nullptr);
            i.name      = name;
            i.address   = dotted(addr);
            i.netmask   = dotted(mask);
            i.up        = a->OperStatus == IfOperStatusUp;
            i.loopback  = a->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
            if (!i.loopback)
                i.broadcast = dotted(addr | ~mask);
            out.push_back(i);
        }
    }
#else
    ifaddrs* head = nullptr;
    if (getifaddrs(&head) != 0)
        return out;
    for (ifaddrs* a = head; a; a = a->ifa_next)
    {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET)
            continue;
        Interface i;
        i.name     = a->ifa_name ? a->ifa_name : "";
        i.address  = dotted(((sockaddr_in*)a->ifa_addr)->sin_addr.s_addr);
        if (a->ifa_netmask)
            i.netmask = dotted(((sockaddr_in*)a->ifa_netmask)->sin_addr.s_addr);
        i.up       = (a->ifa_flags & IFF_UP) != 0;
        i.loopback = (a->ifa_flags & IFF_LOOPBACK) != 0;
        if ((a->ifa_flags & IFF_BROADCAST) && a->ifa_broadaddr)
            i.broadcast = dotted(((sockaddr_in*)a->ifa_broadaddr)->sin_addr.s_addr);
        out.push_back(i);
    }
    freeifaddrs(head);
#endif
    return out;
}

} // namespace udp
} // namespace net
} // namespace dil
