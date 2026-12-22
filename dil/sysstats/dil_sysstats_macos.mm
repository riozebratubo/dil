// dil::sysstats on macOS (see dil_sysstats.h). From an app's macOS
// server's SysMonitor, which ran it; written here without a Mac to try it on.
//
// The memory figure is Activity Monitor's "Memory Used": app memory
// (anonymous pages less purgeable ones), wired and compressed. macOS gives a
// program no GPU or disk load without a private framework: both stay -1.
// Charging is "on mains", which is what IOPowerSources says plainly.

#import <Foundation/Foundation.h>
#import <IOKit/ps/IOPSKeys.h>
#import <IOKit/ps/IOPowerSources.h>

#include <mach/mach.h>
#include <mach/mach_host.h>
#include <net/if.h>
#include <net/route.h>
#include <sys/socket.h>
#include <sys/sysctl.h>

#include <chrono>
#include <cstdint>
#include <vector>

#include "dil/sysstats/dil_sysstats.h"

namespace dil {
namespace sysstats {

namespace {

int clamp_percent(double v)
{
    if (v < 0)
        return 0;
    if (v > 100)
        return 100;
    return (int)(v + 0.5);
}

double now_s()
{
    using namespace std::chrono;
    return duration_cast<duration<double>>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

struct Sampler::Impl
{
    bool     cpu_primed = false;
    uint64_t busy = 0, total = 0;
    double   net_at = 0;
    uint64_t net_in = 0, net_out = 0;
};

Sampler::Sampler() : impl_(new Impl()) {}
Sampler::~Sampler() = default;

Sample Sampler::sample()
{
    Impl&  p = *impl_;
    Sample s;

    host_cpu_load_info_data_t load{};
    mach_msg_type_number_t    count = HOST_CPU_LOAD_INFO_COUNT;
    if (host_statistics(mach_host_self(), HOST_CPU_LOAD_INFO, (host_info_t)&load, &count) == KERN_SUCCESS)
    {
        const uint64_t busy  = (uint64_t)load.cpu_ticks[CPU_STATE_USER] + load.cpu_ticks[CPU_STATE_SYSTEM] +
                              load.cpu_ticks[CPU_STATE_NICE];
        const uint64_t total = busy + load.cpu_ticks[CPU_STATE_IDLE];
        if (p.cpu_primed && total > p.total)
            s.cpu = clamp_percent((double)(busy - p.busy) / (double)(total - p.total) * 100.0);
        p.busy       = busy;
        p.total      = total;
        p.cpu_primed = true;
    }

    uint64_t total_bytes = 0;
    size_t   size        = sizeof total_bytes;
    vm_statistics64_data_t vm{};
    mach_msg_type_number_t vcount = HOST_VM_INFO64_COUNT;
    vm_size_t              page   = 0;
    if (sysctlbyname("hw.memsize", &total_bytes, &size, nullptr, 0) == 0 && total_bytes > 0 &&
        host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &vcount) == KERN_SUCCESS &&
        host_page_size(mach_host_self(), &page) == KERN_SUCCESS)
    {
        const uint64_t internal  = vm.internal_page_count;
        const uint64_t purgeable = vm.purgeable_count;
        const uint64_t anonymous = internal > purgeable ? internal - purgeable : 0;
        const uint64_t used      = (anonymous + vm.wire_count + vm.compressor_page_count) * (uint64_t)page;
        s.ram_percent            = clamp_percent((double)used / (double)total_bytes * 100.0);
        s.ram_used_gib           = (double)used / (1024.0 * 1024.0 * 1024.0);
    }

    // The interfaces' byte counts from NET_RT_IFLIST2: 64-bit ones (if_data64).
    // getifaddrs()' if_data has 32-bit counters, which wrap every 4 GiB -- on
    // a fast link every few seconds -- and a wrap read as no traffic.
    int    mib[6] = { CTL_NET, PF_ROUTE, 0, 0, NET_RT_IFLIST2, 0 };
    size_t len    = 0;
    std::vector<char> buf;
    bool   have   = false;
    if (sysctl(mib, 6, nullptr, &len, nullptr, 0) == 0 && len > 0)
    {
        buf.resize(len + len / 8);   // room for an interface that appears meanwhile
        len  = buf.size();
        have = sysctl(mib, 6, buf.data(), &len, nullptr, 0) == 0;
    }
    if (have)
    {
        uint64_t in = 0, out = 0;
        for (size_t at = 0; at + sizeof(if_msghdr) <= len;)
        {
            const if_msghdr* m = (const if_msghdr*)(buf.data() + at);
            if (m->ifm_msglen == 0 || at + m->ifm_msglen > len)
                break;
            if (m->ifm_type == RTM_IFINFO2 && m->ifm_msglen >= sizeof(if_msghdr2))
            {
                const if_msghdr2* m2 = (const if_msghdr2*)m;
                if ((m2->ifm_flags & IFF_UP) && !(m2->ifm_flags & IFF_LOOPBACK))
                {
                    in += m2->ifm_data.ifi_ibytes;
                    out += m2->ifm_data.ifi_obytes;
                }
            }
            at += m->ifm_msglen;
        }
        const double t = now_s();
        if (p.net_at > 0 && t > p.net_at)
        {
            const double secs = t - p.net_at;
            s.net_down_kib    = in >= p.net_in ? (int)((double)(in - p.net_in) / secs / 1024.0 + 0.5) : 0;
            s.net_up_kib      = out >= p.net_out ? (int)((double)(out - p.net_out) / secs / 1024.0 + 0.5) : 0;
        }
        p.net_in  = in;
        p.net_out = out;
        p.net_at  = t;
    }

    CFTypeRef blob = IOPSCopyPowerSourcesInfo();
    if (blob)
    {
        CFArrayRef list = IOPSCopyPowerSourcesList(blob);
        if (list)
        {
            for (CFIndex i = 0; i < CFArrayGetCount(list); ++i)
            {
                CFDictionaryRef src = IOPSGetPowerSourceDescription(blob, CFArrayGetValueAtIndex(list, i));
                if (!src)
                    continue;
                NSDictionary* d   = (__bridge NSDictionary*)src;
                NSNumber*     cap = d[@kIOPSCurrentCapacityKey];
                NSNumber*     max = d[@kIOPSMaxCapacityKey];
                if (!cap || !max || max.doubleValue <= 0)
                    continue;
                s.battery_percent  = clamp_percent(cap.doubleValue / max.doubleValue * 100.0);
                NSString* state    = d[@kIOPSPowerSourceStateKey];
                s.battery_charging = [state isEqualToString:@kIOPSACPowerValue] ? 1 : 0;
                break;
            }
            CFRelease(list);
        }
        CFRelease(blob);
    }
    return s;
}

} // namespace sysstats
} // namespace dil
