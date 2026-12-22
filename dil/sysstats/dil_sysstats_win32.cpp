// dil::sysstats on Windows (see dil_sysstats.h). From an app's Windows
// server's SysMonitor.
//
// The PDH query opens with the first Sampler and its first collection is
// thrown away: a rate counter means nothing before its second sample, and zero
// would be a lie about it. English counter names (PdhAddEnglishCounter), so a
// localised Windows finds them.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// GetIfTable2 and MIB_IF_TABLE2 are Vista's (netioapi.h, through iphlpapi.h).
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0600
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>

#include <iphlpapi.h>
#include <netioapi.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "dil/sysstats/dil_sysstats.h"

#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "iphlpapi.lib")

namespace dil {
namespace sysstats {

namespace {

const wchar_t* const kCpu      = L"\\Processor Information(_Total)\\% Processor Utility";
const wchar_t* const kGpu      = L"\\GPU Engine(*)\\Utilization Percentage";
const wchar_t* const kDiskIdle = L"\\LogicalDisk(_Total)\\% Idle Time";

int clamp_percent(double v)
{
    if (v < 0)
        return 0;
    if (v > 100)
        return 100;
    return (int)(v + 0.5);
}

// The wildcard counter's instances, by name -- GPU Engine's are one per process
// and engine: "pid_1234_luid_0x00000000_0x0000EB04_phys_0_eng_3_engtype_3D".
bool read_wildcard(PDH_HCOUNTER c, std::vector<std::pair<std::wstring, double>>& out)
{
    DWORD size = 0, count = 0;
    if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &size, &count, nullptr) != (PDH_STATUS)PDH_MORE_DATA || !size)
        return false;
    std::vector<uint8_t> buf(size);
    auto*                items = (PDH_FMT_COUNTERVALUE_ITEM_W*)buf.data();
    if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &size, &count, items) != ERROR_SUCCESS)
        return false;
    out.clear();
    for (DWORD i = 0; i < count; ++i)
        if (items[i].FmtValue.CStatus == ERROR_SUCCESS && items[i].szName)
            out.emplace_back(items[i].szName, items[i].FmtValue.doubleValue);
    return true;
}

} // namespace

namespace detail {

// Task Manager's GPU figure: each engine's load summed over the processes
// using it, then the busiest engine of any adapter. Summing every instance
// would add the 3D, copy and video engines (and every adapter) together.
double busiest_gpu_engine(const std::vector<std::pair<std::wstring, double>>& instances)
{
    std::map<std::wstring, double> per_engine;
    for (const auto& in : instances)
    {
        // The engine is the name from its adapter on; the process before it goes.
        const size_t luid = in.first.find(L"luid_");
        per_engine[luid == std::wstring::npos ? in.first : in.first.substr(luid)] += in.second;
    }
    double best = 0;
    for (const auto& e : per_engine)
        if (e.second > best)
            best = e.second;
    return best;
}

} // namespace detail

struct Sampler::Impl
{
    PDH_HQUERY   query     = nullptr;
    PDH_HCOUNTER cpu       = nullptr;
    PDH_HCOUNTER gpu       = nullptr;
    PDH_HCOUNTER disk_idle = nullptr;
    bool         primed    = false;
    // Each counted interface's octets at the last sample, by LUID: a rate is
    // the sum of per-interface differences, so one that comes up (Wi-Fi back,
    // an adapter plugged in) adds its traffic from now on, not since boot.
    std::map<ULONG64, std::pair<ULONG64, ULONG64>> net_last;
    ULONGLONG                                      net_tick = 0;

    Impl()
    {
        if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS)
        {
            query = nullptr;
            return;
        }
        if (PdhAddEnglishCounterW(query, kCpu, 0, &cpu) != ERROR_SUCCESS)
            cpu = nullptr;
        if (PdhAddEnglishCounterW(query, kGpu, 0, &gpu) != ERROR_SUCCESS)
            gpu = nullptr;
        if (PdhAddEnglishCounterW(query, kDiskIdle, 0, &disk_idle) != ERROR_SUCCESS)
            disk_idle = nullptr;
        PdhCollectQueryData(query);
    }

    ~Impl()
    {
        if (query)
            PdhCloseQuery(query);
    }
};

