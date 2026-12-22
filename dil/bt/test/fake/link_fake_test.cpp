// dil::bt::Link's idle loop and dil::bt::fake's radio knobs: the remembered
// address's scan fallback, the immediate first reconnect, on_connect_failed,
// the scan's service filter, and the adapter switching off or the permission
// being refused. Every callback goes through dil::after(), so a case drives
// time with pump_until(): run what is due, sleep 2 ms, repeat.

#include "dil/test/dil_test.h"

#include "dil/bt/dil_bt_fake.h"
#include "dil/bt/dil_bt_link.h"
#include "dil/runtime/dil_after.h"

#include <chrono>
#include <functional>
#include <memory>
#include <thread>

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
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return pred();
}

void pump_for(int ms)
{
    pump_until(ms, [] { return false; });
}

const char kHr[]  = "180d";
const char kHrm[] = "2a37";

void wire_hr(dil::bt::fake::Peripheral& p)
{
    p.add_characteristic(kHr, kHrm, dil::bt::kNotify);
}

struct Radio : dil::test::Fixture
{
    // Whatever a case did to the radio, the next one starts with it on and
    // permitted, and nothing of this case's still due.
    void cleanup() override
    {
        // The listener first: it captured the finished case's locals, and
        // reset_radio() may announce a power change to it.
        dil::bt::on_power_changed({});
        dil::bt::fake::reset_radio();
        pump_for(30);
    }
};

dil::bt::LinkConfig quick(const std::string& prefix)
{
    dil::bt::LinkConfig cfg;
    cfg.name_prefix      = prefix;
    cfg.scan_duration_ms = 200;
    cfg.retry_delay_ms   = 50;
    return cfg;
}

dil::bt::LinkEvents keep_all()
{
    dil::bt::LinkEvents ev;
    ev.on_ready = [](std::shared_ptr<dil::bt::Gatt>) { return true; };
    return ev;
}

} // namespace

//-----------------------------------------------------------------------------
// The remembered address and its scan fallback
//-----------------------------------------------------------------------------

DIL_TEST_F(Radio, remembered_falls_back_to_a_scan_after_n_failures)
{
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:01", "Acme HR 1");
    wire_hr(strap);

    dil::bt::LinkConfig cfg = quick("Acme");
    cfg.remembered_attempts = 2;
    dil::bt::LinkEvents ev  = keep_all();
    int                 failed_on_gone = 0;
    ev.on_connect_failed    = [&](const std::string& address, const std::string&) {
        if (address == "C0:00:00:00:00:99")
            ++failed_on_gone;
    };
    auto link = dil::bt::Link::create(cfg, ev);
    link->set_remembered("C0:00:00:00:00:99");   // gone for good
    link->start();
    VERIFY(pump_until(2000, [&] { return link->connected(); }));
    COMPARE(link->device_address(), strap.address);   // found by the fallback scan
    COMPARE(failed_on_gone, 2);                       // exactly N tries first
    COMPARE(link->remembered(), std::string("C0:00:00:00:00:99"));   // remembering stays the app's
    link->stop();
}

DIL_TEST_F(Radio, remembered_attempts_zero_never_scans)
{
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:02", "Acme HR 2");
    wire_hr(strap);

    dil::bt::LinkConfig cfg = quick("Acme");
    cfg.remembered_attempts = 0;
    int  scans              = 0;
    auto ev                 = keep_all();
    ev.on_scanning_changed  = [&] { ++scans; };
    auto link               = dil::bt::Link::create(cfg, ev);
    link->set_remembered("C0:00:00:00:00:98");
    link->start();
    pump_for(600);
    VERIFY(!link->connected());
    COMPARE(scans, 0);
    link->stop();
}

