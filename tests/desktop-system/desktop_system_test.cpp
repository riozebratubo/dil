// The desktop system modules on this machine: dil::autostart, dil::volume,
// dil::sysstats and dil::nowplaying (dil/autostart, dil/volume, dil/sysstats,
// dil/nowplaying), built for an app's server.
//
//   .\tests\desktop-system\desktop-system-test.ps1
//
// Against the real system, so it checks what holds on any machine and changes
// nothing it does not put back:
//   autostart  an entry under a test id is written, read back as this
//              executable with these arguments, read as not-this with others,
//              and removed;
//   volume     the level and mute read in range, and setting them to what they
//              already are succeeds (a machine with no output device skips);
//   sysstats   two samples a little apart: every figure -1 or in range, and
//              the rates present the second time where the first had none;
//   nowplaying starts, delivers a first reading on the "frame thread" (posts
//              run here), stops, and delivers nothing after.

#include "dil/autostart/dil_autostart.h"
#include "dil/nowplaying/dil_nowplaying.h"
#include "dil/sysstats/dil_sysstats.h"
#include "dil/volume/dil_volume.h"

#include <stdio.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#pragma comment(lib, "advapi32.lib")
#endif

#include <chrono>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// --- what the modules need of the runtime --------------------------------------

namespace {
std::mutex                        g_post_m;
std::deque<std::function<void()>> g_posted;
std::string                       g_app_id = "dil-desktop-system-test";
} // namespace

namespace dil {
namespace sysstats {
namespace detail {
// dil_sysstats_win32.cpp's, not in its header: the GPU figure from GPU Engine's instances.
double busiest_gpu_engine(const std::vector<std::pair<std::wstring, double>>& instances);
} // namespace detail
} // namespace sysstats
void post(std::function<void()> fn)
{
    std::lock_guard<std::mutex> lock(g_post_m);
    g_posted.push_back(std::move(fn));
}
namespace platform {
std::string app_id() { return g_app_id; }
} // namespace platform
} // namespace dil

