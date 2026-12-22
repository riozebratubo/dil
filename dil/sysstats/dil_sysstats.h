// dil::sysstats -- how busy the machine is: CPU, memory, GPU, network, disk
// and battery, the figures a system monitor shows.
//
//     dil::sysstats::Sampler s;            // keep it: rates are between two samples
//     ... every second or so:
//     dil::sysstats::Sample x = s.sample();
//     if (x.cpu >= 0) label = std::to_string(x.cpu) + "%";
//
// Every figure is -1 when this machine cannot say -- a desktop has no battery,
// macOS reports no GPU or disk load to a program, and a rate (CPU, network,
// disk) needs the sample before it, so the first one has none. -1 rather than
// a guess: a meter showing nothing beats one showing a plausible lie.
//
//   Windows  PDH counters (Processor Information, GPU Engine, LogicalDisk idle
//            time), GlobalMemoryStatusEx, GetIfTable2, GetSystemPowerStatus.
//   Linux    /proc/stat, /proc/meminfo, /proc/net/dev, /proc/diskstats, the
//            DRM driver's gpu_busy_percent (amdgpu; others report none), and
//            /sys/class/power_supply.
//   macOS    host_statistics, vm_statistics64, getifaddrs, IOPowerSources
//            (written without a Mac to try it on).
//   Android, iOS: every figure is -1.
//
// A Sampler is used from one thread at a time. Sampling costs a few file reads
// or a PDH collection; once a second is what a meter wants.
//
// Opt-in: dil_app(... SYSTEM_STATS).
#pragma once

#include <memory>

namespace dil {
namespace sysstats {

struct Sample
{
    int    cpu              = -1;   // 0..100, every core together
    int    ram_percent      = -1;   // 0..100 of physical memory in use
    double ram_used_gib     = -1;   // GiB in use
    int    gpu              = -1;   // 0..100, the busiest engine of any adapter (Task Manager's figure)
    int    net_down_kib     = -1;   // KiB/s received, every interface but loopback
    int    net_up_kib       = -1;   // KiB/s sent
    int    disk_percent     = -1;   // 0..100 of the time the disks were busy
    int    battery_percent  = -1;   // 0..100; -1 with no battery
    int    battery_charging = -1;   // 1 charging (macOS: on mains), 0 not, -1 no battery
};

class Sampler
{
public:
    Sampler();
    ~Sampler();
    Sampler(const Sampler&)            = delete;
    Sampler& operator=(const Sampler&) = delete;

    // The figures now, the rates since the last call.
    Sample sample();

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace sysstats
} // namespace dil