DIL_TEST_F(Radio, fallback_scan_takes_the_remembered_address_whatever_its_name)
{
    // Its name matches no prefix: only its address makes it a candidate.
    dil::bt::fake::Peripheral mine("C0:00:00:00:00:03", "zz-renamed");
    wire_hr(mine);
    mine.connectable = false;   // the first, direct attempt fails...

    dil::bt::LinkConfig cfg = quick("Acme");
    cfg.remembered_attempts = 1;
    bool scanned            = false;
    dil::bt::LinkEvents ev  = keep_all();
    std::shared_ptr<dil::bt::Link> link;
    ev.on_connect_failed   = [&](const std::string&, const std::string&) { mine.connectable = true; };
    ev.on_scanning_changed = [&] {
        if (link && link->scanning())
            scanned = true;
    };
    link = dil::bt::Link::create(cfg, ev);
    link->set_remembered(mine.address);
    link->start();
    VERIFY(pump_until(2000, [&] { return link->connected(); }));   // ...the scan round finds it by address
    VERIFY(scanned);
    COMPARE(link->device_address(), mine.address);
    COMPARE(link->device_name(), std::string("zz-renamed"));
    link->stop();
}

DIL_TEST_F(Radio, a_rejected_remembered_device_counts_toward_the_fallback)
{
    dil::bt::fake::Peripheral wrong("C0:00:00:00:00:04", "Lamp");   // no heart rate
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:05", "Acme HR 5");
    wire_hr(strap);

    dil::bt::LinkConfig cfg = quick("Acme");
    cfg.remembered_attempts = 2;
    dil::bt::LinkEvents ev;
    ev.on_ready = [](std::shared_ptr<dil::bt::Gatt> g) { return g->find(kHr, kHrm) != nullptr; };
    auto link   = dil::bt::Link::create(cfg, ev);
    link->set_remembered(wrong.address);
    link->start();
    VERIFY(pump_until(2000, [&] { return link->connected(); }));
    COMPARE(link->device_address(), strap.address);
    link->stop();
}

//-----------------------------------------------------------------------------
// Reconnecting after a loss
//-----------------------------------------------------------------------------

DIL_TEST_F(Radio, reconnect_after_a_loss_is_immediate)
{
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:06", "Acme HR 6");
    wire_hr(strap);

    dil::bt::LinkConfig cfg = quick("Acme");
    cfg.retry_delay_ms      = 5000;   // long: a reconnect inside it is the immediate one
    int  lost               = 0;
    auto ev                 = keep_all();
    ev.on_disconnected      = [&](const std::string& why) {
        ++lost;
        COMPARE(why, std::string("out of range"));
    };
    auto link = dil::bt::Link::create(cfg, ev);
    link->set_remembered(strap.address);
    link->start();
    VERIFY(pump_until(1000, [&] { return link->connected(); }));

    strap.disconnect_now("out of range");
    VERIFY(pump_until(500, [&] { return lost == 1; }));
    VERIFY(pump_until(1000, [&] { return link->connected(); }));
    link->stop();
}

DIL_TEST_F(Radio, a_failed_first_reconnect_waits_retry_delay)
{
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:07", "Acme HR 7");
    wire_hr(strap);

    dil::bt::LinkConfig cfg = quick("Acme");
    cfg.retry_delay_ms      = 600;
    cfg.remembered_attempts = 0;   // address only, so every attempt is a connect
    int  failures           = 0;
    auto ev                 = keep_all();
    ev.on_connect_failed    = [&](const std::string&, const std::string&) { ++failures; };
    auto link               = dil::bt::Link::create(cfg, ev);
    link->set_remembered(strap.address);
    link->start();
    VERIFY(pump_until(1000, [&] { return link->connected(); }));

    strap.connectable = false;
    strap.disconnect_now("out of range");
    VERIFY(pump_until(300, [&] { return failures == 1; }));   // the immediate attempt, failed
    pump_for(250);
    COMPARE(failures, 1);                                       // and the next waits
    VERIFY(pump_until(1500, [&] { return failures == 2; }));
    link->stop();
}

