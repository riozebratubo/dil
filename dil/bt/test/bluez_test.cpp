// dil::bt's BlueZ backend against a mock org.bluez on a private dbus-daemon: power, scanning, a GATT link
// from connect to notify, errors, a device that drops, and a bus that disappears.

#include "dil/bt/dil_bt.h"
#include "dil/bt/dil_bt_bluez.h"
#include "dil/support/dil_dbus.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_loop.h"

#include <poll.h>
#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace dil::dbus;
namespace bt = dil::bt;

namespace {

const char* kAdapter = "/org/bluez/hci0";
const char* kDev     = "/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF";
const char* kSvc     = "/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF/service0010";
const char* kChr     = "/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF/service0010/char0011";
const char* kChr2    = "/org/bluez/hci0/dev_AA_BB_CC_DD_EE_FF/service0010/char0013";
const char* kAddr    = "AA:BB:CC:DD:EE:FF";

struct Daemon
{
    std::string address;
    pid_t       pid = 0;
    bool        ok = false;
    Daemon()
    {
        FILE* p = popen("dbus-daemon --session --fork --print-address=1 --print-pid=1 2>/dev/null", "r");
        if (!p)
            return;
        char line[1024];
        if (fgets(line, sizeof line, p)) {
            address = line;
            while (!address.empty() && (address.back() == '\n' || address.back() == '\r'))
                address.pop_back();
        }
        if (fgets(line, sizeof line, p))
            pid = pid_t(atoi(line));
        pclose(p);
        ok = !address.empty() && pid > 0;
    }
    void kill_now()
    {
        if (pid > 0)
            kill(pid, SIGTERM);
        pid = 0;
    }
    ~Daemon() { kill_now(); }
};

typedef std::map<std::string, Value> PropMap;

// A mock org.bluez: one adapter, one device with one service and two characteristics.
struct Mock
{
    Connection conn;
    std::thread th;
    std::atomic<bool> stop{ false };
    std::mutex m;
    std::deque<std::function<void()>> cmds;                    // run on the mock thread
    struct Timer { std::chrono::steady_clock::time_point due; std::function<void()> fn; };
    std::vector<Timer> timers;

    // State, mock thread only (slow_ms and allow_* are set by the test before the call that reads them).
    std::map<std::string, std::map<std::string, PropMap>> objs;
    bool notifying = false;
    std::string value = "hello";
    bool device_present = false;
    std::atomic<int> slow_ms{ 0 };   // ReadValue sleeps this long
    std::atomic<int> managed_ms{ 0 };   // GetManagedObjects sleeps this long (a bluez that is slow to answer)
    std::atomic<int> connect_failures{ 0 };   // Connect fails this many times first

    // Observations, any thread.
    std::vector<std::string> writes;   // "request:abc", under m
    std::atomic<int> start_discovery{ 0 }, stop_discovery{ 0 }, connects{ 0 }, disconnects{ 0 }, power_sets{ 0 }, connect_device{ 0 };
    std::atomic<bool> discovery_filter_le{ false };

    static Value dict(const PropMap& p)
    {
        Value d = Value::Dict();
        for (auto& kv : p)
            d.dict_set(kv.first, kv.second);
        return d;
    }
    Value ifaces(const std::string& path)
    {
        Value a = Value::Array("{sa{sv}}");
        for (auto& kv : objs[path])
            a.items.push_back(Value::DictEntry(Value::String(kv.first), dict(kv.second)));
        return a;
    }
    Value managed()
    {
        Value a = Value::Array("{oa{sa{sv}}}");
        for (auto& kv : objs)
            a.items.push_back(Value::DictEntry(Value::Path(kv.first), ifaces(kv.first)));
        return a;
    }
    void changed(const std::string& path, const std::string& iface, const PropMap& p)
    {
        for (auto& kv : p)
            objs[path][iface][kv.first] = kv.second;
        conn.send_signal(path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                         { Value::String(iface), dict(p), Value::Array("s") });
    }
    void added(const std::string& path)
    {
        conn.send_signal("/", "org.freedesktop.DBus.ObjectManager", "InterfacesAdded", { Value::Path(path), ifaces(path) });
    }
    void later(int ms, std::function<void()> fn)
    {
        timers.push_back({ std::chrono::steady_clock::now() + std::chrono::milliseconds(ms), std::move(fn) });
    }
    void post(std::function<void()> fn)
    {
        std::lock_guard<std::mutex> l(m);
        cmds.push_back(std::move(fn));
    }

