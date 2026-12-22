// PulseLink, and the bits of dil::bt::Link the guide leans on, against
// dil::bt::fake. Every callback goes through dil::after()/dil::post(), so a
// case drives time with pump_until(): run what is due, sleep 5 ms, repeat.
// docs/BLUETOOTH.md, "Testing without a radio".

#include "dil/test/dil_test.h"

#include "hr_protocol.h"
#include "pulse_link.h"

#include "dil/bt/dil_bt_fake.h"
#include "dil/bt/dil_bt_link.h"
#include "dil/runtime/dil_after.h"

#include <chrono>
#include <memory>
#include <thread>

using namespace pulse;

namespace {

bool pump_until(int timeout_ms, const std::function<bool()>& pred)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < until)
    {
        dil::run_posted();
        dil::run_due_timers();
        if (pred())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

void pump_for(int ms)
{
    pump_until(ms, [] { return false; });
}

// The remembered strap, in memory instead of dil::settings.
class MemoryStore : public DeviceStore
{
public:
    SavedDevice saved;
    int         saves = 0;

    SavedDevice load() override { return saved; }
    void        save(const SavedDevice& d) override
    {
        saved = d;
        ++saves;
    }
};

// A heart-rate strap as the fake sees it: Heart Rate with a measurement to
// subscribe to, a body location and a control point; Battery; Device Information.
void wire_strap(dil::bt::fake::Peripheral& p)
{
    using namespace dil::bt;
    p.add_characteristic(kHeartRateService, kMeasurement, kNotify);
    p.add_characteristic(kHeartRateService, kBodyLocation, kRead, std::string("\x01", 1));   // chest
    p.add_characteristic(kHeartRateService, kControlPoint, kWrite);
    p.add_characteristic(kBatteryService, kBatteryLevel, kRead | kNotify, std::string("\x55", 1));   // 85 %
    p.add_characteristic(kDeviceInfoService, kManufacturerName, kRead, "Acme");
    p.add_characteristic(kGapService, kGapDeviceName, kRead, p.name);
}

// What a case watches.
struct Seen
{
    int         bpm = 0, beats = 0, battery = -1;
    std::string location, maker;
};

PulseEvents watch(Seen& s)
{
    PulseEvents ev;
    ev.on_heart_rate = [&s](const HeartRate& hr) {
        s.bpm = hr.bpm;
        ++s.beats;
    };
    ev.on_battery  = [&s](int p) { s.battery = p; };
    ev.on_location = [&s](const std::string& w) { s.location = w; };
    ev.on_maker    = [&s](const std::string& m) { s.maker = m; };
    return ev;
}

struct Drain : dil::test::Fixture
{
    // A peripheral that goes out of scope at a case's end posts its
    // on_closed; run it now, not inside the next case. And whatever a case
    // did to the fake radio (power, permission), the next starts with it on.
    void cleanup() override
    {
        dil::bt::fake::reset_radio();
        pump_for(50);
    }
};

} // namespace

//-----------------------------------------------------------------------------
// The bytes
//-----------------------------------------------------------------------------

DIL_TEST(HeartRateBytes, uint8_with_contact)
{
    const HeartRate hr = parse_heart_rate(std::string("\x06\x48", 2));   // contact supported + detected, 72
    VERIFY(hr.ok);
    COMPARE(hr.bpm, 72);
    VERIFY(hr.contact_supported);
    VERIFY(hr.contact);
    COMPARE(hr.energy_kj, -1);
}

DIL_TEST(HeartRateBytes, uint16_energy_and_rr)
{
    // flags 0x19: uint16 value, energy present, RR present
    const HeartRate hr = parse_heart_rate(std::string("\x19\x2c\x01\x10\x00\x00\x04\x00\x02", 9));
    VERIFY(hr.ok);
    COMPARE(hr.bpm, 300);
    COMPARE(hr.energy_kj, 16);
    COMPARE((int)hr.rr_ms.size(), 2);
    COMPARE(hr.rr_ms[0], 1000);   // 1024/1024 s
    COMPARE(hr.rr_ms[1], 500);
}

