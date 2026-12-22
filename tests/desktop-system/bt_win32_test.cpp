// dil::bt's Windows backend (dil/bt/dil_bt_win32.cpp) on this machine, where it
// may or may not have a radio: only what holds either way.
//
//   .\tests\desktop-system\desktop-system-test.ps1   (builds and runs this too)
//
//   power watch  on_power_changed(fn) polls the radio on a dil::every timer;
//                a second call replaces it rather than adding a poll, and an
//                empty function stops it (dil_bt.h). Both left the old timer
//                running: resetting a TimerHandle does not cancel it, and each
//                tick blocked the frame thread on a WinRT radio query.

#include "dil/bt/dil_bt.h"
#include "dil/runtime/dil_after.h"

#include <stdio.h>

#include <string>

namespace {

int g_failed = 0;

void check(bool ok, const std::string& what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok)
        ++g_failed;
}

} // namespace

int main()
{
    printf("power: %s\n", dil::bt::power_name(dil::bt::power()));

    dil::cancel_all_timers();
    check(dil::ms_until_next_timer() < 0, "power watch: no timer to begin with");

    dil::bt::on_power_changed([](dil::bt::Power) {});
    check(dil::ms_until_next_timer() >= 0, "power watch: listening polls");

    dil::bt::on_power_changed([](dil::bt::Power) {});
    dil::bt::on_power_changed(nullptr);
    check(dil::ms_until_next_timer() < 0, "power watch: an empty function stops the poll (and the replaced one)");

    // A scan that is stopped takes its duration timer with it.
    dil::cancel_all_timers();
    dil::bt::ScanOptions o;
    o.duration_ms = 60000;
    auto scan     = dil::bt::Scan::start(o, [](const dil::bt::Advert&) {}, [](const std::string&) {});
    const bool live = scan && scan->running();
    if (scan)
        scan->stop();
    if (live)
        check(dil::ms_until_next_timer() < 0, "scan: stop() cancels its duration timer");
    else
        printf("skip  scan: no radio here, the scan did not start\n");
    dil::cancel_all_timers();

    printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed ? 1 : 0;
}