    static Value mfg()
    {
        Value a = Value::Array("{qv}");
        a.items.push_back(Value::DictEntry(Value::Uint16(0x4c4b), Value::Variant(Value::Bytes(std::string("\x01\x02\x03", 3)))));
        return a;
    }

    void build(bool with_paired_device)
    {
        PropMap ad;
        ad["Powered"] = Value::Bool(true);
        objs[kAdapter]["org.bluez.Adapter1"] = ad;
        if (with_paired_device) {
            PropMap d;
            d["Address"] = Value::String("11:22:33:44:55:66");
            d["Name"] = Value::String("Headset");
            d["Paired"] = Value::Bool(true);
            d["Class"] = Value::Uint32(0x240404);
            objs["/org/bluez/hci0/dev_11_22_33_44_55_66"]["org.bluez.Device1"] = d;
        }
    }
    // The device as discovery hears it.
    void advertise(const std::string& name = "DILSENSOR", int rssi = -60)
    {
        post([=] {
            PropMap d;
            d["Address"] = Value::String(kAddr);
            d["AddressType"] = Value::String("public");
            d["Name"] = Value::String(name);
            d["RSSI"] = Value::Int16((int16_t)rssi);
            d["Connected"] = Value::Bool(false);
            d["ServicesResolved"] = Value::Bool(false);
            d["Paired"] = Value::Bool(false);
            d["UUIDs"] = Value::StringArray({ "0000ffe0-0000-1000-8000-00805f9b34fb" });
            d["ManufacturerData"] = mfg();
            if (!device_present) {
                device_present = true;
                objs[kDev]["org.bluez.Device1"] = d;
                added(kDev);
            } else
                changed(kDev, "org.bluez.Device1", { { "RSSI", Value::Int16((int16_t)rssi) } });
        });
    }
    void notify(const std::string& v)
    {
        post([=] {
            if (notifying)
                changed(kChr, "org.bluez.GattCharacteristic1", { { "Value", Value::Bytes(v) } });
        });
    }
    void drop_link()
    {
        post([=] {
            changed(kDev, "org.bluez.Device1", { { "ServicesResolved", Value::Bool(false) }, { "Connected", Value::Bool(false) } });
        });
    }
    void set_powered_remote(bool on)
    {
        post([=] { changed(kAdapter, "org.bluez.Adapter1", { { "Powered", Value::Bool(on) } }); });
    }
    std::vector<std::string> write_log()
    {
        std::lock_guard<std::mutex> l(m);
        return writes;
    }

    void make_gatt()
    {
        PropMap s;
        s["UUID"] = Value::String("0000ffe0-0000-1000-8000-00805f9b34fb");
        s["Device"] = Value::Path(kDev);
        s["Primary"] = Value::Bool(true);
        objs[kSvc]["org.bluez.GattService1"] = s;
        PropMap c;
        c["UUID"] = Value::String("0000ffe1-0000-1000-8000-00805f9b34fb");
        c["Service"] = Value::Path(kSvc);
        c["Flags"] = Value::StringArray({ "read", "write", "write-without-response", "notify" });
        c["MTU"] = Value::Uint16(185);
        objs[kChr]["org.bluez.GattCharacteristic1"] = c;
        PropMap c2;
        c2["UUID"] = Value::String("0000ffe2-0000-1000-8000-00805f9b34fb");
        c2["Service"] = Value::Path(kSvc);
        c2["Flags"] = Value::StringArray({ "read" });
        objs[kChr2]["org.bluez.GattCharacteristic1"] = c2;
        added(kSvc);
        added(kChr);
        added(kChr2);
    }

