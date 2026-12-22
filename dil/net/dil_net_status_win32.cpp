// dil::net reachability on Windows: the Network List Manager for the answer,
// iphlpapi's change notifications for the question.
//
// The preview tells the truth about the machine it is running on, so a screen
// that shows "offline" shows it because the laptop's wifi is off -- and the
// preview panel can then override it with a value of its own to see the other
// states without unplugging anything (dil::net::simulate_status(), which is
// the core's, not this file's).
//
// NLM is the same thing the taskbar's network icon reads, connectivity and
// cost included, so "metered" here means what Windows means by it. The
// transport is the interface the route to the outside would take.
//
// Nothing polls. NotifyIpInterfaceChange and NotifyRouteChange2 call back on a
// thread-pool thread when an interface or the default route moves, which is
// what happens when wifi goes off, a cable is pulled or a VPN comes up; all
// the callback does is tell the core to ask again on the next frame.

#include "dil/net/dil_net.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

// winsock2 before iphlpapi, which is written expecting it; ipifcons for the
// IF_TYPE_* numbers that say what kind of adapter a route leaves by.
#include <winsock2.h>
#include <ws2tcpip.h>

#include <iphlpapi.h>
#include <ipifcons.h>
#include <netlistmgr.h>
#include <objbase.h>

#include <stdlib.h>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "ws2_32.lib")

namespace dil {
namespace net {
namespace backend {

namespace {

// COM, for as long as one query takes. The preview's frame thread may or may
// not have initialised COM already, and it is not this file's business which:
// RPC_E_CHANGED_MODE means somebody else got there first with the other
// apartment model, which is fine -- NLM works in both -- and the only thing
// that matters is not calling CoUninitialize() on somebody else's
// initialisation.
struct Com
{
    bool ours = false;

    Com()
    {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ours             = SUCCEEDED(hr);
    }
    ~Com()
    {
        if (ours)
            CoUninitialize();
    }

    Com(const Com&)            = delete;
    Com& operator=(const Com&) = delete;
};

// Which interface a packet to the outside would leave by, as a transport.
// GetBestInterfaceEx is a route lookup, not a connection: nothing is sent.
Transport route_transport()
{
    sockaddr_in dest;
    memset(&dest, 0, sizeof(dest));
    dest.sin_family      = AF_INET;
    dest.sin_addr.s_addr = htonl(0x08080808);   // any address that is not local

    DWORD index = 0;
    if (GetBestInterfaceEx((sockaddr*)&dest, &index) != NO_ERROR || index == 0)
        return Transport::Unknown;

    ULONG size = 16 * 1024;
    void* mem  = malloc(size);
    if (!mem)
        return Transport::Unknown;

    const ULONG flags = GAA_FLAG_SKIP_UNICAST | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                        GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME;
    ULONG rc = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, (IP_ADAPTER_ADDRESSES*)mem, &size);
    if (rc == ERROR_BUFFER_OVERFLOW)
    {
        void* bigger = realloc(mem, size);
        if (!bigger)
        {
            free(mem);
            return Transport::Unknown;
        }
        mem = bigger;
        rc  = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, (IP_ADAPTER_ADDRESSES*)mem, &size);
    }
    if (rc != NO_ERROR)
    {
        free(mem);
        return Transport::Unknown;
    }

    Transport found = Transport::Unknown;
    for (IP_ADAPTER_ADDRESSES* a = (IP_ADAPTER_ADDRESSES*)mem; a; a = a->Next)
    {
        if (a->IfIndex != index && a->Ipv6IfIndex != index)
            continue;
        switch (a->IfType)
        {
        case IF_TYPE_IEEE80211:       found = Transport::Wifi;      break;
        case IF_TYPE_ETHERNET_CSMACD: found = Transport::Ethernet;  break;
        case IF_TYPE_WWANPP:
        case IF_TYPE_WWANPP2:         found = Transport::Cellular;  break;
        case IF_TYPE_TUNNEL:
        case IF_TYPE_PPP:             found = Transport::Vpn;       break;
        default:                      found = Transport::Other;     break;
        }
        break;
    }

