// tap_key_dtest.cpp -- dil::notify on Windows: a toast's tap comes back as a
// URL-protocol launch, and any web page can launch that protocol. Every URI a
// toast names carries this install's key, and deliver_tap_uri() drops one
// without it (review 2026-11-04h). Linked with dil_notify_win32.cpp alone:
// deliver_tap() and deliver_acted() are this file's, so what got through is
// seen here. Registers under a test app id and takes it out again.

#include "dil/alarm/dil_alarm.h"
#include "dil/notify/dil_notify.h"
#include "dil/notify/dil_notify_win32.h"
#include "dil/test/dil_test.h"

#include <string>
#include <vector>

namespace {
std::vector<std::string> g_taps, g_acts;
} // namespace

namespace dil {
namespace notify {
void deliver_tap(const Tap& t) { g_taps.push_back(std::to_string(t.id) + ":" + t.payload); }
} // namespace notify
namespace alarm {
void deliver_acted(const Acted& a) { g_acts.push_back(std::to_string(a.id) + ":" + a.action + ":" + a.payload); }
} // namespace alarm
} // namespace dil

namespace w = dil::notify::win32;

DIL_TEST(TapKey, only_uris_with_this_installs_key_are_delivered)
{
    w::configure("dil.test.tapkey", "DIL tap key test");
    g_taps.clear();
    g_acts.clear();

    // What a toast names, round trip: delivered.
    const std::string tap = w::tap_uri(7, "open:a b&c");
    VERIFY(tap.find("&k=") != std::string::npos);
    w::deliver_tap_uri(tap);
    COMPARE((int)g_taps.size(), 1);
    COMPARE(g_taps[0], std::string("7:open:a b&c"));
    w::deliver_tap_uri(w::action_uri(9, "snooze", "x"));
    COMPARE((int)g_acts.size(), 1);
    COMPARE(g_acts[0], std::string("9:snooze:x"));

    // The same URIs without the key, or with another, as a web page's link
    // would write them: dropped.
    const std::string scheme = tap.substr(0, tap.find(':'));
    w::deliver_tap_uri(scheme + ":tap?id=7&p=open%3Aevil");
    w::deliver_tap_uri(scheme + ":tap?id=7&p=open%3Aevil&k=00000000000000000000000000000000");
    w::deliver_tap_uri(scheme + ":act?id=9&a=dismiss&p=x");
    COMPARE((int)g_taps.size(), 1);
    COMPARE((int)g_acts.size(), 1);

    // The key is the install's: the next URI carries the same one.
    COMPARE(w::tap_uri(1, "").substr(w::tap_uri(1, "").find("&k=")), tap.substr(tap.find("&k=")));

    w::unregister();
}