    bool handle(const Message& call, std::vector<Value>& out, std::string& en, std::string& et)
    {
        const std::string& i = call.interface;
        const std::string& mem = call.member;
        if (i == "org.freedesktop.DBus.ObjectManager" && mem == "GetManagedObjects") {
            if (managed_ms.load() > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(managed_ms.load()));
            out.push_back(managed());
            return true;
        }
        if (i == "org.freedesktop.DBus.Properties" && mem == "Set" && call.body.size() == 3) {
            if (call.path == kAdapter && call.body[1].s == "Powered") {
                ++power_sets;
                changed(kAdapter, "org.bluez.Adapter1", { { "Powered", call.body[2].unwrap() } });
                return true;
            }
        }
        if (i == "org.bluez.Adapter1") {
            if (mem == "SetDiscoveryFilter") {
                const Value* t = call.body.empty() ? nullptr : call.body[0].dict_find("Transport");
                discovery_filter_le = t && t->s == "le";
                return true;
            }
            if (mem == "StartDiscovery") { ++start_discovery; return true; }
            if (mem == "StopDiscovery") { ++stop_discovery; return true; }
            if (mem == "ConnectDevice") {
                ++connect_device;
                en = "org.bluez.Error.NotSupported";
                et = "no";
                return false;
            }
        }
        if (i == "org.bluez.Device1") {
            if (mem == "Connect") {
                ++connects;
                if (connect_failures.load() > 0) {
                    --connect_failures;
                    en = "org.bluez.Error.Failed";
                    et = "le-connection-abort-by-local";
                    return false;
                }
                changed(kDev, "org.bluez.Device1", { { "Connected", Value::Bool(true) } });
                if (!objs.count(kSvc))
                    make_gatt();
                later(30, [this] { changed(kDev, "org.bluez.Device1", { { "ServicesResolved", Value::Bool(true) } }); });
                return true;
            }
            if (mem == "Disconnect") {
                ++disconnects;
                changed(kDev, "org.bluez.Device1", { { "ServicesResolved", Value::Bool(false) }, { "Connected", Value::Bool(false) } });
                return true;
            }
        }
        if (i == "org.bluez.GattCharacteristic1" && call.path == kChr) {
            if (mem == "ReadValue") {
                if (slow_ms.load())
                    std::this_thread::sleep_for(std::chrono::milliseconds(slow_ms.load()));
                // BlueZ updates its cached Value and says so, before the reply.
                changed(kChr, "org.bluez.GattCharacteristic1", { { "Value", Value::Bytes(value) } });
                out.push_back(Value::Bytes(value));
                return true;
            }
            if (mem == "WriteValue" && call.body.size() == 2) {
                const Value* t = call.body[1].dict_find("type");
                const std::string v = call.body[0].s;
                {
                    std::lock_guard<std::mutex> l(m);
                    writes.push_back((t ? t->s : std::string("?")) + ":" + v);
                }
                if (v == "FAIL") {
                    en = "org.bluez.Error.NotPermitted";
                    et = "Write not permitted";
                    return false;
                }
                value = v;
                return true;
            }
            if (mem == "StartNotify") { notifying = true; return true; }
            if (mem == "StopNotify") { notifying = false; return true; }
        }
        if (i == "org.bluez.GattCharacteristic1" && mem == "ReadValue") {
            out.push_back(Value::Bytes("second"));
            return true;
        }
        en = "org.freedesktop.DBus.Error.UnknownMethod";
        et = mem;
        return false;
    }