DIL_TEST(HeartRateBytes, too_short)
{
    VERIFY(!parse_heart_rate(std::string("\x01", 1)).ok);
    VERIFY(!parse_heart_rate(std::string("\x01\x40", 2)).ok);   // uint16 promised, one byte given
}

DIL_TEST(HeartRateBytes, encode_round_trip)
{
    const HeartRate hr = parse_heart_rate(encode_heart_rate(64, true, { 937 }));
    COMPARE(hr.bpm, 64);
    VERIFY(hr.contact);
    COMPARE((int)hr.rr_ms.size(), 1);
    VERIFY(hr.rr_ms[0] >= 936 && hr.rr_ms[0] <= 937);   // 1/1024 s steps
}

//-----------------------------------------------------------------------------
// PulseLink
//-----------------------------------------------------------------------------

DIL_TEST_F(Drain, nothing_saved_is_idle)
{
    MemoryStore store;
    Seen        seen;
    PulseLink   link(store, watch(seen));
    link.start();
    VERIFY(link.phase() == Phase::Idle);
}

DIL_TEST_F(Drain, scan_pick_connect_remember)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:00:01", "Acme HR 1");
    wire_strap(strap);
    MemoryStore store;
    Seen        seen;
    PulseLink   link(store, watch(seen));
    link.start();

    link.scan();
    VERIFY(link.scanning());
    VERIFY(pump_until(1000, [&] { return link.found().size() == 1; }));
    COMPARE(link.found()[0].name, std::string("Acme HR 1"));

    link.connect(link.found()[0].address);
    VERIFY(!link.scanning());   // connecting stops the scan
    VERIFY(pump_until(2000, [&] { return link.phase() == Phase::Connected; }));
    VERIFY(pump_until(1000, [&] { return seen.battery == 85 && seen.location == "chest" && seen.maker == "Acme"; }));
    VERIFY(strap.is_subscribed(kHeartRateService, kMeasurement));

    // Remembered, with its name, unbound.
    COMPARE(store.saved.address, std::string("C0:FF:EE:00:00:01"));
    COMPARE(store.saved.name, std::string("Acme HR 1"));
    VERIFY(!store.saved.bound);

    strap.notify(kHeartRateService, kMeasurement, encode_heart_rate(71, true));
    VERIFY(pump_until(1000, [&] { return seen.bpm == 71; }));
    strap.notify(kBatteryService, kBatteryLevel, std::string("\x50", 1));
    VERIFY(pump_until(1000, [&] { return seen.battery == 80; }));
}

DIL_TEST_F(Drain, saved_strap_connects_without_a_scan)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:00:02", "Acme HR 2");
    wire_strap(strap);
    strap.advertising = false;   // a scan would never hear it: only the address can reach it
    MemoryStore store;
    store.saved.address = strap.address;
    store.saved.name    = "Acme HR 2";
    Seen      seen;
    PulseLink link(store, watch(seen));
    link.start();
    VERIFY(link.phase() == Phase::Connecting);
    VERIFY(pump_until(2000, [&] { return link.phase() == Phase::Connected; }));
}

DIL_TEST_F(Drain, reconnects_after_a_loss)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:00:03", "Acme HR 3");
    wire_strap(strap);
    MemoryStore store;
    store.saved.address = strap.address;
    Seen      seen;
    PulseLink link(store, watch(seen));
    link.start();
    VERIFY(pump_until(2000, [&] { return link.phase() == Phase::Connected; }));

    strap.disconnect_now("out of range");
    VERIFY(pump_until(500, [&] { return link.phase() == Phase::Waiting; }));
    COMPARE(link.last_error(), std::string("lost: out of range"));
    // The first back-off step is a second.
    VERIFY(pump_until(3000, [&] { return link.phase() == Phase::Connected; }));
    COMPARE(link.last_error(), std::string());
    VERIFY(strap.is_subscribed(kHeartRateService, kMeasurement));   // subscribed again: a new link starts clean
}