    free(mem);
    return found;
}

} // namespace

bool reachability(Reachability& out)
{
    Com com;

    INetworkListManager* nlm = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL,
                                  IID_INetworkListManager, (void**)&nlm);
    if (FAILED(hr) || !nlm)
        return false;

    NLM_CONNECTIVITY connectivity = NLM_CONNECTIVITY_DISCONNECTED;
    hr                            = nlm->GetConnectivity(&connectivity);
    if (FAILED(hr))
    {
        nlm->Release();
        return false;
    }

    out.online = (connectivity & (NLM_CONNECTIVITY_IPV4_INTERNET | NLM_CONNECTIVITY_IPV6_INTERNET)) != 0;

    // What Windows charges for this connection. Anything other than
    // "unrestricted" is metered as far as an app is concerned -- a fixed
    // allowance, a variable rate, over the limit, congested or roaming.
    out.metered               = false;
    INetworkCostManager* cost = nullptr;
    if (SUCCEEDED(nlm->QueryInterface(IID_INetworkCostManager, (void**)&cost)) && cost)
    {
        DWORD value = NLM_CONNECTION_COST_UNKNOWN;
        if (SUCCEEDED(cost->GetCost(&value, nullptr)))
        {
            const DWORD paid = NLM_CONNECTION_COST_FIXED | NLM_CONNECTION_COST_VARIABLE |
                               NLM_CONNECTION_COST_OVERDATALIMIT |
                               NLM_CONNECTION_COST_CONGESTED | NLM_CONNECTION_COST_ROAMING;
            out.metered = (value & paid) != 0;
        }
        cost->Release();
    }

    nlm->Release();

    out.transport = out.online ? route_transport() : Transport::None;
    return true;
}

//-----------------------------------------------------------------------------
// When to ask again
//-----------------------------------------------------------------------------

namespace {

struct Watch
{
    void (*changed)()      = nullptr;
    HANDLE interfaces      = nullptr;
    HANDLE routes          = nullptr;
    bool   running         = false;
};

Watch g_watch;

// Both callbacks arrive on a thread-pool thread and do the same nothing: set a
// flag and wake the host. Everything that needs COM, or a frame, happens on
// the frame thread afterwards.
void CALLBACK on_interface(void*, MIB_IPINTERFACE_ROW*, MIB_NOTIFICATION_TYPE)
{
    if (g_watch.changed)
        g_watch.changed();
}

void CALLBACK on_route(void*, MIB_IPFORWARD_ROW2*, MIB_NOTIFICATION_TYPE)
{
    if (g_watch.changed)
        g_watch.changed();
}

} // namespace

void watch_reachability(void (*changed)())
{
    if (g_watch.running)
        return;
    g_watch.changed = changed;
    g_watch.running = true;

    // An interface changing covers wifi going off and a cable being pulled;
    // the default route changing covers a VPN coming up and a network becoming
    // the one traffic actually leaves by.
    if (NotifyIpInterfaceChange(AF_UNSPEC, &on_interface, nullptr, FALSE, &g_watch.interfaces) !=
        NO_ERROR)
        g_watch.interfaces = nullptr;
    if (NotifyRouteChange2(AF_UNSPEC, &on_route, nullptr, FALSE, &g_watch.routes) != NO_ERROR)
        g_watch.routes = nullptr;
}

void unwatch_reachability()
{
    if (!g_watch.running)
        return;

    // CancelMibChangeNotify2 does not return until every callback in flight has
    // finished, so after these two nothing can call changed() again.
    if (g_watch.interfaces)
        CancelMibChangeNotify2(g_watch.interfaces);
    if (g_watch.routes)
        CancelMibChangeNotify2(g_watch.routes);

    g_watch.interfaces = nullptr;
    g_watch.routes     = nullptr;
    g_watch.changed    = nullptr;
    g_watch.running    = false;
}

// Nothing to do with it here: iphlpapi calls back when something moves and
// costs nothing in between, so there is no poll to stop while the preview's
// window is behind another one.
void reachability_foreground(bool) {}

} // namespace backend
} // namespace net
} // namespace dil
