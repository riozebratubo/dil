// dil::bt's CoreBluetooth backend against a fake central: the adapter's states and the usage
// string, scanning, a GATT link from connect to notify (both write kinds, flow control), errors, a device that
// drops, timeouts, the per-host identifiers of Q16 (retrieve, the scan-match fallback, a MAC that matches
// nothing), and dil::bt::Link on top -- found by scan, dropped, found again by its remembered identifier.
//
// The backend is #included, so the fake implements its apple::Central and the Hub runs exactly as it does over
// CoreBluetooth: on its own serial dispatch queue, answering the frame thread (this one, pumping) through
// dil::post(). The fake answers asynchronously on that queue, as CoreBluetooth's delegate does.

#include "dil/bt/dil_bt_apple.mm"

#include "dil/bt/dil_bt_link.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_loop.h"

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace bt    = dil::bt;
namespace apple = dil::bt::apple;

namespace {

// Two peripherals: P1 ("an app", one service ffe0 with ffe1 read/write/write-no-response/notify and ffe2
// read-only) and P2 ("Watch", advertising 180d), by identifier.
const char kP1[] = "6F1A2B3C-0000-4000-8000-00000000AA01";
const char kP2[] = "6F1A2B3C-0000-4000-8000-00000000AA02";

struct FakeChr
{
    uint64_t    h = 0;
    std::string uuid;
    int         props = 0;
    std::string value;
    bool        notifying = false;
};

struct FakeSvc
{
    uint64_t             h = 0;
    std::string          uuid;
    std::vector<FakeChr> chrs;
};

struct FakePeer
{
    std::string              id, name;
    int                      rssi = -60;
    std::vector<std::string> adv_services;
    int                      mfg_id = -1;
    std::string              mfg;
    bool                     known = false;   // retrievePeripheralsWithIdentifiers: finds it without a scan
    bool                     seen  = false;   // a scan returned it
    bool                     connected = false, connecting = false;
    std::vector<FakeSvc>     svcs;
    bool                     can_send = true;
    int                      max_wwr  = 182;
};

class FakeCentral;

// The fake world. Its state is the hub queue's (the test reaches it through on_q()); the counters and switches
// the test sets before the call that reads them are atomics.
struct World
{
    std::mutex       m;
    dispatch_queue_t q = nullptr;   // under m
    std::vector<std::string> log;   // under m: "scan", "stop", "connect:<id>", "cancel:<id>", "write:...", ...

    std::atomic<bool> usage{ true };
    std::atomic<int>  auth{ (int)apple::Authorization::Allowed };
    std::atomic<int>  made{ 0 };
    std::atomic<int>  connect_failures{ 0 };
    std::atomic<int>  read_delay_ms{ 0 };
    std::atomic<bool> read_silent{ false };
    std::atomic<int>  cancel_delay_ms{ 20 };   // when a cancel's didDisconnect comes

    // Queue only.
    apple::CentralState             state = apple::CentralState::PoweredOn;
    std::map<std::string, FakePeer> peers;
    FakeCentral*                    current = nullptr;
    bool                            scanning = false;
    std::vector<std::string>        filter;

    World()
    {
        FakePeer p;
        p.id           = kP1;
        p.name         = "DILSENSOR-1";
        p.adv_services = { bt::uuid("ffe0") };
        p.mfg_id       = 0x4c4b;
        p.mfg          = std::string("\x01\x02\x03", 3);
        FakeSvc s;
        s.h    = 10;
        s.uuid = bt::uuid("ffe0");
        FakeChr c;
        c.h     = 11;
        c.uuid  = bt::uuid("ffe1");
        c.props = bt::kRead | bt::kWrite | bt::kWriteNoResponse | bt::kNotify;
        c.value = "hello";
        s.chrs.push_back(c);
        FakeChr c2;
        c2.h     = 13;
        c2.uuid  = bt::uuid("ffe2");
        c2.props = bt::kRead;
        c2.value = "second";
        s.chrs.push_back(c2);
        p.svcs.push_back(s);
        peers[p.id] = p;

        FakePeer w;
        w.id           = kP2;
        w.name         = "Watch";
        w.rssi         = -80;
        w.adv_services = { bt::uuid("180d") };
        peers[w.id]    = w;
    }

    void note(const std::string& s)
    {
        std::lock_guard<std::mutex> l(m);
        log.push_back(s);
    }
    std::vector<std::string> log_now()
    {
        std::lock_guard<std::mutex> l(m);
        return log;
    }
    int count(const std::string& prefix)
    {
        int n = 0;
        for (const std::string& s : log_now())
            n += s.compare(0, prefix.size(), prefix) == 0;
        return n;
    }

    // Runs `fn` on the hub's queue, as a CoreBluetooth delegate callback would, and waits for it (directly while
    // no central has been made: a test setting the world up before the first dil::bt call).
    void on_q(const std::function<void()>& fn)
    {
        dispatch_queue_t q;
        {
            std::lock_guard<std::mutex> l(m);
            q = this->q;
        }
        if (q)
            apple::run_sync(q, fn);
        else
            fn();   // no central yet: nothing else touches the world
    }

    apple::Platform platform();

    // Test-side events.
    void advertise(const std::string& id, int rssi = 0);
    void notify(const std::string& id, uint64_t chr, const std::string& value);
    void drop(const std::string& id);
    void set_state(apple::CentralState s);
};

class FakeCentral : public apple::Central
{
public:
    FakeCentral(World* w, dispatch_queue_t q) : w_(w), q_(q) { w_->current = this; }
    ~FakeCentral() override
    {
        if (w_->current == this)
            w_->current = nullptr;
    }