namespace {

int checks = 0, failures = 0, skips = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

void run_posted()
{
    for (;;)
    {
        std::function<void()> f;
        {
            std::lock_guard<std::mutex> lock(g_post_m);
            if (g_posted.empty())
                return;
            f = std::move(g_posted.front());
            g_posted.pop_front();
        }
        f();
    }
}

void test_autostart()
{
    check(dil::autostart::supported(), "autostart: supported on a desktop");
    check(!dil::autostart::executable().empty(), "autostart: knows this executable");
    dil::autostart::Entry e;
    e.name = "DIL test";
    e.args = { "--tray", "a b" };
    std::string err;
    dil::autostart::set(false, e);
    check(!dil::autostart::enabled(e), "autostart: off to begin with");
    check(dil::autostart::set(true, e, &err), "autostart: set on (" + err + ")");
    check(dil::autostart::enabled(e), "autostart: reads back as this executable with these arguments");
    dil::autostart::Entry other = e;
    other.args = { "--other" };
    check(!dil::autostart::enabled(other), "autostart: other arguments are not this entry");
#if defined(_WIN32)
    // Switched off in Task Manager's Startup tab (review 2026-11-20b): the Run
    // value stays, StartupApproved\Run gets the same name with an odd first
    // byte. That reads as off, and turning it on in the app clears it.
    {
        const char* approved = "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
        auto put_disabled = [&](bool off) {
            HKEY k = nullptr;
            if (RegCreateKeyExA(HKEY_CURRENT_USER, approved, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) !=
                ERROR_SUCCESS)
                return false;
            BYTE data[12] = { (BYTE)(off ? 3 : 2) };
            const bool ok = RegSetValueExA(k, g_app_id.c_str(), 0, REG_BINARY, data, sizeof data) == ERROR_SUCCESS;
            RegCloseKey(k);
            return ok;
        };
        auto approved_value_exists = [&]() {
            HKEY k = nullptr;
            if (RegOpenKeyExA(HKEY_CURRENT_USER, approved, 0, KEY_READ, &k) != ERROR_SUCCESS)
                return false;
            const bool there = RegQueryValueExA(k, g_app_id.c_str(), nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
            RegCloseKey(k);
            return there;
        };
        check(put_disabled(true), "autostart: Task Manager's switch written off");
        check(!dil::autostart::enabled(e), "autostart: off in Task Manager reads as off");
        check(put_disabled(false), "autostart: Task Manager's switch written on");
        check(dil::autostart::enabled(e), "autostart: on in Task Manager reads as on");
        put_disabled(true);
        check(dil::autostart::set(true, e, &err), "autostart: set on over Task Manager's off (" + err + ")");
        check(dil::autostart::enabled(e), "autostart: the app's on clears Task Manager's off");
        check(!approved_value_exists(), "autostart: Task Manager's value is gone");
    }
#endif
    check(dil::autostart::set(false, e, &err), "autostart: set off (" + err + ")");
    check(!dil::autostart::enabled(e), "autostart: off again");
    check(dil::autostart::set(false, e, &err), "autostart: removing what is not there succeeds");
}

void test_volume()
{
    if (!dil::volume::available())
    {
        ++skips;
        printf("skip volume: no output device\n");
        return;
    }
    const int v = dil::volume::level();
    const int m = dil::volume::muted();
    check(v >= 0 && v <= 100, "volume: level in range (" + std::to_string(v) + ")");
    check(m == 0 || m == 1, "volume: mute known");
    check(dil::volume::set_level(v), "volume: setting the level it has");
    check(dil::volume::level() == v, "volume: still that level");
    check(dil::volume::set_muted(m == 1), "volume: setting the mute it has");
    check(dil::volume::muted() == m, "volume: still that mute");
}

void in_range(int x, int lo, int hi, const char* what)
{
    check(x == -1 || (x >= lo && x <= hi), std::string("sysstats: ") + what + " is -1 or in range (" +
                                               std::to_string(x) + ")");
}

void test_sysstats()
{
    dil::sysstats::Sampler s;
    const dil::sysstats::Sample a = s.sample();
    check(a.net_down_kib == -1 && a.net_up_kib == -1, "sysstats: no network rate in the first sample");
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    const dil::sysstats::Sample b = s.sample();
    in_range(b.cpu, 0, 100, "cpu");
    in_range(b.ram_percent, 0, 100, "ram");
    in_range(b.gpu, 0, 100, "gpu");
    in_range(b.disk_percent, 0, 100, "disk");
    in_range(b.battery_percent, 0, 100, "battery");
    in_range(b.battery_charging, 0, 1, "charging");
    check(b.ram_percent > 0, "sysstats: some memory is in use");
    check(b.ram_used_gib > 0, "sysstats: in GiB too");
    check(b.cpu >= 0, "sysstats: the cpu rate is there the second time");
    check(b.net_down_kib >= 0 && b.net_up_kib >= 0, "sysstats: so is the network's");

    // The GPU figure is Task Manager's: per engine summed over processes, then
    // the busiest engine -- not every engine of every adapter added up.
    const std::wstring a3d = L"luid_0x00000000_0x0000EB04_phys_0_eng_0_engtype_3D";
    const std::wstring vid = L"luid_0x00000000_0x0000EB04_phys_0_eng_5_engtype_VideoDecode";
    const std::wstring cpy = L"luid_0x00000000_0x0000EB04_phys_0_eng_2_engtype_Copy";
    const std::wstring b3d = L"luid_0x00000000_0x0000F001_phys_0_eng_0_engtype_3D";
    const std::vector<std::pair<std::wstring, double>> engines = {
        { L"pid_100_" + a3d, 20 }, { L"pid_200_" + a3d, 15 }, { L"pid_100_" + vid, 30 },
        { L"pid_300_" + cpy, 10 }, { L"pid_400_" + b3d, 5 },
    };
    const double busiest = dil::sysstats::detail::busiest_gpu_engine(engines);
    check(busiest == 35, "sysstats: gpu is the busiest engine, summed over processes (" + std::to_string(busiest) + ")");
    check(dil::sysstats::detail::busiest_gpu_engine({}) == 0, "sysstats: no engines, no load");
}

void test_nowplaying()
{
    if (!dil::nowplaying::available())
    {
        ++skips;
        printf("skip nowplaying: no media session API\n");
        return;
    }
    // Asked once: a second available() does not go to the system again.
    const auto asked = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i)
        dil::nowplaying::available();
    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - asked).count();
    check(ms < 50, "nowplaying: available() is remembered (" + std::to_string((int)ms) + " ms for 100)");
    int                          calls = 0;
    dil::nowplaying::Snapshot    got;
    dil::nowplaying::Options     o;
    o.artwork = true;
    check(dil::nowplaying::start(o, [&](const dil::nowplaying::Snapshot& s) {
              ++calls;
              got = s;
          }),
          "nowplaying: starts");
    check(dil::nowplaying::running(), "nowplaying: running");
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (calls == 0 && std::chrono::steady_clock::now() < until)
    {
        run_posted();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(calls == 1, "nowplaying: one first reading");
    check(got.sessions >= 0, "nowplaying: the sessions counted (" + std::to_string(got.sessions) + ")");
    if (got.valid)
        printf("  now playing: %s - %s (%s, %s)%s\n", got.artist.c_str(), got.title.c_str(), got.status.c_str(),
               got.app_id.c_str(), got.artwork.empty() ? "" : ", with a cover");
    dil::nowplaying::stop();
    check(!dil::nowplaying::running(), "nowplaying: stopped");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    run_posted();
    check(calls == 1, "nowplaying: nothing after stop");
}

} // namespace

int main()
{
    test_autostart();
    test_volume();
    test_sysstats();
    test_nowplaying();
    printf("%d checks, %d failed, %d skipped\n", checks, failures, skips);
    return failures ? 1 : 0;
}