DIL_TEST_F(Radio, on_connect_failed_names_the_address_and_why)
{
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:08", "Acme HR 8");
    wire_hr(strap);
    strap.fail_next_connect = true;

    std::string address, why;
    auto        ev       = keep_all();
    ev.on_connect_failed = [&](const std::string& a, const std::string& w) {
        address = a;
        why     = w;
    };
    auto link = dil::bt::Link::create(quick("Acme"), ev);
    link->start();
    link->connect_now(strap.address);
    VERIFY(pump_until(1000, [&] { return !why.empty(); }));
    COMPARE(address, strap.address);
    COMPARE(why, std::string("connection failed"));
    VERIFY(pump_until(2000, [&] { return link->connected(); }));   // and it carried on
    link->stop();
}

// Review 2026-11-06b: connect_now() while connected closed the link without a
// word and left connected() true, so the attempt read as connected (gatt()
// handed it out), the old link's on_disconnected never came, and the attempt
// failing was reported as a lost connection rather than a failed connect.
DIL_TEST_F(Radio, connect_now_while_connected_ends_the_old_link_first)
{
    dil::bt::fake::Peripheral a("C0:00:00:00:00:13", "Acme HR 13");
    dil::bt::fake::Peripheral b("C0:00:00:00:00:14", "Acme HR 14");
    wire_hr(a);
    wire_hr(b);
    std::vector<std::string> lost, failed;
    auto ev              = keep_all();
    ev.on_disconnected   = [&](const std::string& why) { lost.push_back(why); };
    ev.on_connect_failed = [&](const std::string& addr, const std::string&) { failed.push_back(addr); };
    auto link = dil::bt::Link::create(quick("Acme"), ev);
    link->set_remembered(a.address);
    link->start();
    VERIFY(pump_until(1000, [&] { return link->connected(); }));
    COMPARE(link->device_address(), a.address);

    b.fail_next_connect = true;
    link->connect_now(b.address);
    VERIFY(!link->connected());           // the attempt is not a connection
    VERIFY(link->gatt() == nullptr);
    COMPARE(lost.size(), (size_t)1);      // the old link said goodbye, once
    VERIFY(pump_until(1000, [&] { return !failed.empty(); }));
    COMPARE(failed[0], b.address);        // a failed connect, not a second loss
    COMPARE(lost.size(), (size_t)1);
    link->stop();
}

DIL_TEST_F(Radio, a_rejected_candidate_is_not_a_connect_failure)
{
    dil::bt::fake::Peripheral lamp("C0:00:00:00:00:09", "Acme Lamp");
    int                       failures = 0, readies = 0;
    dil::bt::LinkEvents       ev;
    ev.on_ready = [&](std::shared_ptr<dil::bt::Gatt>) {
        ++readies;
        return false;
    };
    ev.on_connect_failed = [&](const std::string&, const std::string&) { ++failures; };
    auto link            = dil::bt::Link::create(quick("Acme"), ev);
    link->start();
    VERIFY(pump_until(1000, [&] { return readies >= 1; }));
    COMPARE(failures, 0);
    link->stop();
}

//-----------------------------------------------------------------------------
// Scanning by service
//-----------------------------------------------------------------------------

DIL_TEST_F(Radio, link_scans_by_service)
{
    // Both match the prefix; the kettle is heard first, but does not
    // advertise Heart Rate, so the filtered scan never reports it.
    dil::bt::fake::Peripheral kettle("C0:00:00:00:00:0A", "Acme Kettle");
    kettle.add_characteristic("ffe0", "ffe1", dil::bt::kWrite);
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:0B", "Acme HR B");
    wire_hr(strap);

    dil::bt::LinkConfig cfg = quick("Acme");
    cfg.services            = { kHr };
    auto link               = dil::bt::Link::create(cfg, keep_all());
    link->start();
    VERIFY(pump_until(1000, [&] { return link->connected(); }));
    COMPARE(link->device_address(), strap.address);
    link->stop();
}

