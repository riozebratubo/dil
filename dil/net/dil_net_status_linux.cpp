// dil::net reachability on Linux: NetworkManager over D-Bus where it answers, rtnetlink
// (the default route, and whether its interface has a carrier) where it does not.
//
// NetworkManager is the desktop's own idea of "online": its State and Connectivity say whether the
// internet was reached (a captive portal is not online), Metered says whether the connection is capped, and
// PrimaryConnectionType says what carries it. It is asked on the system bus through DIL's own D-Bus client
// (dil/support/dil_dbus.h). Without it -- a server, a container, a distribution on systemd-networkd or
// connman -- the kernel's routing table is asked: a default route whose interface is up and has a carrier is
// online, and the interface's name and sysfs entries say wifi, ethernet, cellular, a VPN or Bluetooth.
//
// Nothing polls. The watch is one thread waiting on an rtnetlink socket (links, addresses and routes
// moving) and, when NetworkManager is there, its StateChanged and PropertiesChanged signals; what it does is
// tell the core to ask again, once, after the burst of events a cable or a wifi change makes has settled.

#include "dil/net/dil_net.h"

#include "dil/support/dil_dbus.h"

#include <errno.h>
#include <net/if.h>
#include <poll.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <linux/netlink.h>
#include <linux/rtnetlink.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>