    apple::CentralSink* sink = nullptr;

    // Later on the queue, as CoreBluetooth answers; nothing once this central is gone.
    void later(std::function<void()> fn, int ms = 1)
    {
        std::weak_ptr<bool> alive = alive_;
        apple::run_after(q_, ms, [alive, fn] {
            if (alive.lock())
                fn();
        });
    }

    void start(apple::CentralSink* s) override
    {
        sink = s;
        later([this] { sink->on_state(w_->state); });
    }
    void scan(const std::vector<std::string>& services) override
    {
        w_->scanning = true;
        w_->filter   = services;
        std::string f;
        for (auto& u : services)
            f += (f.empty() ? "" : ",") + u.substr(4, 4);
        w_->note("scan:" + f);
    }
    void stop_scan() override
    {
        w_->scanning = false;
        w_->note("stop");
    }
    bool retrieve(const std::string& id, std::string* name) override
    {
        auto it = w_->peers.find(id);
        if (it == w_->peers.end() || !(it->second.known || it->second.seen))
            return false;
        if (name)
            *name = it->second.name;
        return true;
    }
    void connect(const std::string& id) override
    {
        w_->note("connect:" + id);
        auto it = w_->peers.find(id);
        if (it == w_->peers.end())
            return;
        it->second.connecting = true;
        later([this, id] {
            FakePeer& p = w_->peers[id];
            if (!p.connecting)
                return;
            p.connecting = false;
            if (w_->connect_failures.load() > 0)
            {
                --w_->connect_failures;
                sink->on_connect_failed(id, "Failed to connect to the peripheral.");
                return;
            }
            p.connected = true;
            sink->on_connected(id);
        }, 5);
    }
    void cancel(const std::string& id) override
    {
        w_->note("cancel:" + id);
        later([this, id] {
            FakePeer& p = w_->peers[id];
            const bool was = p.connected || p.connecting;
            p.connected = p.connecting = false;
            for (auto& s : p.svcs)
                for (auto& c : s.chrs)
                    c.notifying = false;
            if (was)
            {
                w_->note("disconnected:" + id);
                sink->on_disconnected(id, "");
            }
        }, w_->cancel_delay_ms.load());
    }
    void discover_services(const std::string& id) override
    {
        later([this, id] {
            std::vector<apple::ServiceInfo> list;
            for (auto& s : w_->peers[id].svcs)
            {
                apple::ServiceInfo si;
                si.handle = s.h;
                si.uuid   = s.uuid;
                list.push_back(si);
            }
            sink->on_services(id, list, "");
        });
    }
    void discover_characteristics(const std::string& id, uint64_t service) override
    {
        later([this, id, service] {
            std::vector<apple::CharInfo> list;
            for (auto& s : w_->peers[id].svcs)
                if (s.h == service)
                    for (auto& c : s.chrs)
                    {
                        apple::CharInfo ci;
                        ci.handle     = c.h;
                        ci.uuid       = c.uuid;
                        ci.properties = c.props;
                        list.push_back(ci);
                    }
            sink->on_characteristics(id, service, list, "");
        });
    }
    FakeChr* chr(const std::string& id, uint64_t h)
    {
        for (auto& s : w_->peers[id].svcs)
            for (auto& c : s.chrs)
                if (c.h == h)
                    return &c;
        return nullptr;
    }
    void read(const std::string& id, uint64_t h) override
    {
        if (w_->read_silent.load())
            return;
        later([this, id, h] {
            if (FakeChr* c = chr(id, h))
                sink->on_value(id, h, c->value, "");
        }, 1 + w_->read_delay_ms.load());
    }
    void write(const std::string& id, uint64_t h, const std::string& value, bool with_response) override
    {
        FakePeer& p = w_->peers[id];
        if (!with_response && !p.can_send)
        {
            w_->note("dropped:" + value);   // what CoreBluetooth does with a write it had no room for
            return;
        }
        w_->note(std::string(with_response ? "write-req:" : "write-cmd:") + value);
        if (!with_response)
        {
            if (FakeChr* c = chr(id, h))
                c->value = value;
            return;
        }
        later([this, id, h, value] {
            FakeChr* c = chr(id, h);
            if (value == "FAIL")
            {
                sink->on_wrote(id, h, "GATT status 3 (Writing is not permitted.)");
                return;
            }
            if (c)
                c->value = value;
            sink->on_wrote(id, h, "");
        });
    }
    bool can_write_without_response(const std::string& id) override { return w_->peers[id].can_send; }
    int  max_write(const std::string& id, bool with_response) override
    {
        return with_response ? 512 : w_->peers[id].max_wwr;
    }
    void set_notify(const std::string& id, uint64_t h, bool on) override
    {
        later([this, id, h, on] {
            if (FakeChr* c = chr(id, h))
                c->notifying = on;
            sink->on_notify_state(id, h, on, "");
        });
    }
    void read_rssi(const std::string& id) override
    {
        later([this, id] { sink->on_rssi(id, w_->peers[id].rssi, ""); });
    }

private:
    World*                w_;
    dispatch_queue_t      q_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

apple::Platform World::platform()
{
    apple::Platform p;
    p.usage_present = [this] { return usage.load(); };
    p.authorization = [this] { return (apple::Authorization)auth.load(); };
    p.make_central  = [this](dispatch_queue_t queue) -> std::unique_ptr<apple::Central> {
        {
            std::lock_guard<std::mutex> l(m);
            q = queue;
        }
        ++made;
        return std::unique_ptr<apple::Central>(new FakeCentral(this, queue));
    };
    return p;
}

void World::advertise(const std::string& id, int rssi)
{
    on_q([this, id, rssi] {
        FakePeer& p = peers[id];
        if (!current || !scanning)
            return;
        if (!filter.empty())
        {
            bool hit = false;
            for (auto& u : p.adv_services)
                hit = hit || std::find(filter.begin(), filter.end(), u) != filter.end();
            if (!hit)
                return;
        }
        p.seen = true;
        apple::AdvertInfo a;
        a.id                = p.id;
        a.name              = p.name;
        a.rssi              = rssi ? rssi : p.rssi;
        a.services          = p.adv_services;
        a.manufacturer_id   = p.mfg_id;
        a.manufacturer_data = p.mfg;
        current->sink->on_advert(a);
    });
}

void World::notify(const std::string& id, uint64_t h, const std::string& value)
{
    on_q([this, id, h, value] {
        if (!current || !peers[id].connected)
            return;
        if (FakeChr* c = current->chr(id, h))
            if (c->notifying)
                current->sink->on_value(id, h, value, "");
    });
}

void World::drop(const std::string& id)
{
    on_q([this, id] {
        FakePeer& p = peers[id];
        if (!current || !p.connected)
            return;
        p.connected = false;
        current->sink->on_disconnected(id, "The specified device has disconnected from us.");
    });
}

void World::set_state(apple::CentralState s)
{
    on_q([this, s] {
        state = s;
        if (s != apple::CentralState::PoweredOn)
            for (auto& kv : peers)
                kv.second.connected = kv.second.connecting = false;   // CoreBluetooth says nothing per link
        if (current)
            current->sink->on_state(s);
    });
}

struct Env
{
    World w;
    explicit Env(apple::CentralState initial = apple::CentralState::PoweredOn)
    {
        apple::reset();
        w.state = initial;
        apple::set_platform(w.platform());
    }
    ~Env()
    {
        bt::on_power_changed(nullptr);
        apple::reset();
        apple::set_platform(apple::Platform());
        dil::cancel_all_timers();
    }
};

bool until(const std::function<bool()>& f, int ms = 4000) { return dil::test::wait_until(f, ms); }

struct LinkProbe
{
    bool                     ready = false;
    std::string              closed = "unset";
    std::vector<std::string> notes;
    bt::GattEvents events()
    {
        bt::GattEvents ev;
        ev.on_ready  = [this] { ready = true; };
        ev.on_notify = [this](const std::string& s, const std::string& c, const std::string& v) {
            notes.push_back(s.substr(4, 4) + "/" + c.substr(4, 4) + "/" + v);
        };
        ev.on_closed = [this](const std::string& w) { closed = w; };
        return ev;
    }
};

} // namespace

//-----------------------------------------------------------------------------
// The adapter
//-----------------------------------------------------------------------------

DIL_TEST(BtApple, power_follows_the_central_state)
{
    Env env;
    COMPARE((int)bt::power(), (int)bt::Power::On);
    COMPARE(env.w.made.load(), 1);
    VERIFY(bt::has_access());
    VERIFY(!bt::request_power_on());   // a Mac app cannot ask
    VERIFY(bt::access_permissions().empty());
    VERIFY(bt::paired().empty());

    std::vector<bt::Power> seen;
    bt::on_power_changed([&](bt::Power p) { seen.push_back(p); });
    env.w.set_state(apple::CentralState::PoweredOff);
    VERIFY(until([&] { return !seen.empty(); }));
    COMPARE((int)seen.back(), (int)bt::Power::Off);
    COMPARE((int)bt::power(), (int)bt::Power::Off);
    env.w.set_state(apple::CentralState::Resetting);
    VERIFY(until([&] { return seen.size() >= 2; }));
    COMPARE((int)seen.back(), (int)bt::Power::TurningOn);
    env.w.set_state(apple::CentralState::PoweredOn);
    VERIFY(until([&] { return seen.size() >= 3; }));
    COMPARE((int)seen.back(), (int)bt::Power::On);
    env.w.set_state(apple::CentralState::Unsupported);
    VERIFY(until([&] { return bt::power() == bt::Power::Unsupported; }));
}

DIL_TEST(BtApple, a_missing_usage_string_fails_every_call_and_never_makes_a_manager)
{
    Env env;
    env.w.usage = false;
    COMPARE((int)bt::power(), (int)bt::Power::Unsupported);
    VERIFY(!bt::has_access());

    int granted = -1;
    bt::request_access([&](bool g) { granted = g; });
    std::string scan_why = "unset";
    auto s = bt::Scan::start({}, [](const bt::Advert&) {}, [&](const std::string& w) { scan_why = w; });
    LinkProbe probe;
    auto g = bt::Gatt::connect(kP1, {}, probe.events());
    std::string op_why = "unset";
    g->read("ffe0", "ffe1", [&](const bt::Result& r) { op_why = r.ok ? "ok" : r.error; });
    VERIFY(until([&] { return granted != -1 && scan_why != "unset" && probe.closed != "unset"; }));
    COMPARE(granted, 0);
    VERIFY(scan_why.find("NSBluetoothAlwaysUsageDescription") != std::string::npos);
    VERIFY(scan_why.find("MacManifest.json") != std::string::npos);
    COMPARE(probe.closed, scan_why);
    VERIFY(!s->running());
    COMPARE((int)g->state(), (int)bt::State::Closed);
    dil::test::wait(50);
    // Its one answer, as dil_bt.h promises ("disconnected"); only the app's own close() silences a call.
    COMPARE(op_why, std::string("disconnected"));
    COMPARE(env.w.made.load(), 0);   // TCC never saw a CBCentralManager
}

DIL_TEST(BtApple, unauthorized_says_no_permission)
{
    Env env(apple::CentralState::Unauthorized);
    env.w.auth = (int)apple::Authorization::Denied;
    COMPARE((int)bt::power(), (int)bt::Power::Off);
    VERIFY(!bt::has_access());
    int granted = -1;
    bt::request_access([&](bool g) { granted = g; });
    std::string scan_why = "unset";
    auto s = bt::Scan::start({}, [](const bt::Advert&) {}, [&](const std::string& w) { scan_why = w; });
    LinkProbe probe;
    auto g = bt::Gatt::connect(kP1, {}, probe.events());
    VERIFY(until([&] { return granted != -1 && scan_why != "unset" && probe.closed != "unset"; }));
    COMPARE(granted, 0);
    VERIFY(scan_why.find("no permission") == 0);
    VERIFY(scan_why.find("Privacy & Security") != std::string::npos);
    COMPARE(probe.closed, scan_why);
}

DIL_TEST(BtApple, request_access_answers_once_the_prompt_is_answered)
{
    Env env(apple::CentralState::Unknown);   // the TCC prompt is up
    env.w.auth = (int)apple::Authorization::NotDetermined;
    COMPARE((int)bt::power(), (int)bt::Power::Off);
    int granted = -1;
    bt::request_access([&](bool g) { granted = g; });
    dil::test::wait(50);
    COMPARE(granted, -1);
    env.w.auth = (int)apple::Authorization::Allowed;   // the person said yes
    env.w.set_state(apple::CentralState::PoweredOn);
    VERIFY(until([&] { return granted != -1; }));
    COMPARE(granted, 1);
    VERIFY(bt::has_access());
}

DIL_TEST(BtApple, powered_off_says_so)
{
    Env env(apple::CentralState::PoweredOff);
    COMPARE((int)bt::power(), (int)bt::Power::Off);
    std::string scan_why = "unset";
    auto s = bt::Scan::start({}, [](const bt::Advert&) {}, [&](const std::string& w) { scan_why = w; });
    LinkProbe probe;
    auto g = bt::Gatt::connect(kP1, {}, probe.events());
    VERIFY(until([&] { return scan_why != "unset" && probe.closed != "unset"; }));
    COMPARE(scan_why, std::string("bluetooth is off"));
    COMPARE(probe.closed, std::string("bluetooth is off"));
}

DIL_TEST(BtApple, classic_is_unsupported)
{
    Env env;
    std::string why = "unset", rf = "unset";
    auto d = bt::Discovery::start([](const bt::Device&) {}, [&](const std::string& w) { why = w; });
    bt::StreamEvents ev;
    ev.on_closed = [&](const std::string& w) { rf = w; };
    auto r = bt::Rfcomm::connect("00:11:22:33:44:55", {}, ev);
    VERIFY(until([&] { return why != "unset" && rf != "unset"; }));
    COMPARE(why, std::string("unsupported"));
    COMPARE(rf, std::string("unsupported"));
    VERIFY(!r->send("x"));
}

//-----------------------------------------------------------------------------
// Scanning
//-----------------------------------------------------------------------------

DIL_TEST(BtApple, a_scan_hears_adverts_and_stops)
{
    Env env;
    std::vector<bt::Advert> heard;
    std::string stopped = "unset";
    bt::ScanOptions o;
    o.services = { "FFE0" };
    o.every_advert = true;   // a repeat advert's RSSI is news only to a scan that follows the signal (dil_bt.h)
    auto s = bt::Scan::start(o, [&](const bt::Advert& a) { heard.push_back(a); },
                             [&](const std::string& w) { stopped = w; });
    VERIFY(until([&] { return env.w.count("scan:") == 1; }));
    COMPARE(env.w.log_now()[0], std::string("scan:ffe0"));   // the filter reaches CoreBluetooth, full form
    env.w.advertise(kP1, -60);
    env.w.advertise(kP2);   // 180d: CoreBluetooth's filter drops it
    VERIFY(until([&] { return !heard.empty(); }));
    COMPARE(heard[0].address, std::string(kP1));   // Q16: the per-host identifier
    COMPARE(heard[0].name, std::string("DILSENSOR-1"));
    COMPARE(heard[0].rssi, -60);
    COMPARE(heard[0].manufacturer_id, 0x4c4b);
    COMPARE(heard[0].manufacturer_data, std::string("\x01\x02\x03", 3));
    VERIFY(heard[0].services.size() == 1 && heard[0].services[0] == "0000ffe0-0000-1000-8000-00805f9b34fb");
    env.w.advertise(kP1, -42);   // a repeat advert: the RSSI moves
    VERIFY(until([&] { return heard.size() >= 2; }));
    COMPARE(heard.back().rssi, -42);
    VERIFY(s->running());
    s->stop();
    s->stop();
    VERIFY(!s->running());
    VERIFY(until([&] { return env.w.count("stop") == 1; }));
    env.w.advertise(kP1, -10);
    dil::test::wait(50);
    COMPARE((int)heard.size(), 2);            // nothing after stop()
    COMPARE(stopped, std::string("unset"));   // stop() is silent
}

DIL_TEST(BtApple, scans_share_one_central_scan_and_filter_their_own)
{
    Env env;
    std::vector<std::string> a_heard, b_heard;
    bt::ScanOptions oa;
    oa.services = { "180d" };
    auto a = bt::Scan::start(oa, [&](const bt::Advert& x) { a_heard.push_back(x.name); }, nullptr);
    auto b = bt::Scan::start({}, [&](const bt::Advert& x) { b_heard.push_back(x.name); }, nullptr);
    VERIFY(until([&] { return env.w.count("scan:") == 2; }));
    COMPARE(env.w.log_now().back(), std::string("scan:"));   // one scan has no filter: CoreBluetooth gets none
    env.w.advertise(kP1);
    env.w.advertise(kP2);
    VERIFY(until([&] { return b_heard.size() == 2 && a_heard.size() == 1; }));
    COMPARE(a_heard[0], std::string("Watch"));
    b->stop();
    VERIFY(until([&] { return env.w.count("scan:") == 3; }));
    COMPARE(env.w.log_now().back(), std::string("scan:180d"));
    a->stop();
    VERIFY(until([&] { return env.w.count("stop") == 1; }));
}

DIL_TEST(BtApple, a_scan_ends_after_its_duration_and_waits_for_the_adapter)
{
    Env env(apple::CentralState::Unknown);
    std::string stopped = "unset";
    int heard = 0;
    bt::ScanOptions o;
    o.duration_ms = 400;
    auto s = bt::Scan::start(o, [&](const bt::Advert&) { ++heard; }, [&](const std::string& w) { stopped = w; });
    dil::test::wait(50);
    COMPARE(env.w.count("scan:"), 0);   // not before PoweredOn
    env.w.set_state(apple::CentralState::PoweredOn);
    VERIFY(until([&] { return env.w.count("scan:") == 1; }));
    env.w.advertise(kP2);
    VERIFY(until([&] { return stopped != "unset"; }));
    COMPARE(stopped, std::string(""));
    COMPARE(heard, 1);
    VERIFY(until([&] { return env.w.count("stop") == 1; }));
}

//-----------------------------------------------------------------------------
// GATT
//-----------------------------------------------------------------------------

DIL_TEST(BtApple, a_gatt_link_from_connect_to_notify)
{
    Env env;
    env.w.on_q([&] { env.w.peers[kP1].known = true; });
    LinkProbe probe;
    // Lower case: the identifier is compared in either case.
    std::string lower_id = kP1;
    for (char& c : lower_id)
        c = (char)tolower(c);
    auto g = bt::Gatt::connect(lower_id, {}, probe.events());
    COMPARE((int)g->state(), (int)bt::State::Connecting);
    COMPARE(g->address(), lower_id);

    // Operations asked before on_ready wait for it, and run in order.
    std::vector<std::string> order;
    g->read("ffe0", "ffe1", [&](const bt::Result& r) { order.push_back("read:" + (r.ok ? r.value : r.error)); });
    g->write("ffe0", "ffe1", "abc", bt::WriteType::Default,
             [&](const bt::Result& r) { order.push_back(r.ok ? "w1" : "w1!" + r.error); });
    g->write("ffe0", "ffe1", "xyz", bt::WriteType::NoResponse,
             [&](const bt::Result& r) { order.push_back(r.ok ? "w2" : "w2!" + r.error); });
    VERIFY(until([&] { return probe.ready; }));
    COMPARE((int)g->state(), (int)bt::State::Connected);
    VERIFY(until([&] { return order.size() == 3; }));
    COMPARE(order[0], std::string("read:hello"));
    COMPARE(order[1], std::string("w1"));
    COMPARE(order[2], std::string("w2"));
    COMPARE(env.w.count("write-req:abc"), 1);   // Default with a write-capable characteristic: with response
    COMPARE(env.w.count("write-cmd:xyz"), 1);
    COMPARE(env.w.count("scan:"), 0);           // retrieve() knew it: no scan
    VERIFY(probe.notes.empty());               // a read's value is not a notification

    // The services, UUIDs in full, properties from CoreBluetooth's.
    VERIFY(g->services().size() == 1);
    COMPARE(g->services()[0].uuid, bt::uuid("ffe0"));
    const bt::Characteristic* c = g->find("ffe0", "0xFFE1");
    VERIFY(c != nullptr);
    VERIFY(c->has(bt::kRead) && c->has(bt::kWrite) && c->has(bt::kWriteNoResponse) && c->has(bt::kNotify));
    VERIFY(!c->has(bt::kIndicate));
    const bt::Characteristic* c2 = g->find("ffe0", "ffe2");
    VERIFY(c2 && c2->properties == bt::kRead);
    VERIFY(g->find("ffe0", "ffe9") == nullptr);
    COMPARE(g->mtu(), 185);   // maximumWriteValueLength(WithoutResponse) + 3

    // An error from the device, a characteristic it does not have, a second characteristic.
    bt::Result wr, nr, r2;
    bool wdone = false, ndone = false, d2 = false;
    g->write("ffe0", "ffe1", "FAIL", bt::WriteType::WithResponse, [&](const bt::Result& r) { wr = r; wdone = true; });
    g->read("ffe0", "ffe9", [&](const bt::Result& r) { nr = r; ndone = true; });
    g->read("ffe0", "ffe2", [&](const bt::Result& r) { r2 = r; d2 = true; });
    VERIFY(until([&] { return wdone && ndone && d2; }));
    VERIFY(!wr.ok);
    COMPARE(wr.error, std::string("GATT status 3 (Writing is not permitted.)"));
    COMPARE(nr.error, std::string("no such characteristic"));
    COMPARE(r2.value, std::string("second"));
    // Too long for one write without response: refused, not cut short.
    bt::Result lr;
    bool ld = false;
    g->write("ffe0", "ffe1", std::string(200, 'x'), bt::WriteType::NoResponse, [&](const bt::Result& r) { lr = r; ld = true; });
    VERIFY(until([&] { return ld; }));
    VERIFY(!lr.ok && lr.error.find("at most 182") != std::string::npos);

    // MTU and RSSI.
    bt::Result mr, rr;
    bool md = false, rd = false;
    g->request_mtu(247, [&](const bt::Result& r) { mr = r; md = true; });
    g->read_rssi([&](const bt::Result& r) { rr = r; rd = true; });
    VERIFY(until([&] { return md && rd; }));
    VERIFY(mr.ok);
    COMPARE(mr.number, 185);   // what the system negotiated, not what was asked
    VERIFY(rr.ok);
    COMPARE(rr.number, -60);

    // Notifications; a read-only characteristic cannot.
    bt::Result sr, bad;
    bool sd = false, bd = false;
    g->subscribe("ffe0", "ffe1", true, [&](const bt::Result& r) { sr = r; sd = true; });
    g->subscribe("ffe0", "ffe2", true, [&](const bt::Result& r) { bad = r; bd = true; });
    VERIFY(until([&] { return sd && bd; }));
    VERIFY(sr.ok);
    VERIFY(!bad.ok);
    env.w.notify(kP1, 11, "n1");
    env.w.notify(kP1, 11, "n2");
    VERIFY(until([&] { return probe.notes.size() == 2; }));
    COMPARE(probe.notes[0], std::string("ffe0/ffe1/n1"));
    COMPARE(probe.notes[1], std::string("ffe0/ffe1/n2"));
    bool ud = false;
    g->subscribe("ffe0", "ffe1", false, [&](const bt::Result&) { ud = true; });
    VERIFY(until([&] { return ud; }));
    env.w.notify(kP1, 11, "n3");
    dil::test::wait(50);
    COMPARE((int)probe.notes.size(), 2);

    // close(): the cancel goes out, and nothing is called after it.
    bool after_close = false;
    g->read("ffe0", "ffe1", [&](const bt::Result&) { after_close = true; });
    g->close();
    g->close();
    COMPARE((int)g->state(), (int)bt::State::Closed);
    VERIFY(until([&] { return env.w.count("disconnected:") == 1; }));
    dil::test::wait(50);
    VERIFY(!after_close);
    COMPARE(probe.closed, std::string("unset"));
}

DIL_TEST(BtApple, a_write_without_response_waits_for_room)
{
    Env env;
    env.w.on_q([&] { env.w.peers[kP1].known = true; });
    LinkProbe probe;
    auto g = bt::Gatt::connect(kP1, {}, probe.events());
    VERIFY(until([&] { return probe.ready; }));
    env.w.on_q([&] { env.w.peers[kP1].can_send = false; });   // CoreBluetooth's queue is full
    std::vector<std::string> done;
    g->write("ffe0", "ffe1", "a", bt::WriteType::NoResponse, [&](const bt::Result& r) { done.push_back(r.ok ? "a" : r.error); });
    g->write("ffe0", "ffe1", "b", bt::WriteType::NoResponse, [&](const bt::Result& r) { done.push_back(r.ok ? "b" : r.error); });
    dil::test::wait(80);
    VERIFY(done.empty());
    COMPARE(env.w.count("dropped:"), 0);   // nothing was handed over without room
    env.w.on_q([&] {
        env.w.peers[kP1].can_send = true;
        env.w.current->sink->on_ready_to_write(kP1);   // peripheralIsReadyToSendWriteWithoutResponse:
    });
    VERIFY(until([&] { return done.size() == 2; }));
    COMPARE(done[0], std::string("a"));
    COMPARE(done[1], std::string("b"));
    COMPARE(env.w.count("write-cmd:"), 2);
}

DIL_TEST(BtApple, a_device_that_drops_closes_the_link_and_fails_what_waits)
{
    Env env;
    env.w.on_q([&] { env.w.peers[kP1].known = true; });
    LinkProbe probe;
    auto g = bt::Gatt::connect(kP1, {}, probe.events());
    VERIFY(until([&] { return probe.ready; }));
    env.w.read_silent = true;
    std::vector<std::string> res;
    g->read("ffe0", "ffe1", [&](const bt::Result& r) { res.push_back(r.ok ? "ok" : r.error); });
    g->read("ffe0", "ffe1", [&](const bt::Result& r) { res.push_back(r.ok ? "ok" : r.error); });
    dil::test::wait(30);
    env.w.drop(kP1);
    VERIFY(until([&] { return probe.closed != "unset"; }));
    COMPARE(probe.closed, std::string("disconnected"));
    COMPARE((int)g->state(), (int)bt::State::Closed);
    // Each operation was answered once, "disconnected", before on_closed.
    COMPARE((int)res.size(), 2);
    COMPARE(res[0], std::string("disconnected"));
    COMPARE(res[1], std::string("disconnected"));
    // One after the drop: the link is over, so it fails at once, once, "disconnected" (the app waiting on it
    // from its own on_closed is not left waiting)...
    std::string late = "unset";
    g->read("ffe0", "ffe1", [&](const bt::Result& r) { late = r.ok ? "ok" : r.error; });
    VERIFY(until([&] { return late != "unset"; }));
    COMPARE(late, std::string("disconnected"));
    // ...and after the app's own close() nothing comes at all.
    g->close();
    bool after_close = false;
    g->read("ffe0", "ffe1", [&](const bt::Result&) { after_close = true; });
    dil::test::wait(50);
    VERIFY(!after_close);
}

DIL_TEST(BtApple, the_adapter_going_off_ends_links_and_scans)
{
    Env env;
    env.w.on_q([&] { env.w.peers[kP1].known = true; });
    LinkProbe probe;
    auto g = bt::Gatt::connect(kP1, {}, probe.events());
    VERIFY(until([&] { return probe.ready; }));
    std::string scan_end = "unset";
    auto s = bt::Scan::start({}, [](const bt::Advert&) {}, [&](const std::string& w) { scan_end = w; });
    VERIFY(until([&] { return env.w.count("scan:") == 1; }));
    env.w.set_state(apple::CentralState::PoweredOff);
    VERIFY(until([&] { return scan_end != "unset" && probe.closed != "unset"; }));
    COMPARE(scan_end, std::string("bluetooth is off"));
    COMPARE(probe.closed, std::string("bluetooth is off"));
}

DIL_TEST(BtApple, an_operation_that_gets_no_answer_times_out)
{
    Env env;
    env.w.on_q([&] { env.w.peers[kP1].known = true; });
    bt::GattOptions opt;
    opt.op_timeout_ms = 100;
    LinkProbe probe;
    auto g = bt::Gatt::connect(kP1, opt, probe.events());
    VERIFY(until([&] { return probe.ready; }));
    env.w.read_silent = true;
    bt::Result r;
    bool done = false;
    g->read("ffe0", "ffe1", [&](const bt::Result& x) { r = x; done = true; });
    VERIFY(until([&] { return done; }));
    COMPARE(r.error, std::string("timed out"));
    // The next operation goes.
    env.w.read_silent = false;
    bt::Result r2;
    bool d2 = false;
    g->read("ffe0", "ffe2", [&](const bt::Result& x) { r2 = x; d2 = true; });
    VERIFY(until([&] { return d2; }));
    COMPARE(r2.value, std::string("second"));
}

DIL_TEST(BtApple, a_failed_connect_is_retried)
{
    Env env;
    env.w.on_q([&] { env.w.peers[kP1].known = true; });
    env.w.connect_failures = 2;
    LinkProbe probe;
    bt::GattOptions opt;
    opt.retries = 2;
    auto g = bt::Gatt::connect(kP1, opt, probe.events());
    VERIFY(until([&] { return probe.ready; }));
    COMPARE(env.w.count("connect:"), 3);

    g->close();
    env.w.connect_failures = 5;
    LinkProbe p2;
    opt.retries = 1;
    auto g2 = bt::Gatt::connect(kP1, opt, p2.events());
    VERIFY(until([&] { return p2.closed != "unset"; }));
    COMPARE(p2.closed, std::string("Failed to connect to the peripheral."));
}

//-----------------------------------------------------------------------------
// Q16: per-host identifiers
//-----------------------------------------------------------------------------

DIL_TEST(BtApple, a_mac_address_matches_nothing)
{
    Env env;
    LinkProbe probe;
    auto g = bt::Gatt::connect("AA:BB:CC:DD:EE:FF", {}, probe.events());
    VERIFY(until([&] { return probe.closed != "unset"; }));
    VERIFY(probe.closed.find("unknown device AA:BB:CC:DD:EE:FF") == 0);
    VERIFY(probe.closed.find("per-host identifier") != std::string::npos);
    COMPARE(env.w.count("connect:"), 0);
}

DIL_TEST(BtApple, an_identifier_this_host_does_not_know_is_found_by_scanning)
{
    Env env;   // P1 is neither retrievable nor seen yet
    LinkProbe probe;
    auto g = bt::Gatt::connect(kP1, {}, probe.events());
    VERIFY(until([&] { return env.w.count("scan:") == 1; }));
    COMPARE(env.w.count("connect:"), 0);
    env.w.advertise(kP2);   // someone else
    dil::test::wait(30);
    COMPARE(env.w.count("connect:"), 0);
    env.w.advertise(kP1);
    VERIFY(until([&] { return probe.ready; }));
    COMPARE(env.w.count("connect:"), 1);
    VERIFY(until([&] { return env.w.count("stop") == 1; }));   // the hunt's scan ends with it

    // One that never shows up gives up at the connect timeout, with why.
    LinkProbe p2;
    bt::GattOptions opt;
    opt.connect_timeout_ms = 150;
    auto g2 = bt::Gatt::connect("6F1A2B3C-0000-4000-8000-0000000000FF", opt, p2.events());
    VERIFY(until([&] { return p2.closed != "unset"; }));
    VERIFY(p2.closed.find("unknown device") == 0);
}

DIL_TEST(BtApple, a_reconnect_right_after_close_waits_for_the_cancel)
{
    Env env;
    env.w.on_q([&] { env.w.peers[kP1].known = true; });
    LinkProbe p1;
    auto g1 = bt::Gatt::connect(kP1, {}, p1.events());
    VERIFY(until([&] { return p1.ready; }));
    g1->close();
    LinkProbe p2;
    auto g2 = bt::Gatt::connect(kP1, {}, p2.events());
    VERIFY(until([&] { return p2.ready; }));
    auto log = env.w.log_now();
    std::vector<std::string> seq;
    for (auto& s : log)
        if (s.find(kP1) != std::string::npos)
            seq.push_back(s.substr(0, s.find(':')));
    VERIFY(seq.size() == 4);
    COMPARE(seq[0], std::string("connect"));
    COMPARE(seq[1], std::string("cancel"));
    COMPARE(seq[2], std::string("disconnected"));   // the cancel's answer arrived first...
    COMPARE(seq[3], std::string("connect"));        // ...then the new connect went out
    COMPARE(p1.closed, std::string("unset"));
}

DIL_TEST(BtApple, a_cancel_answered_after_its_wait_does_not_end_the_next_link)
{
    // The cancel's didDisconnect comes after the 1.5 s the new link waits for
    // it: the new link connects meanwhile, and the late answer is the old
    // link's -- it ended the new one (dilc review 2026-11-04h).
    Env env;
    env.w.on_q([&] { env.w.peers[kP1].known = true; });
    env.w.cancel_delay_ms = 2200;
    LinkProbe p1;
    auto g1 = bt::Gatt::connect(kP1, {}, p1.events());
    VERIFY(until([&] { return p1.ready; }));
    g1->close();
    LinkProbe p2;
    auto g2 = bt::Gatt::connect(kP1, {}, p2.events());
    VERIFY(until([&] { return p2.ready; }, 4000));
    VERIFY(until([&] { return env.w.count("disconnected:") == 1; }, 4000));   // the late answer
    dil::test::wait(50);
    COMPARE(p2.closed, std::string("unset"));
    COMPARE((int)g2->state(), (int)bt::State::Connected);
    // A real drop of the new link still ends it.
    env.w.on_q([&] { env.w.peers[kP1].connected = true; });   // the fake's cancel cleared it
    env.w.drop(kP1);
    VERIFY(until([&] { return p2.closed != "unset"; }));
    COMPARE(p2.closed, std::string("disconnected"));
}

//-----------------------------------------------------------------------------
// dil::bt::Link on top, unchanged
//-----------------------------------------------------------------------------

DIL_TEST(BtApple, link_finds_by_scan_and_reconnects_by_remembered_identifier)
{
    Env env;
    bt::LinkConfig cfg;
    cfg.name_prefix      = "dilsensor";
    cfg.scan_duration_ms = 3000;
    cfg.retry_delay_ms   = 50;
    bt::LinkEvents ev;
    int readies = 0;
    std::vector<std::string> notes, drops;
    ev.on_ready = [&](std::shared_ptr<bt::Gatt> g) {
        if (!g->find("ffe0", "ffe1"))
            return false;
        g->subscribe("ffe0", "ffe1", true, [](const bt::Result&) {});
        ++readies;
        return true;
    };
    ev.on_notify = [&](const std::string&, const std::string&, const std::string& v) { notes.push_back(v); };
    ev.on_disconnected = [&](const std::string& why) { drops.push_back(why); };
    auto link = bt::Link::create(cfg, ev);
    link->start();
    VERIFY(until([&] { return env.w.count("scan:") == 1; }));
    VERIFY(link->scanning());
    env.w.advertise(kP2);   // wrong name
    env.w.advertise(kP1);
    VERIFY(until([&] { return link->connected(); }));
    COMPARE(readies, 1);
    COMPARE(link->device_address(), std::string(kP1));
    COMPARE(link->device_name(), std::string("DILSENSOR-1"));
    VERIFY(until([&] {
        bool on = false;
        env.w.on_q([&] { on = env.w.peers[kP1].svcs[0].chrs[0].notifying; });
        return on;
    }));
    env.w.notify(kP1, 11, "t=200");
    VERIFY(until([&] { return notes.size() == 1; }));
    COMPARE(notes[0], std::string("t=200"));

    // The app saves the identifier; the device drops; Link finds it again by that identifier, no scan needed.
    link->set_remembered(link->device_address());
    const int scans_before = env.w.count("scan:");
    env.w.drop(kP1);
    VERIFY(until([&] { return !drops.empty(); }));
    COMPARE(drops[0], std::string("disconnected"));
    VERIFY(until([&] { return link->connected(); }));
    COMPARE(readies, 2);
    COMPARE(env.w.count("scan:"), scans_before);
    COMPARE(env.w.count("connect:"), 2);
    env.w.notify(kP1, 11, "t=210");
    VERIFY(until([&] { return notes.size() == 2; }));

    link->stop();
    VERIFY(!link->connected());
    VERIFY(until([&] { return env.w.count("cancel:") == 1; }));
    link.reset();
}

DIL_TEST(BtApple, link_selector_lists_devices_and_connects_the_chosen_one)
{
    Env env;
    bt::LinkConfig cfg;
    cfg.retry_delay_ms = 50;
    bt::LinkEvents ev;
    ev.on_ready = [](std::shared_ptr<bt::Gatt>) { return true; };
    auto link = bt::Link::create(cfg, ev);
    link->open_selector();
    link->start();
    VERIFY(until([&] { return env.w.count("scan:") == 1; }));
    env.w.advertise(kP1);
    env.w.advertise(kP2);
    env.w.advertise(kP1);
    VERIFY(until([&] { return link->discovered().size() == 2; }));
    COMPARE(link->discovered()[1].address, std::string(kP2));
    link->connect_now(kP2);   // a device a scan returned is retrievable from then on
    VERIFY(until([&] { return link->connected(); }));
    COMPARE(link->device_name(), std::string("Watch"));
    link->stop();
}