DIL_TEST_F(Drain, comes_back_when_the_strap_appears)
{
    MemoryStore store;
    store.saved.address = "C0:FF:EE:00:00:04";
    Seen      seen;
    PulseLink link(store, watch(seen));
    link.start();   // nobody there yet
    VERIFY(pump_until(500, [&] { return link.phase() == Phase::Waiting; }));
    VERIFY(link.last_error().find("could not connect") == 0);

    pump_for(1200);
    std::unique_ptr<dil::bt::fake::Peripheral> strap(new dil::bt::fake::Peripheral("C0:FF:EE:00:00:04", "Late"));
    wire_strap(*strap);
    VERIFY(pump_until(6000, [&] { return link.phase() == Phase::Connected; }));
    VERIFY(link.attempts() == 0);
}

DIL_TEST(Backoff, steps)
{
    COMPARE(PulseLink::backoff_ms(0), 1000);
    COMPARE(PulseLink::backoff_ms(1), 2000);
    COMPARE(PulseLink::backoff_ms(2), 5000);
    COMPARE(PulseLink::backoff_ms(3), 10000);
    COMPARE(PulseLink::backoff_ms(9), 30000);
}

DIL_TEST_F(Drain, a_picked_device_that_is_not_a_strap)
{
    dil::bt::fake::Peripheral lamp("C0:FF:EE:00:00:05", "Lamp");
    lamp.add_characteristic("ffe0", "ffe1", dil::bt::kWrite);
    MemoryStore store;
    Seen        seen;
    PulseLink   link(store, watch(seen));
    link.start();
    link.connect(lamp.address);
    VERIFY(pump_until(1000, [&] { return link.phase() == Phase::Idle && !link.last_error().empty(); }));
    COMPARE(link.last_error(), std::string("that device is not a heart-rate monitor"));
    VERIFY(store.saved.empty());   // not remembered
}

DIL_TEST_F(Drain, a_picked_strap_that_fails_does_not_retry)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:00:06", "Flaky");
    wire_strap(strap);
    strap.fail_next_connect = true;
    MemoryStore store;
    Seen        seen;
    PulseLink   link(store, watch(seen));
    link.start();
    link.connect(strap.address);
    VERIFY(pump_until(1000, [&] { return link.phase() == Phase::Idle && !link.last_error().empty(); }));
    pump_for(1500);
    VERIFY(link.phase() == Phase::Idle);   // the person is told, not overruled
}

DIL_TEST_F(Drain, the_person_disconnecting_stays_disconnected)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:00:07", "Acme HR 7");
    wire_strap(strap);
    MemoryStore store;
    store.saved.address = strap.address;
    Seen      seen;
    PulseLink link(store, watch(seen));
    link.start();
    VERIFY(pump_until(2000, [&] { return link.phase() == Phase::Connected; }));
    link.disconnect();
    VERIFY(link.phase() == Phase::Idle);
    pump_for(1500);
    VERIFY(link.phase() == Phase::Idle);
    VERIFY(!store.saved.empty());   // still remembered: the Connect button brings it back
}