Sampler::Sampler() : impl_(new Impl()) {}
Sampler::~Sampler() = default;

Sample Sampler::sample()
{
    Impl&  p = *impl_;
    Sample s;

    const bool collected = p.query && PdhCollectQueryData(p.query) == ERROR_SUCCESS;
    const bool readable  = collected && p.primed;
    if (collected)
        p.primed = true;
    PDH_FMT_COUNTERVALUE v{};
    if (readable && p.cpu && PdhGetFormattedCounterValue(p.cpu, PDH_FMT_DOUBLE, nullptr, &v) == ERROR_SUCCESS)
        s.cpu = clamp_percent(v.doubleValue);
    std::vector<std::pair<std::wstring, double>> engines;
    if (readable && p.gpu && read_wildcard(p.gpu, engines))
        s.gpu = clamp_percent(detail::busiest_gpu_engine(engines));
    if (readable && p.disk_idle &&
        PdhGetFormattedCounterValue(p.disk_idle, PDH_FMT_DOUBLE, nullptr, &v) == ERROR_SUCCESS)
        s.disk_percent = clamp_percent(100.0 - v.doubleValue);

    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m))
    {
        s.ram_percent  = (int)m.dwMemoryLoad;
        s.ram_used_gib = (double)(m.ullTotalPhys - m.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0);
    }

    MIB_IF_TABLE2* table = nullptr;
    if (GetIfTable2(&table) == NO_ERROR && table)
    {
        ULONGLONG in = 0, out = 0;   // since the last sample, interfaces seen both times
        std::map<ULONG64, std::pair<ULONG64, ULONG64>> now;
        for (ULONG i = 0; i < table->NumEntries; ++i)
        {
            const MIB_IF_ROW2& row = table->Table[i];
            if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.OperStatus != IfOperStatusUp)
                continue;
            // A filter or a virtual switch shows the same traffic again as an
            // interface of its own; only the hardware's own count.
            if (!row.InterfaceAndOperStatusFlags.HardwareInterface)
                continue;
            const ULONG64 luid = row.InterfaceLuid.Value;
            now[luid]          = { row.InOctets, row.OutOctets };
            const auto was     = p.net_last.find(luid);
            if (was == p.net_last.end())
                continue;   // new this sample: its count so far is not traffic of this second
            // A counter that went back (the adapter reset) adds nothing.
            if (row.InOctets >= was->second.first)
                in += row.InOctets - was->second.first;
            if (row.OutOctets >= was->second.second)
                out += row.OutOctets - was->second.second;
        }
        FreeMibTable(table);
        const ULONGLONG tick = GetTickCount64();
        if (p.net_tick && tick > p.net_tick)
        {
            const double secs = (double)(tick - p.net_tick) / 1000.0;
            auto kib = [&](ULONGLONG bytes) {
                const double v = (double)bytes / secs / 1024.0 + 0.5;
                return v >= 2147483647.0 ? 2147483647 : (int)v;   // held to an int, not cast past it
            };
            s.net_down_kib = kib(in);
            s.net_up_kib   = kib(out);
        }
        p.net_last.swap(now);
        p.net_tick = tick;
    }

    SYSTEM_POWER_STATUS ps{};
    if (GetSystemPowerStatus(&ps) && ps.BatteryLifePercent != 255 && !(ps.BatteryFlag & 128))
    {
        s.battery_percent = (int)ps.BatteryLifePercent;
        if (ps.BatteryFlag != 255)
            s.battery_charging = (ps.BatteryFlag & 8) ? 1 : 0;
    }
    return s;
}

} // namespace sysstats
} // namespace dil