    bool start(const std::string& address, bool paired_device = false)
    {
        std::string err;
        if (!conn.connect_address(address, err))
            return false;
        if (conn.request_name("org.bluez") != kNamePrimaryOwner)
            return false;
        build(paired_device);
        auto h = [this](const Message& c, std::vector<Value>& o, std::string& e, std::string& t) { return handle(c, o, e, t); };
        conn.export_object("/", h);
        conn.export_object(kAdapter, h);
        conn.export_object(kDev, h);
        conn.export_object(kSvc, h);
        conn.export_object(kChr, h);
        conn.export_object(kChr2, h);
        th = std::thread([this] {
            while (!stop) {
                std::deque<std::function<void()>> c;
                {
                    std::lock_guard<std::mutex> l(m);
                    c.swap(cmds);
                }
                for (auto& f : c)
                    f();
                const auto now = std::chrono::steady_clock::now();
                std::vector<Timer> due;
                for (size_t k = 0; k < timers.size();) {
                    if (timers[k].due <= now) {
                        due.push_back(timers[k]);
                        timers.erase(timers.begin() + (long)k);
                    } else
                        ++k;
                }
                for (auto& t : due)
                    t.fn();
                pollfd p = { conn.fd(), POLLIN, 0 };
                ::poll(&p, 1, 5);
                if (!conn.dispatch())
                    break;
            }
        });
        return true;
    }
    ~Mock()
    {
        stop = true;
        if (th.joinable())
            th.join();
    }
};

struct Env
{
    Daemon daemon;
    Env()
    {
        bt::bluez::reset();
        if (daemon.ok)
            bt::bluez::set_bus_address(daemon.address.c_str());
    }
    ~Env()
    {
        bt::bluez::reset();
        bt::bluez::set_bus_address(nullptr);
    }
};

bool until(const std::function<bool()>& f, int ms = 4000) { return dil::test::wait_until(f, ms); }

} // namespace

DIL_TEST(BtBluez, power_and_paired_follow_the_adapter)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address, true));
    // power() does not wait for BlueZ's first picture: it says so when it has come.
    VERIFY(until([] { return bt::power() == bt::Power::On; }));
    auto p = bt::paired();
    VERIFY(p.size() == 1);
    COMPARE(p[0].name, std::string("Headset"));
    COMPARE(p[0].address, std::string("11:22:33:44:55:66"));
    COMPARE((int)p[0].kind, (int)bt::Kind::Classic);

    std::vector<bt::Power> seen;
    bt::on_power_changed([&](bt::Power x) { seen.push_back(x); });
    mock.set_powered_remote(false);
    VERIFY(until([&] { return !seen.empty(); }));
    COMPARE((int)seen.back(), (int)bt::Power::Off);
    VERIFY(bt::request_power_on());
    VERIFY(until([&] { return seen.size() >= 2; }));
    COMPARE((int)seen.back(), (int)bt::Power::On);
    COMPARE(mock.power_sets.load(), 1);
    bt::on_power_changed(nullptr);
}

// A machine with no adapter has bluetooth.service enabled but never started: D-Bus holds the call to org.bluez
// for as long as it tries to. power() used to wait up to two seconds for it, on the frame thread, every time.
DIL_TEST(BtBluez, power_does_not_wait_for_a_slow_bluez)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    mock.managed_ms = 1500;
    VERIFY(mock.start(env.daemon.address, true));
    std::vector<bt::Power> seen;
    bt::on_power_changed([&](bt::Power x) { seen.push_back(x); });

    const auto t0 = std::chrono::steady_clock::now();
    const bt::Power first = bt::power();
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    VERIFY2(took < 500, "power() returned at once, not after bluez answered");
    COMPARE((int)first, (int)bt::Power::Unsupported);
    VERIFY(bt::paired().empty());

    // What is asked meanwhile waits for the picture, then goes through.
    std::vector<std::string> heard;
    auto s = bt::Scan::start({}, [&](const bt::Advert& a) { heard.push_back(a.address); }, [](const std::string&) {});
    VERIFY(until([&] { return !seen.empty(); }, 6000));
    COMPARE((int)seen.back(), (int)bt::Power::On);
    COMPARE((int)bt::power(), (int)bt::Power::On);
    VERIFY(s->running());
    s->stop();
    bt::on_power_changed(nullptr);
}