DIL_TEST_F(Radio, selector_ignores_services_unless_asked)
{
    dil::bt::fake::Peripheral kettle("C0:00:00:00:00:0C", "Kettle");
    kettle.add_characteristic("ffe0", "ffe1", dil::bt::kWrite);
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:0D", "Strap");
    wire_hr(strap);

    dil::bt::LinkConfig cfg = quick("");
    cfg.services            = { kHr };
    auto link               = dil::bt::Link::create(cfg, keep_all());
    link->open_selector();
    link->start();
    VERIFY(pump_until(1000, [&] { return link->discovered().size() == 2; }));
    link->stop();

    cfg.selector_uses_services = true;
    auto filtered              = dil::bt::Link::create(cfg, keep_all());
    filtered->open_selector();
    filtered->start();
    pump_for(150);
    COMPARE((int)filtered->discovered().size(), 1);
    COMPARE(filtered->discovered()[0].address, strap.address);
    filtered->stop();
}

DIL_TEST_F(Radio, fake_scan_honours_the_service_filter)
{
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:0E", "Strap");
    wire_hr(strap);
    strap.add_characteristic("180f", "2a19", dil::bt::kRead);   // Battery: declared...
    dil::bt::fake::Peripheral quiet("C0:00:00:00:00:0F", "Quiet");
    wire_hr(quiet);
    quiet.advertised_services = { "180f" };                       // ...but this one advertises only it

    std::vector<dil::bt::Advert> seen;
    dil::bt::ScanOptions         opts;
    opts.services    = { "0x180D" };   // any spelling of a short UUID
    opts.duration_ms = 100;
    bool stopped     = false;
    auto scan        = dil::bt::Scan::start(
        opts, [&](const dil::bt::Advert& a) { seen.push_back(a); }, [&](const std::string&) { stopped = true; });
    VERIFY(pump_until(500, [&] { return stopped; }));
    COMPARE((int)seen.size(), 1);
    COMPARE(seen[0].address, strap.address);
    COMPARE((int)seen[0].services.size(), 2);   // everything it declared
    COMPARE(seen[0].services[0], dil::bt::uuid(kHr));
}

//-----------------------------------------------------------------------------
// The adapter switching off, and permissions
//-----------------------------------------------------------------------------

DIL_TEST_F(Radio, power_off_ends_scans_and_connections)
{
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:10", "Strap");
    wire_hr(strap);

    std::vector<dil::bt::Power> heard;
    dil::bt::on_power_changed([&](dil::bt::Power p) { heard.push_back(p); });

    dil::bt::ScanOptions opts;
    opts.duration_ms = 0;   // until stopped
    std::string scan_why = "-";
    auto        scan     = dil::bt::Scan::start(opts, [](const dil::bt::Advert&) {},
                                                [&](const std::string& w) { scan_why = w; });
    std::string         closed_why = "-";
    bool                ready      = false;
    dil::bt::GattEvents gev;
    gev.on_ready  = [&] { ready = true; };
    gev.on_closed = [&](const std::string& w) { closed_why = w; };
    auto gatt     = dil::bt::Gatt::connect(strap.address, {}, gev);
    VERIFY(pump_until(500, [&] { return ready; }));

    dil::bt::fake::set_power(dil::bt::Power::Off);
    VERIFY(dil::bt::power() == dil::bt::Power::Off);
    VERIFY(pump_until(500, [&] { return scan_why != "-" && closed_why != "-" && !heard.empty(); }));
    COMPARE(scan_why, std::string("bluetooth is off"));
    COMPARE(closed_why, std::string("bluetooth is off"));
    VERIFY(heard.back() == dil::bt::Power::Off);
    VERIFY(!scan->running());

    // While off, a new scan fails on the next frame with the same words.
    std::string again = "-";
    auto        s2    = dil::bt::Scan::start(opts, [](const dil::bt::Advert&) {},
                                             [&](const std::string& w) { again = w; });
    VERIFY(pump_until(200, [&] { return again != "-"; }));
    COMPARE(again, std::string("bluetooth is off"));
}

