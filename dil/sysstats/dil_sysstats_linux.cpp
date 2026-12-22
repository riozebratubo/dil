// dil::sysstats on Linux (see dil_sysstats.h): everything from /proc and /sys,
// no library.
//
//   cpu        /proc/stat's first line, busy over total jiffies between samples
//   memory     /proc/meminfo: MemTotal - MemAvailable
//   network    /proc/net/dev, every interface but lo
//   disk       /proc/diskstats' time-spent-doing-I/O of each whole disk, the
//              busiest one's share of the time between samples
//   gpu        /sys/class/drm/card*/device/gpu_busy_percent (amdgpu, some
//              others); none where the driver has no such file
//   battery    /sys/class/power_supply/*: the first of type Battery

#include "dil/sysstats/dil_sysstats.h"

#include <dirent.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

namespace dil {
namespace sysstats {

namespace {

bool read_file(const std::string& path, std::string& out)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char   buf[8192];
    size_t n;
    out.clear();
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        out.append(buf, n);
    std::fclose(f);
    return true;
}

std::string trim(std::string s)
{
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ' || s.back() == '\r'))
        s.pop_back();
    return s;
}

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

// A whole disk rather than a partition, a loop device or a ramdisk: sda, nvme0n1,
// vda, mmcblk0 -- one that has a /sys/block entry and is not virtual.
bool whole_disk(const std::string& name)
{
    if (name.compare(0, 4, "loop") == 0 || name.compare(0, 3, "ram") == 0 || name.compare(0, 4, "zram") == 0 ||
        name.compare(0, 3, "dm-") == 0 || name.compare(0, 2, "sr") == 0)
        return false;
    DIR* d = opendir(("/sys/block/" + name).c_str());
    if (!d)
        return false;
    closedir(d);
    return true;
}

} // namespace

struct Sampler::Impl
{
    bool          cpu_primed = false;
    unsigned long long cpu_busy = 0, cpu_total = 0;
    double        net_at = 0;
    unsigned long long net_in = 0, net_out = 0;
    double        disk_at = 0;
    std::map<std::string, unsigned long long> disk_ms;
};

Sampler::Sampler() : impl_(new Impl()) {}
Sampler::~Sampler() = default;

Sample Sampler::sample()
{
    Impl&       p = *impl_;
    Sample      s;
    std::string text;
    const double t = now_s();

    // cpu  user nice system idle iowait irq softirq steal ...
    if (read_file("/proc/stat", text) && text.compare(0, 4, "cpu ") == 0)
    {
        unsigned long long v[10] = {};
        const int n = std::sscanf(text.c_str() + 4, "%llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3],
                                  &v[4], &v[5], &v[6], &v[7]);
        if (n >= 4)
        {
            const unsigned long long idle  = v[3] + v[4];
            unsigned long long       total = 0;
            for (int i = 0; i < n; ++i)
                total += v[i];
            const unsigned long long busy = total - idle;
            // The kernel's iowait count can go backwards (it is per runqueue
            // and an idle CPU's share moves between them), so busy can shrink
            // while total grows: that is 0, not an unsigned wrap read as 100%.
            if (p.cpu_primed && total > p.cpu_total)
                s.cpu = busy >= p.cpu_busy
                            ? clamp_percent((double)(busy - p.cpu_busy) * 100.0 / (double)(total - p.cpu_total))
                            : 0;
            p.cpu_busy   = busy;
            p.cpu_total  = total;
            p.cpu_primed = true;
        }
    }

    if (read_file("/proc/meminfo", text))
    {
        unsigned long long total = 0, avail = 0;
        const char* a = std::strstr(text.c_str(), "MemTotal:");
        const char* b = std::strstr(text.c_str(), "MemAvailable:");
        if (a)
            total = std::strtoull(a + 9, nullptr, 10);
        if (b)
            avail = std::strtoull(b + 13, nullptr, 10);
        if (total > 0 && b)
        {
            const unsigned long long used = total > avail ? total - avail : 0;
            s.ram_percent  = clamp_percent((double)used * 100.0 / (double)total);
            s.ram_used_gib = (double)used / (1024.0 * 1024.0);   // kB
        }
    }

    // Inter-|   Receive                            |  Transmit
    //  face |bytes packets errs drop fifo frame compressed multicast|bytes ...
    if (read_file("/proc/net/dev", text))
    {
        unsigned long long in = 0, out = 0;
        size_t             at = 0;
        while (at < text.size())
        {
            size_t end = text.find('\n', at);
            if (end == std::string::npos)
                end = text.size();
            const std::string line  = text.substr(at, end - at);
            at                      = end + 1;
            const size_t      colon = line.find(':');
            if (colon == std::string::npos)
                continue;
            std::string name = line.substr(0, colon);
            name.erase(0, name.find_first_not_of(' '));
            if (name == "lo")
                continue;
            unsigned long long f[9] = {};
            if (std::sscanf(line.c_str() + colon + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu", &f[0], &f[1], &f[2],
                            &f[3], &f[4], &f[5], &f[6], &f[7], &f[8]) == 9)
            {
                in += f[0];
                out += f[8];
            }
        }
        if (p.net_at > 0 && t > p.net_at)
        {
            const double secs = t - p.net_at;
            auto kib = [&](unsigned long long bytes) {
                const double v = (double)bytes / secs / 1024.0 + 0.5;
                return v >= 2147483647.0 ? 2147483647 : (int)v;   // held to an int, not cast past it
            };
            s.net_down_kib = in >= p.net_in ? kib(in - p.net_in) : 0;
            s.net_up_kib   = out >= p.net_out ? kib(out - p.net_out) : 0;
        }
        p.net_in  = in;
        p.net_out = out;
        p.net_at  = t;
    }

    //  major minor name reads ... field 10 (the 13th column): ms spent doing I/O
    if (read_file("/proc/diskstats", text))
    {
        std::map<std::string, unsigned long long> now;
        size_t                                    at = 0;
        while (at < text.size())
        {
            size_t end = text.find('\n', at);
            if (end == std::string::npos)
                end = text.size();
            const std::string line = text.substr(at, end - at);
            at                     = end + 1;
            unsigned int       major = 0, minor = 0;
            char               name[64] = {};
            unsigned long long f[10] = {};
            if (std::sscanf(line.c_str(), "%u %u %63s %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu", &major, &minor,
                            name, &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[7], &f[8], &f[9]) == 13 &&
                whole_disk(name))
                now[name] = f[9];
        }
        if (p.disk_at > 0 && t > p.disk_at && !now.empty())
        {
            double busiest = 0;
            for (const auto& d : now)
            {
                auto was = p.disk_ms.find(d.first);
                if (was != p.disk_ms.end() && d.second >= was->second)
                {
                    const double share = (double)(d.second - was->second) / ((t - p.disk_at) * 1000.0) * 100.0;
                    if (share > busiest)
                        busiest = share;
                }
            }
            s.disk_percent = clamp_percent(busiest);
        }
        p.disk_ms = now;
        p.disk_at = t;
    }

    if (DIR* d = opendir("/sys/class/drm"))
    {
        while (dirent* e = readdir(d))
        {
            const std::string n = e->d_name;
            if (n.compare(0, 4, "card") != 0 || n.find('-') != std::string::npos)
                continue;
            if (read_file("/sys/class/drm/" + n + "/device/gpu_busy_percent", text))
            {
                const int v = std::atoi(trim(text).c_str());
                if (v > s.gpu)
                    s.gpu = clamp_percent(v);
            }
        }
        closedir(d);
    }

    if (DIR* d = opendir("/sys/class/power_supply"))
    {
        while (dirent* e = readdir(d))
        {
            const std::string base = std::string("/sys/class/power_supply/") + e->d_name;
            if (e->d_name[0] == '.' || !read_file(base + "/type", text) || trim(text) != "Battery")
                continue;
            if (read_file(base + "/scope", text) && trim(text) == "Device")
                continue;   // a mouse's or a headset's battery, not this machine's
            if (read_file(base + "/capacity", text))
            {
                s.battery_percent = clamp_percent(std::atoi(trim(text).c_str()));
                if (read_file(base + "/status", text))
                {
                    const std::string st = trim(text);
                    s.battery_charging   = (st == "Charging" || st == "Full") ? 1 : 0;
                }
                break;
            }
        }
        closedir(d);
    }
    return s;
}

} // namespace sysstats
} // namespace dil