DIL_TEST(BtBluez, no_bluez_on_the_bus_is_unsupported)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    COMPARE((int)bt::power(), (int)bt::Power::Unsupported);
    // Until the bus has said there is no bluez, the request waits for it; after, it is refused.
    VERIFY(until([] { return !bt::request_power_on(); }));
    std::string why = "unset";
    auto s = bt::Scan::start({}, [](const bt::Advert&) {}, [&](const std::string& w) { why = w; });
    VERIFY(until([&] { return why != "unset"; }));
    COMPARE(why, std::string("no bluetooth adapter"));
    VERIFY(!s->running());
}

DIL_TEST(BtBluez, a_scan_hears_adverts_and_stops)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address));
    std::vector<bt::Advert> heard;
    std::string stopped = "unset";
    bt::ScanOptions o;
    o.services    = { "ffe0" };
    o.every_advert = true;   // by default a repeat that says nothing new is dropped (a_scan_drops_repeats_that_say_nothing_new)
    auto s = bt::Scan::start(o, [&](const bt::Advert& a) { heard.push_back(a); }, [&](const std::string& w) { stopped = w; });
    VERIFY(until([&] { return mock.start_discovery.load() == 1; }));
    VERIFY(mock.discovery_filter_le.load());
    mock.advertise("DILSENSOR", -60);
    VERIFY(until([&] { return !heard.empty(); }));
    COMPARE(heard[0].address, std::string(kAddr));
    COMPARE(heard[0].name, std::string("DILSENSOR"));
    COMPARE(heard[0].rssi, -60);
    COMPARE(heard[0].manufacturer_id, 0x4c4b);
    COMPARE(heard[0].manufacturer_data, std::string("\x01\x02\x03", 3));
    VERIFY(heard[0].services.size() == 1 && heard[0].services[0] == bt::uuid("ffe0"));
    mock.advertise("DILSENSOR", -42);   // a repeat advert: the RSSI moves
    VERIFY(until([&] { return heard.size() >= 2; }));
    COMPARE(heard.back().rssi, -42);
    VERIFY(s->running());
    s->stop();
    s->stop();
    VERIFY(!s->running());
    VERIFY(until([&] { return mock.stop_discovery.load() == 1; }));
    mock.advertise("DILSENSOR", -10);
    dil::test::wait(100);
    COMPARE((int)heard.size(), 2);            // nothing after stop()
    COMPARE(stopped, std::string("unset"));   // stop() is silent
}

DIL_TEST(BtBluez, a_scan_drops_repeats_that_say_nothing_new)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address));
    std::vector<bt::Advert> heard;
    bt::ScanOptions o;
    o.services = { "ffe0" };
    auto s = bt::Scan::start(o, [&](const bt::Advert& a) { heard.push_back(a); }, [](const std::string&) {});
    VERIFY(until([&] { return mock.start_discovery.load() == 1; }));
    mock.advertise("DILSENSOR", -60);
    VERIFY(until([&] { return !heard.empty(); }));
    mock.advertise("DILSENSOR", -42);   // only the RSSI moved: no frame for it
    dil::test::wait(200);
    COMPARE((int)heard.size(), 1);
    s->stop();
}

DIL_TEST(BtBluez, a_scan_filters_by_service_and_ends_after_its_duration)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address));
    int heard = 0;
    std::string stopped = "unset";
    bt::ScanOptions o;
    o.services = { "180d" };   // the mock device advertises ffe0 only
    o.duration_ms = 300;
    auto s = bt::Scan::start(o, [&](const bt::Advert&) { ++heard; }, [&](const std::string& w) { stopped = w; });
    VERIFY(until([&] { return mock.start_discovery.load() == 1; }));
    mock.advertise();
    VERIFY(until([&] { return stopped != "unset"; }));
    COMPARE(stopped, std::string(""));
    COMPARE(heard, 0);
    VERIFY(until([&] { return mock.stop_discovery.load() == 1; }));
}