namespace dil {
namespace net {
namespace backend {

namespace {

//-----------------------------------------------------------------------------
// NetworkManager
//-----------------------------------------------------------------------------

constexpr const char* kNm     = "org.freedesktop.NetworkManager";
constexpr const char* kNmPath = "/org/freedesktop/NetworkManager";

std::mutex                              g_nm_lock;
dbus::Connection                        g_nm;
std::chrono::steady_clock::time_point   g_nm_retry = std::chrono::steady_clock::time_point::min();

Transport transport_of_nm(const std::string& t)
{
    if (t == "802-11-wireless" || t == "wifi")
        return Transport::Wifi;
    if (t == "802-3-ethernet" || t == "ethernet" || t == "pppoe" || t == "infiniband")
        return Transport::Ethernet;
    if (t == "gsm" || t == "cdma" || t == "wimax" || t == "wwan")
        return Transport::Cellular;
    if (t == "vpn" || t == "wireguard" || t == "tun" || t == "ip-tunnel" || t == "generic")
        return Transport::Vpn;
    if (t == "bluetooth")
        return Transport::Bluetooth;
    return t.empty() ? Transport::Unknown : Transport::Other;
}

// True when NetworkManager answered. A blocking call on the caller's thread (the frame thread), kept short:
// a machine without it says so at once (ServiceUnknown), and is not asked again for half a minute.
bool query_nm(Reachability& out)
{
    std::lock_guard<std::mutex> lock(g_nm_lock);
    const auto now = std::chrono::steady_clock::now();
    if (now < g_nm_retry)
        return false;
    auto give_up = [&]() {
        g_nm.close();
        g_nm_retry = now + std::chrono::seconds(30);
        return false;
    };
    if (!g_nm.connected())
    {
        std::string err;
        if (!g_nm.connect_system(err))
            return give_up();
    }
    dbus::Message call = dbus::Message::method_call(kNm, kNmPath, "org.freedesktop.DBus.Properties", "GetAll",
                                                    { dbus::Value::String(kNm) });
    call.flags |= dbus::kNoAutoStart;
    dbus::Message reply;
    std::string   err;
    if (!g_nm.call(call, reply, err, 1500))
        return give_up();
    if (reply.is_error() || reply.body.empty())
    {
        // ServiceUnknown: no NetworkManager here. Anything else is odd enough to try again soon.
        g_nm_retry = now + std::chrono::seconds(30);
        return false;
    }
    const dbus::Value& props = reply.body[0];
    const dbus::Value* state = props.dict_find("State");
    if (!state)
        return false;
    const dbus::Value* conn  = props.dict_find("Connectivity");
    const dbus::Value* meter = props.dict_find("Metered");
    const dbus::Value* type  = props.dict_find("PrimaryConnectionType");

    const uint64_t s = state->uint();   // 70 global, 60 site, 50 local, 40 connecting, 20 disconnected, 10 asleep
    const uint64_t k = conn ? conn->uint() : 0;   // 4 full, 3 limited, 2 portal, 1 none, 0 unknown
    // "The internet was reached": full connectivity; when NetworkManager's check is off (unknown), a global state.
    out.online = k == 4 || (k == 0 && s >= 70) || (k == 0 && s == 60);
    // 1 yes, 3 guess yes: capped, as a phone's hotspot or a cellular modem is.
    const uint64_t m = meter ? meter->uint() : 0;
    out.metered      = m == 1 || m == 3;
    out.transport    = out.online ? transport_of_nm(type ? type->str() : std::string()) : Transport::None;
    if (out.online && out.transport == Transport::Unknown)
        out.transport = Transport::Other;
    return true;
}

//-----------------------------------------------------------------------------
// rtnetlink
//-----------------------------------------------------------------------------

std::string read_small(const std::string& path)
{
    std::string out;
    if (FILE* f = fopen(path.c_str(), "r"))
    {
        char buf[64];
        if (fgets(buf, sizeof buf, f))
            out = buf;
        fclose(f);
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' '))
        out.pop_back();
    return out;
}

bool path_exists(const std::string& p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}

Transport transport_of_interface(const std::string& name)
{
    const std::string base = "/sys/class/net/" + name;
    if (path_exists(base + "/wireless") || path_exists(base + "/phy80211"))
        return Transport::Wifi;
    if (path_exists(base + "/tun_flags") || name.compare(0, 3, "tun") == 0 || name.compare(0, 3, "tap") == 0 ||
        name.compare(0, 2, "wg") == 0 || name.compare(0, 3, "ppp") == 0 || name.compare(0, 3, "vpn") == 0 ||
        name.compare(0, 5, "ipsec") == 0 || name.compare(0, 9, "tailscale") == 0)
        return Transport::Vpn;
    if (name.compare(0, 2, "ww") == 0 || name.compare(0, 5, "rmnet") == 0 || name.compare(0, 4, "wwan") == 0 ||
        read_small(base + "/device/uevent").find("DEVTYPE=wwan") != std::string::npos)
        return Transport::Cellular;
    if (name.compare(0, 4, "bnep") == 0)
        return Transport::Bluetooth;
    if (name.compare(0, 4, "veth") == 0 || name.compare(0, 6, "docker") == 0 || name.compare(0, 3, "br-") == 0 ||
        name.compare(0, 5, "virbr") == 0)
        return Transport::Other;
    return Transport::Ethernet;
}

// Whether a default route leaves by an interface that is up and has a carrier, and which one.
bool default_route_interface(std::string& name)
{
    const int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0)
        return false;
    struct timeval tv;
    tv.tv_sec  = 1;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    bool         found    = false;
    int          best_metric = 0x7fffffff;
    for (int family : { AF_INET, AF_INET6 })
    {
        struct
        {
            nlmsghdr nh;
            rtgenmsg g;
        } req;
        memset(&req, 0, sizeof req);
        req.nh.nlmsg_len   = NLMSG_LENGTH(sizeof(rtgenmsg));
        req.nh.nlmsg_type  = RTM_GETROUTE;
        req.nh.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
        req.nh.nlmsg_seq   = 1;
        req.g.rtgen_family = (unsigned char)family;
        if (::send(fd, &req, req.nh.nlmsg_len, 0) < 0)
            break;

        bool done = false;
        while (!done)
        {
            char    buf[16384];
            const ssize_t n = recv(fd, buf, sizeof buf, 0);
            if (n <= 0)
                break;
            size_t left = (size_t)n;
            for (nlmsghdr* nh = (nlmsghdr*)buf; NLMSG_OK(nh, left); nh = NLMSG_NEXT(nh, left))
            {
                if (nh->nlmsg_type == NLMSG_DONE || nh->nlmsg_type == NLMSG_ERROR)
                {
                    done = true;
                    break;
                }
                if (nh->nlmsg_type != RTM_NEWROUTE)
                    continue;
                const rtmsg* rm = (const rtmsg*)NLMSG_DATA(nh);
                if (rm->rtm_dst_len != 0 || rm->rtm_table != RT_TABLE_MAIN || rm->rtm_type != RTN_UNICAST)
                    continue;
                int oif = 0, metric = 0;
                size_t alen = RTM_PAYLOAD(nh);
                for (const rtattr* a = RTM_RTA(rm); RTA_OK(a, alen); a = RTA_NEXT(a, alen))
                {
                    if (a->rta_type == RTA_OIF && RTA_PAYLOAD(a) >= sizeof(int))
                        memcpy(&oif, RTA_DATA(a), sizeof oif);
                    else if (a->rta_type == RTA_PRIORITY && RTA_PAYLOAD(a) >= sizeof(int))
                        memcpy(&metric, RTA_DATA(a), sizeof metric);
                }
                if (oif <= 0 || metric >= best_metric)
                    continue;
                char ifname[IF_NAMESIZE] = {};
                if (!if_indextoname((unsigned)oif, ifname))
                    continue;
                // Up, and with a carrier: a cable that is out leaves the route in the table for a while.
                const std::string base = std::string("/sys/class/net/") + ifname;
                const std::string oper = read_small(base + "/operstate");
                const std::string car  = read_small(base + "/carrier");
                if ((!oper.empty() && oper != "up" && oper != "unknown") || car == "0")
                    continue;
                best_metric = metric;
                name        = ifname;
                found       = true;
            }
        }
    }
    close(fd);
    return found;
}

} // namespace

bool reachability(Reachability& out)
{
    Reachability nm;
    if (query_nm(nm))
    {
        out.online    = nm.online;
        out.metered   = nm.metered;
        out.transport = nm.transport;
        return true;
    }
    std::string ifname;
    if (default_route_interface(ifname))
    {
        out.online    = true;
        out.metered   = false;   // the kernel does not know what a connection costs
        out.transport = transport_of_interface(ifname);
        return true;
    }
    // A routing table that says there is no way out is an answer (a container with no network says it too:
    // there is nothing to reach).
    out.online    = false;
    out.metered   = false;
    out.transport = Transport::None;
    return true;
}

//-----------------------------------------------------------------------------
// When to ask again
//-----------------------------------------------------------------------------

namespace {

struct Watch
{
    void (*changed)() = nullptr;
    std::thread       thread;
    int               stop_fd = -1;
    bool              running = false;
};

// Never destroyed: a watch still running at exit (the core never unwatched) must not take the process down
// with a joinable std::thread's destructor.
Watch& g_watch = *new Watch;

void watch_loop(void (*changed)(), int stop_fd)
{
    // rtnetlink: links, addresses and routes moving.
    int nl = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
    if (nl >= 0)
    {
        sockaddr_nl sa;
        memset(&sa, 0, sizeof sa);
        sa.nl_family = AF_NETLINK;
        sa.nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR | RTMGRP_IPV4_ROUTE | RTMGRP_IPV6_ROUTE;
        if (bind(nl, (sockaddr*)&sa, sizeof sa) < 0)
        {
            close(nl);
            nl = -1;
        }
    }

    // NetworkManager's signals, when it is on the system bus.
    dbus::Connection bus;
    std::string      err;
    bool             have_bus = false;
    {
        // Only keep the bus when NetworkManager is there: a connection for nothing is a socket for nothing.
        if (bus.connect_system(err))
        {
            dbus::Message call = dbus::Message::method_call("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                            "org.freedesktop.DBus", "NameHasOwner",
                                                            { dbus::Value::String(kNm) });
            dbus::Message reply;
            if (bus.call(call, reply, err, 1000) && !reply.is_error() && !reply.body.empty() &&
                reply.body[0].boolean())
                have_bus = true;
        }
    }
    std::atomic<bool> signalled{ false };
    if (have_bus)
    {
        bus.add_match("type='signal',sender='" + std::string(kNm) + "',path='" + kNmPath + "'",
                      [&signalled](const dbus::Message&) { signalled.store(true); });
    }

    for (;;)
    {
        struct pollfd fds[3];
        int           n = 0;
        fds[n++] = { stop_fd, POLLIN, 0 };
        const int nl_at = nl >= 0 ? n : -1;
        if (nl >= 0)
            fds[n++] = { nl, POLLIN, 0 };
        const int bus_at = have_bus && bus.connected() ? n : -1;
        if (bus_at >= 0)
            fds[n++] = { bus.fd(), POLLIN, 0 };
        const int r = poll(fds, (nfds_t)n, -1);
        if (r < 0 && errno == EINTR)
            continue;
        if (r < 0 || (fds[0].revents & POLLIN))
            break;
        bool moved = false;
        if (nl_at >= 0 && (fds[nl_at].revents & POLLIN))
        {
            char buf[8192];
            while (recv(nl, buf, sizeof buf, 0) > 0)
                moved = true;
        }
        if (bus_at >= 0 && (fds[bus_at].revents & (POLLIN | POLLHUP | POLLERR)))
        {
            if (!bus.dispatch())
                have_bus = false;
            if (signalled.exchange(false))
                moved = true;
        }
        if (!moved)
            continue;
        // A cable or a wifi change is a burst of events: let it settle, then say so once.
        for (;;)
        {
            struct pollfd settle[2] = { { stop_fd, POLLIN, 0 }, { nl, POLLIN, 0 } };
            const int     s         = poll(settle, nl >= 0 ? 2 : 1, 250);
            if (s <= 0)
                break;
            if (settle[0].revents & POLLIN)
            {
                if (nl >= 0)
                    close(nl);
                return;
            }
            char buf[8192];
            while (nl >= 0 && recv(nl, buf, sizeof buf, 0) > 0)
            {
            }
        }
        if (changed)
            changed();
    }
    if (nl >= 0)
        close(nl);
}

} // namespace

void watch_reachability(void (*changed)())
{
    if (g_watch.running)
        return;
    g_watch.changed = changed;
    g_watch.stop_fd = eventfd(0, EFD_CLOEXEC);
    if (g_watch.stop_fd < 0)
        return;
    g_watch.running = true;
    g_watch.thread  = std::thread(watch_loop, changed, g_watch.stop_fd);
}

void unwatch_reachability()
{
    if (!g_watch.running)
        return;
    const uint64_t one = 1;
    ssize_t        r   = write(g_watch.stop_fd, &one, sizeof one);
    (void)r;
    // Joined: no changed() runs after this returns, and the thread and its sockets are gone.
    if (g_watch.thread.joinable())
        g_watch.thread.join();
    close(g_watch.stop_fd);
    g_watch.stop_fd = -1;
    g_watch.changed = nullptr;
    g_watch.running = false;
}

// Nothing polls and nothing costs anything between events, so there is nothing to park.
void reachability_foreground(bool) {}

} // namespace backend
} // namespace net
} // namespace dil