DIL_TEST_F(Drain, bound_hides_and_refuses_other_straps)
{
    dil::bt::fake::Peripheral mine("C0:FF:EE:00:00:08", "Mine");
    dil::bt::fake::Peripheral theirs("C0:FF:EE:00:00:09", "Theirs");
    wire_strap(mine);
    wire_strap(theirs);
    MemoryStore store;
    store.saved.address = mine.address;
    Seen      seen;
    PulseLink link(store, watch(seen));
    link.start();
    VERIFY(pump_until(2000, [&] { return link.phase() == Phase::Connected; }));
    // Connected from the bare address, so the name came from GAP Device Name.
    VERIFY(pump_until(1000, [&] { return store.saved.name == "Mine"; }));

    link.set_bound(true);
    VERIFY(store.saved.bound);
    link.scan();
    pump_for(200);   // both have been heard by now
    COMPARE((int)link.found().size(), 1);
    COMPARE(link.found()[0].address, mine.address);

    link.connect(theirs.address);
    VERIFY(link.last_error().find("bound to Mine") == 0);
    VERIFY(link.phase() == Phase::Connected);   // and nothing was dropped

    link.set_bound(false);
    link.connect(theirs.address);
    VERIFY(pump_until(2000, [&] { return link.phase() == Phase::Connected && store.saved.address == theirs.address; }));
    VERIFY(!store.saved.bound);   // a new strap starts unbound
}

DIL_TEST_F(Drain, forget_drops_the_strap)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:00:0A", "Acme HR A");
    wire_strap(strap);
    MemoryStore store;
    store.saved.address = strap.address;
    Seen      seen;
    PulseLink link(store, watch(seen));
    link.start();
    VERIFY(pump_until(2000, [&] { return link.phase() == Phase::Connected; }));
    link.forget();
    VERIFY(link.phase() == Phase::Idle);
    VERIFY(store.saved.empty());
}

DIL_TEST_F(Drain, reset_energy_writes_the_control_point)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:00:0B", "Acme HR B");
    wire_strap(strap);
    MemoryStore store;
    store.saved.address = strap.address;
    Seen      seen;
    PulseLink link(store, watch(seen));
    link.start();
    VERIFY(pump_until(2000, [&] { return link.phase() == Phase::Connected; }));
    strap.clear_write_log();
    link.reset_energy();
    VERIFY(pump_until(1000, [&] { return !strap.write_log().empty(); }));
    const auto log = strap.write_log();
    COMPARE(log[0].characteristic, dil::bt::uuid(kControlPoint));
    COMPARE(log[0].value, std::string("\x01", 1));
    VERIFY(log[0].with_response);
}

//-----------------------------------------------------------------------------
// dil::bt::Link, as the guide describes it
//-----------------------------------------------------------------------------

DIL_TEST_F(Drain, link_finds_by_prefix_and_forwards_notifications)
{
    dil::bt::fake::Peripheral other("C0:FF:EE:00:01:01", "Kettle");
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:01:02", "acme hr 12");
    other.add_characteristic("ffe0", "ffe1", dil::bt::kWrite);
    wire_strap(strap);

    dil::bt::LinkConfig cfg;
    cfg.name_prefix      = "ACME HR";   // case-insensitive
    cfg.scan_duration_ms = 500;
    cfg.retry_delay_ms   = 100;
    int                 bpm = 0;
    bool                up  = false;
    dil::bt::LinkEvents ev;
    ev.on_ready = [&](std::shared_ptr<dil::bt::Gatt> g) {
        if (!g->find(kHeartRateService, kMeasurement))
            return false;
        g->subscribe(kHeartRateService, kMeasurement, true, [](const dil::bt::Result&) {});
        up = true;
        return true;
    };
    ev.on_notify = [&](const std::string&, const std::string& chr, const std::string& v) {
        if (chr == dil::bt::uuid(kMeasurement))
            bpm = parse_heart_rate(v).bpm;
    };
    auto link = dil::bt::Link::create(cfg, ev);
    link->start();
    VERIFY(pump_until(2000, [&] { return link->connected(); }));
    VERIFY(up);
    COMPARE(link->device_address(), strap.address);
    COMPARE(link->device_name(), std::string("acme hr 12"));
    strap.notify(kHeartRateService, kMeasurement, encode_heart_rate(99, true));
    VERIFY(pump_until(1000, [&] { return bpm == 99; }));
    link->stop();
}