DIL_TEST(BtBluez, a_scan_with_the_adapter_off_says_so)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address));
    mock.set_powered_remote(false);
    VERIFY(until([&] { return bt::power() == bt::Power::Off; }));
    std::string why = "unset";
    auto s = bt::Scan::start({}, [](const bt::Advert&) {}, [&](const std::string& w) { why = w; });
    VERIFY(until([&] { return why != "unset"; }));
    COMPARE(why, std::string("bluetooth is off"));
}

DIL_TEST(BtBluez, a_gatt_link_from_connect_to_notify)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address));
    mock.advertise();
    bt::GattEvents ev;
    bool ready = false;
    std::vector<std::string> notes;
    std::string closed = "unset";
    ev.on_ready = [&] { ready = true; };
    ev.on_notify = [&](const std::string& s, const std::string& c, const std::string& v) { notes.push_back(s + "/" + c + "/" + v); };
    ev.on_closed = [&](const std::string& w) { closed = w; };
    VERIFY(until([&] { return bt::power() == bt::Power::On; }));
    dil::test::wait(100);   // the advert reaches the worker's picture
    auto g = bt::Gatt::connect(kAddr, {}, ev);
    COMPARE((int)g->state(), (int)bt::State::Connecting);

    // Operations asked before on_ready wait for it, and run in order.
    std::vector<std::string> order;
    g->read("ffe0", "ffe1", [&](const bt::Result& r) { order.push_back("read:" + (r.ok ? r.value : r.error)); });
    g->write("ffe0", "ffe1", "abc", bt::WriteType::Default, [&](const bt::Result& r) { order.push_back(r.ok ? "w1" : "w1!" + r.error); });
    g->write("ffe0", "ffe1", "xyz", bt::WriteType::NoResponse, [&](const bt::Result& r) { order.push_back(r.ok ? "w2" : "w2!" + r.error); });
    VERIFY(until([&] { return ready; }));
    COMPARE((int)g->state(), (int)bt::State::Connected);
    VERIFY(until([&] { return order.size() == 3; }));
    COMPARE(order[0], std::string("read:hello"));
    COMPARE(order[1], std::string("w1"));
    COMPARE(order[2], std::string("w2"));
    auto log = mock.write_log();
    VERIFY(log.size() == 2);
    COMPARE(log[0], std::string("request:abc"));    // Default with a write-capable characteristic: with response
    COMPARE(log[1], std::string("command:xyz"));
    VERIFY(notes.empty());   // the read made BlueZ's cached Value move: that is not a notification

    // The services, UUIDs in full, properties from the Flags.
    VERIFY(g->services().size() == 1);
    COMPARE(g->services()[0].uuid, bt::uuid("ffe0"));
    const bt::Characteristic* c = g->find("ffe0", "0xFFE1");
    VERIFY(c != nullptr);
    VERIFY(c->has(bt::kRead) && c->has(bt::kWrite) && c->has(bt::kWriteNoResponse) && c->has(bt::kNotify));
    VERIFY(!c->has(bt::kIndicate));
    const bt::Characteristic* c2 = g->find("ffe0", "ffe2");
    VERIFY(c2 && c2->properties == bt::kRead);
    VERIFY(g->find("ffe0", "ffe9") == nullptr);
    COMPARE(g->mtu(), 185);

    // An explicit write type, and an error from the device.
    bt::Result wr;
    bool wdone = false;
    g->write("ffe0", "ffe1", "FAIL", bt::WriteType::WithResponse, [&](const bt::Result& r) { wr = r; wdone = true; });
    VERIFY(until([&] { return wdone; }));
    VERIFY(!wr.ok);
    VERIFY(wr.error.find("NotPermitted") != std::string::npos);
    // A characteristic the device does not have.
    bt::Result nr;
    bool ndone = false;
    g->read("ffe0", "ffe9", [&](const bt::Result& r) { nr = r; ndone = true; });
    VERIFY(until([&] { return ndone; }));
    COMPARE(nr.error, std::string("no such characteristic"));
    // A second characteristic, and the MTU and RSSI ops.
    bt::Result r2;
    bool d2 = false;
    g->read("ffe0", "ffe2", [&](const bt::Result& r) { r2 = r; d2 = true; });
    VERIFY(until([&] { return d2; }));
    COMPARE(r2.value, std::string("second"));
    bt::Result mr, rr;
    bool md = false, rd = false;
    g->request_mtu(247, [&](const bt::Result& r) { mr = r; md = true; });
    g->read_rssi([&](const bt::Result& r) { rr = r; rd = true; });
    VERIFY(until([&] { return md && rd; }));
    VERIFY(mr.ok);
    COMPARE(mr.number, 185);
    VERIFY(rr.ok);
    COMPARE(rr.number, -60);

    // Notifications.
    bt::Result sr;
    bool sd = false;
    g->subscribe("ffe0", "ffe1", true, [&](const bt::Result& r) { sr = r; sd = true; });
    VERIFY(until([&] { return sd; }));
    VERIFY(sr.ok);
    mock.notify("n1");
    mock.notify("n2");
    VERIFY(until([&] { return notes.size() == 2; }));
    COMPARE(notes[0], bt::uuid("ffe0") + "/" + bt::uuid("ffe1") + "/n1");
    COMPARE(notes[1], bt::uuid("ffe0") + "/" + bt::uuid("ffe1") + "/n2");
    bool ud = false;
    g->subscribe("ffe0", "ffe1", false, [&](const bt::Result&) { ud = true; });
    VERIFY(until([&] { return ud; }));
    mock.notify("n3");
    dil::test::wait(100);
    COMPARE((int)notes.size(), 2);

    // close(): Disconnect goes out, and nothing is called after it.
    bool after_close = false;
    g->read("ffe0", "ffe1", [&](const bt::Result&) { after_close = true; });
    g->close();
    g->close();
    COMPARE((int)g->state(), (int)bt::State::Closed);
    VERIFY(until([&] { return mock.disconnects.load() == 1; }));
    dil::test::wait(100);
    VERIFY(!after_close);
    COMPARE(closed, std::string("unset"));
}