DIL_TEST_F(Radio, request_power_on_follows_the_scripted_answer)
{
    std::vector<dil::bt::Power> heard;
    dil::bt::on_power_changed([&](dil::bt::Power p) { heard.push_back(p); });
    dil::bt::fake::set_power(dil::bt::Power::Off);
    VERIFY(pump_until(200, [&] { return heard.size() == 1; }));

    dil::bt::fake::set_power_on_answer(false);   // "Deny"
    VERIFY(dil::bt::request_power_on());
    pump_for(100);
    VERIFY(dil::bt::power() == dil::bt::Power::Off);

    dil::bt::fake::set_power_on_answer(true);    // "Allow"
    VERIFY(dil::bt::request_power_on());
    VERIFY(pump_until(500, [&] { return dil::bt::power() == dil::bt::Power::On && heard.size() == 3; }));
    VERIFY(heard[1] == dil::bt::Power::TurningOn);
    VERIFY(heard[2] == dil::bt::Power::On);
}

DIL_TEST_F(Radio, refused_permission_fails_scans_until_granted)
{
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:11", "Strap");
    wire_hr(strap);
    dil::bt::fake::set_access(false);
    VERIFY(!dil::bt::has_access());
    COMPARE((int)dil::bt::access_permissions().size(), 2);

    dil::bt::ScanOptions opts;
    opts.duration_ms = 100;
    std::string why  = "-";
    auto        scan = dil::bt::Scan::start(opts, [](const dil::bt::Advert&) {},
                                            [&](const std::string& w) { why = w; });
    VERIFY(pump_until(200, [&] { return why != "-"; }));
    COMPARE(why, std::string("no permission"));

    std::string closed = "-";
    dil::bt::GattEvents gev;
    gev.on_closed = [&](const std::string& w) { closed = w; };
    auto gatt     = dil::bt::Gatt::connect(strap.address, {}, gev);
    VERIFY(pump_until(200, [&] { return closed != "-"; }));
    COMPARE(closed, std::string("no permission"));

    int answer = -1;
    dil::bt::fake::set_access_answer(false);   // the dialog: "Don't allow"
    dil::bt::request_access([&](bool g) { answer = g ? 1 : 0; });
    VERIFY(pump_until(200, [&] { return answer != -1; }));
    COMPARE(answer, 0);
    VERIFY(!dil::bt::has_access());

    answer = -1;
    dil::bt::fake::set_access_answer(true);    // "Allow"
    dil::bt::request_access([&](bool g) { answer = g ? 1 : 0; });
    VERIFY(pump_until(200, [&] { return answer != -1; }));
    COMPARE(answer, 1);
    VERIFY(dil::bt::has_access());

    int found = 0;
    auto s2   = dil::bt::Scan::start(opts, [&](const dil::bt::Advert&) { ++found; }, [](const std::string&) {});
    VERIFY(pump_until(300, [&] { return found == 1; }));
}

DIL_TEST_F(Radio, link_rides_out_a_power_cycle)
{
    dil::bt::fake::Peripheral strap("C0:00:00:00:00:12", "Acme HR 12");
    wire_hr(strap);

    std::string lost;
    auto        ev    = keep_all();
    ev.on_disconnected = [&](const std::string& why) { lost = why; };
    auto link         = dil::bt::Link::create(quick("Acme"), ev);
    link->set_remembered(strap.address);
    link->start();
    VERIFY(pump_until(1000, [&] { return link->connected(); }));

    dil::bt::fake::set_power(dil::bt::Power::Off);
    VERIFY(pump_until(500, [&] { return !lost.empty(); }));
    COMPARE(lost, std::string("bluetooth is off"));
    pump_for(300);   // retries while off fail, quietly
    VERIFY(!link->connected());

    dil::bt::fake::set_power(dil::bt::Power::On);
    VERIFY(pump_until(2000, [&] { return link->connected(); }));
    link->stop();
}