// A remembered address that keeps failing: after remembered_attempts tries
// (3 by default) one round scans by name prefix instead, and finds the strap.
// on_connect_failed hears each failed try.
DIL_TEST_F(Drain, link_remembered_address_falls_back_to_a_scan)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:01:03", "Acme HR 13");
    wire_strap(strap);

    dil::bt::LinkConfig cfg;
    cfg.name_prefix      = "Acme";
    cfg.scan_duration_ms = 300;
    cfg.retry_delay_ms   = 100;
    int                 failed = 0;
    dil::bt::LinkEvents ev;
    ev.on_ready          = [](std::shared_ptr<dil::bt::Gatt>) { return true; };
    ev.on_connect_failed = [&](const std::string&, const std::string&) { ++failed; };
    auto link            = dil::bt::Link::create(cfg, ev);
    link->set_remembered("C0:FF:EE:00:01:99");   // gone for good
    link->start();
    VERIFY(pump_until(3000, [&] { return link->connected(); }));
    COMPARE(link->device_address(), strap.address);
    COMPARE(failed, 3);
    COMPARE(link->remembered(), std::string("C0:FF:EE:00:01:99"));   // updating it is the app's job
    link->stop();
}

// remembered_attempts = 0 keeps the address-only loop: no scan while
// something is remembered (forgetting it is what lets the prefix scan run).
DIL_TEST_F(Drain, link_remembered_attempts_zero_never_scans)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:01:06", "Acme HR 16");
    wire_strap(strap);

    dil::bt::LinkConfig cfg;
    cfg.name_prefix         = "Acme";
    cfg.scan_duration_ms    = 300;
    cfg.retry_delay_ms      = 100;
    cfg.remembered_attempts = 0;
    dil::bt::LinkEvents ev;
    ev.on_ready = [](std::shared_ptr<dil::bt::Gatt>) { return true; };
    auto link   = dil::bt::Link::create(cfg, ev);
    link->set_remembered("C0:FF:EE:00:01:98");
    link->start();
    pump_for(800);
    VERIFY(!link->connected());
    VERIFY(!link->scanning());

    link->set_remembered("");
    VERIFY(pump_until(2000, [&] { return link->connected(); }));
    COMPARE(link->device_address(), strap.address);
    link->stop();
}

// A lost connection reconnects at once; retry_delay_ms only spaces failures.
DIL_TEST_F(Drain, link_reconnects_at_once_after_a_loss)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:01:07", "Acme HR 17");
    wire_strap(strap);

    dil::bt::LinkConfig cfg;
    cfg.name_prefix    = "Acme";
    cfg.retry_delay_ms = 5000;
    dil::bt::LinkEvents ev;
    ev.on_ready = [](std::shared_ptr<dil::bt::Gatt>) { return true; };
    auto link   = dil::bt::Link::create(cfg, ev);
    link->set_remembered(strap.address);
    link->start();
    VERIFY(pump_until(1000, [&] { return link->connected(); }));
    strap.disconnect_now("out of range");
    VERIFY(pump_until(500, [&] { return !link->connected(); }));
    VERIFY(pump_until(1000, [&] { return link->connected(); }));   // well inside the 5 s
    link->stop();
}

// LinkConfig::services: the scan only hears devices advertising Heart Rate,
// so a prefix-matching kettle heard first is never a candidate.
DIL_TEST_F(Drain, link_scans_by_service)
{
    dil::bt::fake::Peripheral kettle("C0:FF:EE:00:01:08", "Acme Kettle");
    kettle.add_characteristic("ffe0", "ffe1", dil::bt::kWrite);
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:01:09", "Acme HR 19");
    wire_strap(strap);

    dil::bt::LinkConfig cfg;
    cfg.name_prefix      = "Acme";
    cfg.scan_duration_ms = 300;
    cfg.retry_delay_ms   = 100;
    cfg.services         = { kHeartRateService };
    int                 readies = 0;
    dil::bt::LinkEvents ev;
    ev.on_ready = [&](std::shared_ptr<dil::bt::Gatt>) {
        ++readies;
        return true;
    };
    auto link = dil::bt::Link::create(cfg, ev);
    link->start();
    VERIFY(pump_until(1000, [&] { return link->connected(); }));
    COMPARE(link->device_address(), strap.address);
    COMPARE(readies, 1);   // the kettle was never even tried
    link->stop();
}