DIL_TEST(BtBluez, a_device_that_drops_closes_the_link_and_fails_what_waits)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address));
    mock.advertise();
    dil::test::wait(100);
    bt::GattEvents ev;
    bool ready = false;
    std::string closed = "unset";
    ev.on_ready = [&] { ready = true; };
    ev.on_closed = [&](const std::string& w) { closed = w; };
    auto g = bt::Gatt::connect(kAddr, {}, ev);
    VERIFY(until([&] { return ready; }));
    mock.slow_ms = 300;
    std::vector<std::string> res;
    g->read("ffe0", "ffe1", [&](const bt::Result& r) { res.push_back(r.ok ? "ok" : r.error); });
    g->read("ffe0", "ffe1", [&](const bt::Result& r) { res.push_back(r.ok ? "ok" : r.error); });
    dil::test::wait(30);
    mock.drop_link();
    VERIFY(until([&] { return closed != "unset"; }));
    COMPARE(closed, std::string("disconnected"));
    COMPARE((int)g->state(), (int)bt::State::Closed);
    dil::test::wait(500);
    // Each operation was answered once, "disconnected", before on_closed; nothing comes after it.
    COMPARE((int)res.size(), 2);
    // (The mock thread is busy in the slow read when the drop is posted, so the first may well have answered.)
    VERIFY(res[0] == "ok" || res[0] == "disconnected");
    COMPARE(res[1], std::string("disconnected"));
}

