// dil::net::udp -- datagram sockets, and the addresses this device has.
//
// What an mDNS/broadcast discovery needs and HTTP cannot do: send a packet to
// an address and hear who answers. Optional, like the rest of dil::net: an app
// that names nothing here links neither of the two translation units.
//
//     auto sock = dil::net::udp::Socket::open({}, [](const udp::Datagram& d) {
//         // on the frame thread: d.from_host, d.from_port, d.bytes
//     });
//     sock->send("224.0.0.251", 5353, query);       // no join needed to *send*
//     ...
//     sock->close();                                // or drop the last reference
//
// Everything a callback does runs on the frame thread (through the same
// frame-task hook the rest of dil::net uses); the socket's own thread only
// reads and queues. IPv4 only, which is what the LAN this is for speaks.
//
// interfaces() lists the device's IPv4 interface addresses -- the /24 a sweep
// covers, or the address a multicast group is joined on.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dil {
namespace net {
namespace udp {

struct Options
{
    int         bind_port = 0;        // 0 = any free port
    std::string bind_address;         // "" = every interface
    bool        reuse     = false;    // SO_REUSEADDR: share the port (mDNS 5353)
    bool        broadcast = false;    // may send to a broadcast address
    std::string join_group;           // "" = none; else an IPv4 multicast group to join
    std::string join_interface;       // the local address to join it on ("" = the system's choice)
};

struct Datagram
{
    std::string from_host;   // dotted quad
    int         from_port = 0;
    std::string bytes;
};

class Socket
{
public:
    using Handler = std::function<void(const Datagram&)>;

    // Null, and `*error` set, when the socket could not be made or bound.
    // `on_datagram` runs on the frame thread.
    static std::shared_ptr<Socket> open(const Options& options, Handler on_datagram,
                                        std::string* error = nullptr);

    virtual ~Socket() {}

    // The port this socket is bound to (what `bind_port = 0` became).
    virtual int local_port() const = 0;

    // False when the host is not a dotted IPv4 address or the send failed.
    // Names are not resolved here: a discovery knows the addresses it wants.
    virtual bool send(const std::string& host, int port, const std::string& bytes) = 0;

    // Stops the thread and drops what was queued. After it returns no handler
    // runs again. Safe to call twice; the destructor calls it.
    virtual void close() = 0;
};

//-----------------------------------------------------------------------------

struct Interface
{
    std::string name;
    std::string address;    // dotted quad
    std::string netmask;    // dotted quad
    std::string broadcast;  // dotted quad ("" for a point-to-point or loopback interface)
    bool        up       = false;
    bool        loopback = false;
};

// The IPv4 addresses this device has, one entry each, loopback included and
// marked. Empty when the platform will not say.
std::vector<Interface> interfaces();

} // namespace udp
} // namespace net
} // namespace dil