// The fake's radio knobs: Bluetooth switched off ends the link with "bluetooth
// is off"; switched back on, Link finds the strap again by itself.
DIL_TEST_F(Drain, link_rides_out_bluetooth_switched_off)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:01:0A", "Acme HR 1A");
    wire_strap(strap);

    dil::bt::LinkConfig cfg;
    cfg.name_prefix      = "Acme";
    cfg.scan_duration_ms = 300;
    cfg.retry_delay_ms   = 100;
    std::string         lost;
    dil::bt::LinkEvents ev;
    ev.on_ready        = [](std::shared_ptr<dil::bt::Gatt>) { return true; };
    ev.on_disconnected = [&](const std::string& why) { lost = why; };
    auto link          = dil::bt::Link::create(cfg, ev);
    link->set_remembered(strap.address);
    link->start();
    VERIFY(pump_until(1000, [&] { return link->connected(); }));

    dil::bt::fake::set_power(dil::bt::Power::Off);
    VERIFY(pump_until(500, [&] { return !lost.empty(); }));
    COMPARE(lost, std::string("bluetooth is off"));

    dil::bt::fake::set_power(dil::bt::Power::On);
    VERIFY(pump_until(2000, [&] { return link->connected(); }));
    link->stop();
}

// A refused permission: scans fail with "no permission" until the dialog
// (scripted with set_access_answer) grants it.
DIL_TEST_F(Drain, refused_permission_until_the_dialog_grants_it)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:01:0B", "Acme HR 1B");
    wire_strap(strap);
    dil::bt::fake::set_access(false);
    dil::bt::fake::set_access_answer(true);
    VERIFY(!dil::bt::has_access());

    std::string          why = "-";
    dil::bt::ScanOptions opts;
    opts.duration_ms = 100;
    auto scan        = dil::bt::Scan::start(opts, [](const dil::bt::Advert&) {},
                                            [&](const std::string& w) { why = w; });
    VERIFY(pump_until(300, [&] { return why != "-"; }));
    COMPARE(why, std::string("no permission"));

    int granted = -1;
    dil::bt::request_access([&](bool g) { granted = g ? 1 : 0; });
    VERIFY(pump_until(300, [&] { return granted != -1; }));
    COMPARE(granted, 1);
    VERIFY(dil::bt::has_access());
}

DIL_TEST_F(Drain, link_selector_lists_and_connects_now)
{
    dil::bt::fake::Peripheral a("C0:FF:EE:00:01:04", "Acme HR 14");
    dil::bt::fake::Peripheral b("C0:FF:EE:00:01:05", "Acme HR 15");
    wire_strap(a);
    wire_strap(b);

    dil::bt::LinkConfig cfg;
    cfg.name_prefix      = "Acme";
    cfg.scan_duration_ms = 300;
    cfg.retry_delay_ms   = 100;
    dil::bt::LinkEvents ev;
    ev.on_ready = [](std::shared_ptr<dil::bt::Gatt>) { return true; };
    auto link   = dil::bt::Link::create(cfg, ev);
    link->open_selector();
    link->start();
    VERIFY(pump_until(1000, [&] { return link->discovered().size() == 2; }));
    VERIFY(!link->connected());   // a selector never auto-connects
    link->connect_now(b.address);
    VERIFY(pump_until(1000, [&] { return link->connected(); }));
    COMPARE(link->device_address(), b.address);
    COMPARE(link->remembered(), std::string());   // remembering is the app's job
    link->stop();
}