DIL_TEST(BtBluez, an_operation_that_gets_no_answer_times_out)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address));
    mock.advertise();
    dil::test::wait(100);
    bt::GattOptions opt;
    opt.op_timeout_ms = 100;
    bt::GattEvents ev;
    bool ready = false;
    ev.on_ready = [&] { ready = true; };
    auto g = bt::Gatt::connect(kAddr, opt, ev);
    VERIFY(until([&] { return ready; }));
    mock.slow_ms = 600;
    bt::Result r;
    bool done = false;
    g->read("ffe0", "ffe1", [&](const bt::Result& x) { r = x; done = true; });
    VERIFY(until([&] { return done; }));
    VERIFY(!r.ok);
    COMPARE(r.error, std::string("timed out"));
}

DIL_TEST(BtBluez, an_unknown_device_fails_to_connect)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address));
    std::string closed = "unset";
    bt::GattEvents ev;
    ev.on_closed = [&](const std::string& w) { closed = w; };
    auto g = bt::Gatt::connect("01:02:03:04:05:06", {}, ev);
    VERIFY(until([&] { return closed != "unset"; }));
    VERIFY(closed.find("unknown device") != std::string::npos);
    COMPARE(mock.connect_device.load(), 1);   // BlueZ was asked to make it, and refused
}

DIL_TEST(BtBluez, a_bus_that_disappears_ends_scans_and_links)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address));
    mock.advertise();
    dil::test::wait(100);
    std::string scan_end = "unset", link_end = "unset";
    bool ready = false;
    bt::GattEvents ev;
    ev.on_ready = [&] { ready = true; };
    ev.on_closed = [&](const std::string& w) { link_end = w; };
    auto g = bt::Gatt::connect(kAddr, {}, ev);
    VERIFY(until([&] { return ready; }));
    auto s = bt::Scan::start({}, [](const bt::Advert&) {}, [&](const std::string& w) { scan_end = w; });
    VERIFY(until([&] { return mock.start_discovery.load() == 1; }));
    COMPARE((int)bt::power(), (int)bt::Power::On);

    env.daemon.kill_now();
    VERIFY(until([&] { return scan_end != "unset" && link_end != "unset"; }));
    COMPARE(scan_end, std::string("the bluetooth service went away"));
    COMPARE(link_end, std::string("the bluetooth service went away"));
    VERIFY(until([&] { return bt::power() == bt::Power::Unsupported; }));
    // A new scan says why instead of hanging.
    std::string why = "unset";
    auto s2 = bt::Scan::start({}, [](const bt::Advert&) {}, [&](const std::string& w) { why = w; });
    VERIFY(until([&] { return why != "unset"; }));
    VERIFY(why == "bluetooth service unavailable" || why == "no bluetooth adapter");
}

DIL_TEST(BtBluez, a_failed_connect_is_retried_and_then_reported)
{
    Env env;
    if (!env.daemon.ok)
        SKIP("dbus-daemon could not be started");
    Mock mock;
    VERIFY(mock.start(env.daemon.address));
    mock.advertise();
    dil::test::wait(100);
    {
        mock.connect_failures = 2;   // GattOptions::retries is 2: the third attempt connects
        bool ready = false;
        bt::GattEvents ev;
        ev.on_ready = [&] { ready = true; };
        auto g = bt::Gatt::connect(kAddr, {}, ev);
        VERIFY(until([&] { return ready; }));
        COMPARE(mock.connects.load(), 3);
        g->close();
        VERIFY(until([&] { return mock.disconnects.load() == 1; }));
    }
    {
        mock.connect_failures = 10;
        std::string closed = "unset";
        bt::GattEvents ev;
        ev.on_closed = [&](const std::string& w) { closed = w; };
        auto g = bt::Gatt::connect(kAddr, {}, ev);
        VERIFY(until([&] { return closed != "unset"; }));
        VERIFY(closed.find("le-connection-abort-by-local") != std::string::npos);
        COMPARE(mock.connects.load(), 6);   // three more attempts
    }
}
