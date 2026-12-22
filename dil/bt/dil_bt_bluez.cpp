// dil::bt on Linux: a BlueZ GATT central, over DIL's own D-Bus client
// (dil/support/dil_dbus.h), behind dil_bt.h with `Link` unchanged.
//
// Threads. dil::dbus::Connection is single-threaded, so this layer owns one Connection of its own and a worker
// thread that polls it. The frame thread's calls become commands the worker runs (a mutex-guarded queue and a
// wake pipe); everything the worker learns -- an advert, a notification, a result -- goes back through
// dil::post(), so every callback runs on the frame thread, never inside the call that caused it, and never
// after close()/stop() (each handle checks its own flag on the frame thread before it calls out).
//
// What the worker mirrors. org.bluez's ObjectManager tree (GetManagedObjects at connect, then
// InterfacesAdded / InterfacesRemoved / PropertiesChanged) is kept as path -> interface -> properties, which is
// all a central needs: the adapter (Powered), devices (Address, Name, RSSI, ManufacturerData, ServiceData,
// UUIDs, Connected, ServicesResolved, Paired), GATT services and characteristics (UUID, Flags, Service, Device,
// MTU, Value).
//
// Mapping to dil_bt.h.
//   power()              Adapter1.Powered of the first adapter; Unsupported with no BlueZ or no adapter.
//   Scan                 Adapter1.SetDiscoveryFilter {Transport: "le", DuplicateData: true} + StartDiscovery,
//                        shared by every Scan (reference counted); an advert is a Device1 that was added or
//                        whose RSSI / ManufacturerData / ServiceData / UUIDs / Name moved while it has an RSSI.
//   Gatt::connect        Device1.Connect, then wait for ServicesResolved (the connect timeout covers both);
//                        a device BlueZ has not seen yet is made with Adapter1.ConnectDevice where it offers it.
//   read / write         GattCharacteristic1.ReadValue / WriteValue {type: "request" | "command"}, one at a
//                        time per link, each with its own timeout.
//   subscribe            StartNotify / StopNotify; a notification is a Value change on a subscribed
//                        characteristic (one a read of ours caused is not).
//   Classic              paired() answers from the Paired devices; Discovery and Rfcomm stay stubs.
// Addresses are the real MAC addresses.

#include "dil/bt/dil_bt.h"
#include "dil/bt/dil_bt_bluez.h"
#include "dil/bt/dil_bt_filter.h"

#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/dil_dbus.h"

#include <poll.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace dil {
namespace bt {

using dbus::Connection;
using dbus::Message;
using dbus::Value;

// Frame-thread handles first (their bodies that need the worker come after it).
struct Session;

struct Op
{
    enum Kind { Read, Write, Subscribe, Mtu, Rssi } kind = Read;
    std::string svc, chr, value;
    WriteType   type = WriteType::Default;
    bool        on   = false;
    Done        done;   // frame thread's: only ever called from a post
};

class ScanImpl : public Scan, public std::enable_shared_from_this<ScanImpl>
{
public:
    std::function<void(const Advert&)> on_found;
    std::function<void(const std::string&)> on_stopped;
    bool live = true;
    int  id = 0;
    TimerHandle timer;

    bool running() const override { return live; }
    void stop() override;
    void heard(const Advert& a)
    {
        if (live && on_found)
            on_found(a);
    }
    void stopped(const std::string& why)
    {
        if (!live)
            return;
        live = false;
        timer.cancel();
        if (on_stopped)
            on_stopped(why);
    }
    ~ScanImpl() override { stop(); }
};

class GattImpl : public Gatt, public std::enable_shared_from_this<GattImpl>
{
public:
    std::string addr;
    GattEvents  events;
    State       st = State::Connecting;
    std::vector<Service> svcs;
    int         mtu_ = 23;
    std::shared_ptr<Session> session;
    bool        closed = false;
    bool        app_closed = false;   // close(): no callback runs again

    State state() const override { return st; }
    const std::string& address() const override { return addr; }
    const std::vector<Service>& services() const override { return svcs; }
    int mtu() const override { return mtu_; }
    const Characteristic* find(const std::string& service, const std::string& characteristic) const override
    {
        const std::string su = uuid(service), cu = uuid(characteristic);
        for (const Service& s : svcs)
            if (s.uuid == su)
                for (const Characteristic& c : s.characteristics)
                    if (c.uuid == cu)
                        return &c;
        return nullptr;
    }

    void queue(Op op);
    void read(const std::string& service, const std::string& characteristic, Done done) override
    {
        Op o; o.kind = Op::Read; o.svc = service; o.chr = characteristic; o.done = std::move(done);
        queue(std::move(o));
    }
    void write(const std::string& service, const std::string& characteristic, const std::string& value, WriteType type, Done done) override
    {
        Op o; o.kind = Op::Write; o.svc = service; o.chr = characteristic; o.value = value; o.type = type; o.done = std::move(done);
        queue(std::move(o));
    }
    void subscribe(const std::string& service, const std::string& characteristic, bool on, Done done) override
    {
        Op o; o.kind = Op::Subscribe; o.svc = service; o.chr = characteristic; o.on = on; o.done = std::move(done);
        queue(std::move(o));
    }
    void request_mtu(int, Done done) override
    {
        Op o; o.kind = Op::Mtu; o.done = std::move(done);
        queue(std::move(o));
    }
    void read_rssi(Done done) override
    {
        Op o; o.kind = Op::Rssi; o.done = std::move(done);
        queue(std::move(o));
    }
    void close() override;
    ~GattImpl() override { close(); }

    // Posted from the worker; each checks the handle is still open.
    void became_ready(const std::vector<Service>& s, int mtu)
    {
        if (closed)
            return;
        svcs = s;
        mtu_ = mtu;
        st   = State::Connected;
        if (events.on_ready)
            events.on_ready();
    }
    void notified(const std::string& svc, const std::string& chr, const std::string& value)
    {
        if (!closed && events.on_notify)
            events.on_notify(svc, chr, value);
    }
    void closed_by_device(const std::string& why)
    {
        if (closed)
            return;
        closed = true;
        st     = State::Closed;
        session.reset();
        if (events.on_closed)
            events.on_closed(why);
    }
    void complete(const Done& d, const Result& r)
    {
        // Until the app's close(): an answer that comes after the device
        // dropped the link ("disconnected") is still the call's one answer.
        if (!app_closed && d)
            d(r);
    }
};


// The worker's side of one link.
struct Session
{
    std::string address, dev_path;
    GattOptions opt;
    std::weak_ptr<GattImpl> owner;
    bool dead = false, connecting = true, ready = false, busy = false, connected = false;
    int  retries_left = 0;
    int64_t connect_deadline = 0;
    uint64_t deadline_id = 0;
    std::deque<Op> ops;
    std::set<std::string> subscribed;   // characteristic paths
    std::string reading;                // the path a read of ours is outstanding on
    Done        inflight;               // the operation on the wire: failed with "disconnected" if the link ends first
};

struct ScanSub
{
    std::weak_ptr<ScanImpl> owner;
    std::vector<std::string> services;
    std::shared_ptr<AdvertFilter> filter;   // the bus thread's: what is news to this scan
};


namespace {

const char kBluez[]    = "org.bluez";
const char kAdapter[]  = "org.bluez.Adapter1";
const char kDevice[]   = "org.bluez.Device1";
const char kService[]  = "org.bluez.GattService1";
const char kChar[]     = "org.bluez.GattCharacteristic1";
const char kProps[]    = "org.freedesktop.DBus.Properties";
const char kObjMgr[]   = "org.freedesktop.DBus.ObjectManager";
const char kDaemon[]   = "org.freedesktop.DBus";

std::string g_bus_address;   // set_bus_address(); always under g_bus_mutex

int64_t now_ms()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return s;
}

typedef std::map<std::string, Value> Props;
struct Obj
{
    std::map<std::string, Props> ifaces;
};

void read_props(const Value& dict, Props& into)
{
    for (const Value& e : dict.items)
        if (e.type == '{' && e.items.size() == 2)
            into[e.items[0].s] = e.items[1].unwrap();
}

const Value* prop(const Obj& o, const char* iface, const char* name)
{
    auto i = o.ifaces.find(iface);
    if (i == o.ifaces.end())
        return nullptr;
    auto p = i->second.find(name);
    return p == i->second.end() ? nullptr : &p->second;
}

std::string error_text_of(const Message& reply)
{
    const std::string& n = reply.error_name;
    if (n == "org.freedesktop.DBus.Error.Disconnected")
        return "disconnected";
    if (n == "org.freedesktop.DBus.Error.Timeout" || n == "org.freedesktop.DBus.Error.NoReply")
        return "timed out";
    std::string t = reply.error_text();
    return t.empty() ? n : n + ": " + t;
}

int properties_of(const Value* flags)
{
    int p = 0;
    if (!flags)
        return 0;
    for (const Value& f : flags->items)
    {
        const std::string& s = f.s;
        if (s == "broadcast")                          p |= kBroadcast;
        else if (s == "read" || s == "encrypt-read" || s == "encrypt-authenticated-read" || s == "secure-read")
            p |= kRead;
        else if (s == "write-without-response")        p |= kWriteNoResponse;
        else if (s == "write" || s == "encrypt-write" || s == "encrypt-authenticated-write" || s == "secure-write")
            p |= kWrite;
        else if (s == "notify")                        p |= kNotify;
        else if (s == "indicate")                      p |= kIndicate;
        else if (s == "authenticated-signed-writes")   p |= kSignedWrite;
        else if (s == "extended-properties")           p |= kExtended;
    }
    return p;
}

//-----------------------------------------------------------------------------
// Frame-thread handles
//-----------------------------------------------------------------------------


//-----------------------------------------------------------------------------
// The worker
//-----------------------------------------------------------------------------

class Bus
{
public:
    // ---- frame thread ----
    void ensure();
    void run(std::function<void()> cmd)
    {
        {
            std::lock_guard<std::mutex> l(m_);
            queue_.push_back(std::move(cmd));
        }
        wake();
    }
    Power power_now() { ensure(); return (Power)power_.load(); }
    // Whether BlueZ's first picture (or the lack of one) has come.
    bool known()
    {
        std::lock_guard<std::mutex> l(m_);
        return populated_;
    }
    std::vector<Device> paired_now()
    {
        ensure();
        std::lock_guard<std::mutex> l(m_);
        return paired_;
    }
    void set_power_cb(std::function<void(Power)> fn)
    {
        std::lock_guard<std::mutex> l(m_);
        power_cb_ = std::move(fn);
    }
    void stop();
    ~Bus() { stop(); }

    // ---- worker thread (called from commands) ----
    Connection conn;
    std::map<std::string, Obj> objs;
    std::map<int, ScanSub> scans;
    int next_scan = 1;
    int discovery_refs = 0;
    std::vector<std::shared_ptr<Session>> sessions;

    bool connect_bus();
    void start_scan(int id, ScanSub sub);
    void stop_scan(int id);
    void begin_connect(const std::shared_ptr<Session>& s);
    void connect_attempt(const std::shared_ptr<Session>& s);
    void end_session(const std::shared_ptr<Session>& s, const std::string& why, bool tell);
    void submit(const std::shared_ptr<Session>& s, Op op);
    void pump(const std::shared_ptr<Session>& s);
    void request_disconnect(const std::shared_ptr<Session>& s, const std::string& why = std::string(),
                            bool tell = false);
    void set_powered(bool on);
    uint64_t add_deadline(int ms, std::function<void()> fn);
    void cancel_deadline(uint64_t id);

private:
    void loop();
    void drain_wake();
    void wake();
    void lost(const char* why);
    void populate();
    void on_signal(const Message& m);
    void on_properties_changed(const std::string& path, const std::string& iface, const Value& changed);
    void on_added(const std::string& path, const Value& ifaces, bool publish_now = true);
    void on_removed(const std::string& path, const Value& names);
    void publish();
    std::string adapter_path() const;
    std::string find_device(const std::string& address) const;
    std::string find_char(const Session& s, const std::string& svc, const std::string& chr, std::string* svc_path) const;
    void maybe_advert(const std::string& path, const std::set<std::string>& keys);
    void check_session_state(const std::string& dev_path);
    void finish_ready(const std::shared_ptr<Session>& s);
    void fail_all(const std::string& why);
    void run_op(const std::shared_ptr<Session>& s, Op op);
    void op_done(const std::shared_ptr<Session>& s, Done done, Result r);
    int  device_mtu(const std::string& dev_path) const;

    std::thread th_;
    std::mutex m_;
    std::deque<std::function<void()>> queue_;
    int wake_r_ = -1, wake_w_ = -1;
    bool started_ = false, populated_ = false, quit_ = false;
    std::atomic<int> power_{ (int)Power::Unsupported };
    std::vector<Device> paired_;
    std::function<void(Power)> power_cb_;
    Power last_power_ = Power::Unsupported;
    uint32_t match_ids_[3] = {};
    struct Deadline { uint64_t id; int64_t due; std::function<void()> fn; };
    std::vector<Deadline> deadlines_;
    uint64_t next_deadline_ = 1;
    int64_t retry_after_ = 0;
};

Bus* g_bus = nullptr;
std::mutex g_bus_mutex;

Bus& bus()
{
    std::lock_guard<std::mutex> l(g_bus_mutex);
    if (!g_bus)
        g_bus = new Bus;
    return *g_bus;
}

void Bus::wake()
{
    if (wake_w_ >= 0)
    {
        char c = 1;
        ssize_t r = write(wake_w_, &c, 1);
        (void)r;
    }
}

void Bus::drain_wake()
{
    char b[64];
    while (read(wake_r_, b, sizeof b) > 0) {}
}

void Bus::ensure()
{
    std::unique_lock<std::mutex> l(m_);
    if (!started_)
    {
        int p[2];
        if (pipe2(p, O_CLOEXEC | O_NONBLOCK) != 0)
            return;
        wake_r_  = p[0];
        wake_w_  = p[1];
        started_ = true;
        quit_    = false;
        th_      = std::thread([this] { loop(); });
    }
    // Does not wait for the first picture of BlueZ: on a machine with no adapter the bluetooth service
    // never starts and D-Bus holds the call for as long as it tries to, which froze the frame thread for
    // two seconds at every call (an app's window came up 2 s late). Until the picture is there power()
    // says Unsupported and paired() says none, and on_power_changed() tells of the real state when it
    // arrives; what is asked meanwhile (a scan, a connection) waits in the queue, in loop().
}

void Bus::stop()
{
    {
        std::lock_guard<std::mutex> l(m_);
        if (!started_)
            return;
        quit_ = true;
    }
    wake();
    if (th_.joinable())
        th_.join();
    std::lock_guard<std::mutex> l(m_);
    close(wake_r_);
    close(wake_w_);
    wake_r_ = wake_w_ = -1;
    started_ = populated_ = false;
    queue_.clear();
    objs.clear();
    scans.clear();
    sessions.clear();
    deadlines_.clear();
    discovery_refs = 0;
    paired_.clear();
    power_.store((int)Power::Unsupported);
    last_power_ = Power::Unsupported;
    conn.close();
}

uint64_t Bus::add_deadline(int ms, std::function<void()> fn)
{
    const uint64_t id = next_deadline_++;
    deadlines_.push_back({ id, now_ms() + ms, std::move(fn) });
    return id;
}

void Bus::cancel_deadline(uint64_t id)
{
    deadlines_.erase(std::remove_if(deadlines_.begin(), deadlines_.end(), [id](const Deadline& d) { return d.id == id; }),
                     deadlines_.end());
}

void Bus::loop()
{
    for (;;)
    {
        // The bus first, then the commands: they need the picture of BlueZ it brings, so they are held
        // until it has come (or the bus has said there is none).
        if (!conn.connected() && now_ms() >= retry_after_)
            connect_bus();
        std::deque<std::function<void()>> cmds;
        {
            std::lock_guard<std::mutex> l(m_);
            if (quit_)
                return;
            if (populated_)
                cmds.swap(queue_);
        }
        for (auto& c : cmds)
            c();

        int timeout = -1;
        if (conn.connected())
            timeout = conn.next_timeout_ms();
        if (!deadlines_.empty())
        {
            int64_t soonest = deadlines_[0].due;
            for (auto& d : deadlines_)
                soonest = std::min(soonest, d.due);
            const int ms = (int)std::max<int64_t>(0, soonest - now_ms());
            timeout = timeout < 0 ? ms : std::min(timeout, ms);
        }
        if (!conn.connected())   // look for the bus again now and then
        {
            const int ms = (int)std::max<int64_t>(50, retry_after_ - now_ms());
            timeout = timeout < 0 ? ms : std::min(timeout, ms);
        }
        pollfd fds[2] = { { wake_r_, POLLIN, 0 }, { conn.connected() ? conn.fd() : -1, POLLIN, 0 } };
        poll(fds, 2, timeout);
        if (fds[0].revents & POLLIN)
            drain_wake();
        if (conn.connected())
        {
            // dispatch() also expires timed-out calls, so it runs whether or not the fd was readable.
            if (!conn.dispatch())
                lost("the bluetooth service went away");
        }
        const int64_t t = now_ms();
        std::vector<Deadline> due;
        for (auto it = deadlines_.begin(); it != deadlines_.end();)
        {
            if (it->due <= t)
            {
                due.push_back(*it);
                it = deadlines_.erase(it);
            }
            else
                ++it;
        }
        for (auto& d : due)
            d.fn();
    }
}

bool Bus::connect_bus()
{
    std::string addr;
    {
        // The mutex the writer (set_bus_address) holds, not this Bus's own.
        std::lock_guard<std::mutex> l(g_bus_mutex);
        addr = g_bus_address;
    }
    if (addr.empty())
        if (const char* e = getenv("DIL_BT_BUS_ADDRESS"))
            addr = e;
    std::string err;
    const bool ok = addr.empty() ? conn.connect_system(err) : conn.connect_address(addr, err);
    if (!ok)
    {
        retry_after_ = now_ms() + 1000;
        {
            std::lock_guard<std::mutex> l(m_);
            populated_ = true;   // no bus: the answer is Unsupported, and callers need not wait
        }
        return false;
    }
    // The matches. PropertiesChanged and ObjectManager come from org.bluez; NameOwnerChanged says it went.
    auto handler = [this](const Message& m) { on_signal(m); };
    match_ids_[0] = conn.add_match("type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager'", handler);
    match_ids_[1] = conn.add_match("type='signal',sender='org.bluez',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'", handler);
    match_ids_[2] = conn.add_match("type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'", handler);
    populate();
    return true;
}

void Bus::populate()
{
    objs.clear();
    Message call = Message::method_call(kBluez, "/", kObjMgr, "GetManagedObjects");
    conn.call_async(std::move(call), [this](const Message& r) {
        if (!r.is_error() && !r.body.empty())
            for (const Value& e : r.body[0].items)
                if (e.type == '{' && e.items.size() == 2)
                    on_added(e.items[0].s, e.items[1], false);
        publish();
        {
            std::lock_guard<std::mutex> l(m_);
            populated_ = true;
        }
    }, 5000);
}

void Bus::lost(const char* why)
{
    conn.close();
    retry_after_ = now_ms() + 500;
    objs.clear();
    fail_all(why);
    publish();
}

// Every scan and link ends, with `why`.
void Bus::fail_all(const std::string& why)
{
    auto subs = scans;
    scans.clear();
    discovery_refs = 0;
    for (auto& kv : subs)
    {
        auto owner = kv.second.owner;
        dil::post([owner, why] {
            if (auto p = owner.lock())
                p->stopped(why);
        });
    }
    auto ss = sessions;
    for (auto& s : ss)
        end_session(s, why, true);
}

std::string Bus::adapter_path() const
{
    for (auto& kv : objs)
        if (kv.second.ifaces.count(kAdapter))
            return kv.first;
    return std::string();
}

std::string Bus::find_device(const std::string& address) const
{
    const std::string want = lower(address);
    for (auto& kv : objs)
        if (const Value* a = prop(kv.second, kDevice, "Address"))
            if (lower(a->s) == want)
                return kv.first;
    return std::string();
}

std::string Bus::find_char(const Session& s, const std::string& svc, const std::string& chr, std::string* svc_path) const
{
    const std::string su = uuid(svc), cu = uuid(chr);
    for (auto& kv : objs)
    {
        const Value* u = prop(kv.second, kChar, "UUID");
        const Value* sp = prop(kv.second, kChar, "Service");
        if (!u || !sp || uuid(u->s) != cu)
            continue;
        auto so = objs.find(sp->s);
        if (so == objs.end())
            continue;
        const Value* su2 = prop(so->second, kService, "UUID");
        const Value* dev = prop(so->second, kService, "Device");
        if (su2 && dev && uuid(su2->s) == su && dev->s == s.dev_path)
        {
            if (svc_path)
                *svc_path = sp->s;
            return kv.first;
        }
    }
    return std::string();
}

int Bus::device_mtu(const std::string& dev_path) const
{
    int mtu = 23;
    for (auto& kv : objs)
        if (const Value* sp = prop(kv.second, kChar, "Service"))
            if (const Value* m = prop(kv.second, kChar, "MTU"))
            {
                auto so = objs.find(sp->s);
                if (so != objs.end())
                    if (const Value* d = prop(so->second, kService, "Device"))
                        if (d->s == dev_path)
                            mtu = std::max(mtu, (int)m->uint());
            }
    return mtu;
}

// The picture the frame thread reads: the adapter's power, and the paired devices.
void Bus::publish()
{
    Power p = Power::Unsupported;
    const std::string ap = adapter_path();
    if (conn.connected() && !ap.empty())
    {
        const Value* on = prop(objs[ap], kAdapter, "Powered");
        p = on && on->boolean() ? Power::On : Power::Off;
    }
    std::vector<Device> paired;
    for (auto& kv : objs)
    {
        const Value* pd = prop(kv.second, kDevice, "Paired");
        if (!pd || !pd->boolean())
            continue;
        Device d;
        if (const Value* a = prop(kv.second, kDevice, "Address")) d.address = a->s;
        if (const Value* n = prop(kv.second, kDevice, "Name")) d.name = n->s;
        // BlueZ gives every device an AddressType ("public" for BR/EDR too),
        // so that alone made every classic device Dual. What only LE has:
        // a random address, an Appearance, advertising flags or data.
        const Value* at = prop(kv.second, kDevice, "AddressType");
        const bool   le = (at && at->s == "random") || prop(kv.second, kDevice, "Appearance") ||
                        prop(kv.second, kDevice, "AdvertisingFlags") ||
                        prop(kv.second, kDevice, "AdvertisingData");
        const bool classic = prop(kv.second, kDevice, "Class") != nullptr;
        d.kind = le && classic ? Kind::Dual : le ? Kind::Le : classic ? Kind::Classic : Kind::Unknown;
        paired.push_back(d);
    }
    std::function<void(Power)> cb;
    bool changed = false;
    {
        std::lock_guard<std::mutex> l(m_);
        paired_ = paired;
        changed = p != last_power_;
        last_power_ = p;
        cb = power_cb_;
    }
    power_.store((int)p);
    if (changed && cb)
        dil::post([cb, p] { cb(p); });
}

//-----------------------------------------------------------------------------
// Signals
//-----------------------------------------------------------------------------

void Bus::on_signal(const Message& m)
{
    if (m.interface == kObjMgr && m.member == "InterfacesAdded" && m.body.size() >= 2)
        on_added(m.body[0].s, m.body[1]);
    else if (m.interface == kObjMgr && m.member == "InterfacesRemoved" && m.body.size() >= 2)
        on_removed(m.body[0].s, m.body[1]);
    else if (m.interface == kProps && m.member == "PropertiesChanged" && m.body.size() >= 2)
        on_properties_changed(m.path, m.body[0].s, m.body[1]);
    else if (m.interface == kDaemon && m.member == "NameOwnerChanged" && m.body.size() >= 3)
    {
        if (m.body[2].s.empty())
        {
            objs.clear();
            fail_all("the bluetooth service went away");
            publish();
        }
        else
            populate();
    }
}

// `publish_now`: what publish() reports -- the adapter's power, the paired
// devices -- is worked out again when the object is one of those; populate()
// says no for each of the objects it is handed and publishes once after them.
// Publishing after every one walked every object each time: quadratic in what
// BlueZ holds, every remembered device and each connected one's GATT tree
// (review 2026-11-04d's open item, fixed 2026-11-04e).
void Bus::on_added(const std::string& path, const Value& ifaces, bool publish_now)
{
    Obj& o = objs[path];
    std::set<std::string> keys;
    bool device = false, adapter = false;
    for (const Value& e : ifaces.items)
        if (e.type == '{' && e.items.size() == 2)
        {
            Props& p = o.ifaces[e.items[0].s];
            Props fresh;
            read_props(e.items[1], fresh);
            for (auto& kv : fresh)
            {
                p[kv.first] = kv.second;
                keys.insert(kv.first);
            }
            device  = device || e.items[0].s == kDevice;
            adapter = adapter || e.items[0].s == kAdapter;
        }
    if (device)
        maybe_advert(path, keys);
    const Value* paired = device ? prop(o, kDevice, "Paired") : nullptr;
    if (publish_now && (adapter || (paired && paired->boolean())))
        publish();
    // A link waiting for its services.
    if (const Value* d = prop(o, kService, "Device"))
        check_session_state(d->s);
}

void Bus::on_removed(const std::string& path, const Value& names)
{
    auto it = objs.find(path);
    if (it == objs.end())
        return;
    const bool device_gone = std::any_of(names.items.begin(), names.items.end(), [](const Value& n) { return n.s == kDevice; });
    for (const Value& n : names.items)
        it->second.ifaces.erase(n.s);
    if (it->second.ifaces.empty())
        objs.erase(it);
    if (device_gone)
    {
        auto ss = sessions;
        for (auto& s : ss)
            if (s->dev_path == path)
                end_session(s, "device removed", true);
    }
    publish();
}

void Bus::on_properties_changed(const std::string& path, const std::string& iface, const Value& changed)
{
    auto it = objs.find(path);
    if (it == objs.end())
        return;
    Props fresh;
    read_props(changed, fresh);
    std::set<std::string> keys;
    for (auto& kv : fresh)
    {
        it->second.ifaces[iface][kv.first] = kv.second;
        keys.insert(kv.first);
    }
    if (iface == kAdapter)
        publish();
    else if (iface == kDevice)
    {
        maybe_advert(path, keys);
        if (keys.count("Paired") || keys.count("Name"))
            publish();
        check_session_state(path);
    }
    else if (iface == kChar && keys.count("Value"))
    {
        // A notification, for the link that subscribed -- unless a read of ours made the value move.
        const Value* sp = prop(it->second, kChar, "Service");
        const Value* cu = prop(it->second, kChar, "UUID");
        if (!sp || !cu)
            return;
        auto so = objs.find(sp->s);
        if (so == objs.end())
            return;
        const Value* dev = prop(so->second, kService, "Device");
        const Value* su  = prop(so->second, kService, "UUID");
        if (!dev || !su)
            return;
        for (auto& s : sessions)
            if (s->dev_path == dev->s && !s->dead && s->subscribed.count(path) && s->reading != path)
            {
                std::string value = fresh["Value"].s;
                std::weak_ptr<GattImpl> owner = s->owner;
                const std::string svc = uuid(su->s), chr = uuid(cu->s);
                dil::post([owner, svc, chr, value] {
                    if (auto g = owner.lock())
                        g->notified(svc, chr, value);
                });
            }
    }
}

//-----------------------------------------------------------------------------
// Scanning
//-----------------------------------------------------------------------------

void Bus::maybe_advert(const std::string& path, const std::set<std::string>& keys)
{
    if (scans.empty())
        return;
    static const char* const kHeard[] = { "RSSI", "ManufacturerData", "ServiceData", "UUIDs", "Name" };
    bool heard = false;
    for (const char* k : kHeard)
        heard = heard || keys.count(k);
    auto it = objs.find(path);
    if (!heard || it == objs.end() || !prop(it->second, kDevice, "RSSI"))
        return;
    const Obj& o = it->second;
    Advert a;
    if (const Value* v = prop(o, kDevice, "Address")) a.address = v->s;
    if (const Value* v = prop(o, kDevice, "Name")) a.name = v->s;
    a.rssi = (int)prop(o, kDevice, "RSSI")->sint();
    if (const Value* v = prop(o, kDevice, "UUIDs"))
        for (const Value& u : v->items)
            a.services.push_back(uuid(u.s));
    if (const Value* v = prop(o, kDevice, "ManufacturerData"))
        if (!v->items.empty() && v->items[0].items.size() == 2)
        {
            a.manufacturer_id   = (int)v->items[0].items[0].uint();
            a.manufacturer_data = v->items[0].items[1].unwrap().s;
        }
    for (auto& kv : scans)
    {
        const ScanSub& sub = kv.second;
        if (!sub.services.empty())
        {
            bool hit = false;
            for (const std::string& w : sub.services)
                hit = hit || std::find(a.services.begin(), a.services.end(), uuid(w)) != a.services.end();
            if (!hit)
                continue;
        }
        // Nothing new from this address: no frame for it.
        Advert one = a;
        if (sub.filter && !sub.filter->pass(one))
            continue;
        auto owner = sub.owner;
        dil::post([owner, one] {
            if (auto p = owner.lock())
                p->heard(one);
        });
    }
}

void Bus::start_scan(int id, ScanSub sub)
{
    auto owner = sub.owner;
    auto fail = [owner](const std::string& why) {
        dil::post([owner, why] {
            if (auto p = owner.lock())
                p->stopped(why);
        });
    };
    if (!conn.connected())
        return fail("bluetooth service unavailable");
    const std::string ap = adapter_path();
    if (ap.empty())
        return fail("no bluetooth adapter");
    const Value* on = prop(objs[ap], kAdapter, "Powered");
    if (!on || !on->boolean())
        return fail("bluetooth is off");
    scans[id] = std::move(sub);
    if (discovery_refs++ > 0)
        return;
    Value filter = Value::Dict();
    filter.dict_set("Transport", Value::String("le"));
    filter.dict_set("DuplicateData", Value::Bool(true));
    Message f = Message::method_call(kBluez, ap, kAdapter, "SetDiscoveryFilter", { filter });
    conn.call_async(std::move(f), [this, ap](const Message&) {   // a filter BlueZ refuses is not fatal
        Message s = Message::method_call(kBluez, ap, kAdapter, "StartDiscovery");
        conn.call_async(std::move(s), [this](const Message& r) {
            if (!r.is_error() || r.error_name == "org.bluez.Error.InProgress")
                return;
            // Every scan open now shares this one discovery, the ones that
            // joined while it was being started too: all of them have
            // stopped. (Only the first was told before, and the rest kept
            // discovery_refs up, so no later scan started discovery again.)
            const std::string why = error_text_of(r);
            for (auto& kv : scans)
            {
                auto owner = kv.second.owner;
                dil::post([owner, why] {
                    if (auto p = owner.lock())
                        p->stopped(why);
                });
            }
            scans.clear();
            discovery_refs = 0;
        }, 5000);
    }, 5000);
}

void Bus::stop_scan(int id)
{
    if (!scans.erase(id))
        return;
    if (--discovery_refs > 0 || !conn.connected())
        return;
    discovery_refs = 0;
    const std::string ap = adapter_path();
    if (ap.empty())
        return;
    Message s = Message::method_call(kBluez, ap, kAdapter, "StopDiscovery");
    conn.call_async(std::move(s), [](const Message&) {}, 5000);
}

void Bus::set_powered(bool on)
{
    const std::string ap = adapter_path();
    if (ap.empty() || !conn.connected())
        return;
    conn.call_async(Message::method_call(kBluez, ap, kProps, "Set", { Value::String(kAdapter), Value::String("Powered"), Value::Variant(Value::Bool(on)) }),
                    [](const Message&) {}, 5000);
}

//-----------------------------------------------------------------------------
// Links
//-----------------------------------------------------------------------------

void Bus::end_session(const std::shared_ptr<Session>& s, const std::string& why, bool tell)
{
    if (s->dead)
        return;
    s->dead = true;
    if (s->deadline_id)
        cancel_deadline(s->deadline_id);
    sessions.erase(std::remove(sessions.begin(), sessions.end(), s), sessions.end());
    // Whatever was waiting fails; the operation in flight completes through its own callback.
    std::deque<Op> ops;
    ops.swap(s->ops);
    std::weak_ptr<GattImpl> owner = s->owner;
    if (s->busy && s->inflight)
    {
        Done d = s->inflight;
        s->inflight = nullptr;
        dil::post([owner, d] {
            if (auto g = owner.lock())
                g->complete(d, [] { Result r; r.error = "disconnected"; return r; }());
        });
    }
    for (Op& op : ops)
    {
        Done d = op.done;
        dil::post([owner, d] {
            if (auto g = owner.lock())
                g->complete(d, [] { Result r; r.error = "disconnected"; return r; }());
        });
    }
    if (tell)
        dil::post([owner, why] {
            if (auto g = owner.lock())
                g->closed_by_device(why);
        });
}

// Ends the link, and asks BlueZ to drop the device -- also while a Connect is
// still out, which Disconnect cancels: left alone, it could come up later with
// no link to own it. `tell` reports `why` to the handle (a timeout does; the
// app's own close() does not).
void Bus::request_disconnect(const std::shared_ptr<Session>& s, const std::string& why, bool tell)
{
    s->subscribed.clear();
    if (conn.connected() && !s->dev_path.empty() && (s->connected || s->connecting))
        conn.call_async(Message::method_call(kBluez, s->dev_path, kDevice, "Disconnect"), [](const Message&) {}, 5000);
    end_session(s, why, tell);
}

// Device1.Connect, again after a failure while there are retries left.
void Bus::connect_attempt(const std::shared_ptr<Session>& s)
{
    conn.call_async(Message::method_call(kBluez, s->dev_path, kDevice, "Connect"), [this, s](const Message& r) {
        if (s->dead)
            return;
        if (r.is_error())
        {
            if (s->retries_left-- > 0 && r.error_name != "org.freedesktop.DBus.Error.Disconnected")
            {
                connect_attempt(s);
                return;
            }
            if (s->deadline_id)
                cancel_deadline(s->deadline_id);
            s->deadline_id = 0;
            end_session(s, error_text_of(r), true);
            return;
        }
        s->connected = true;
        check_session_state(s->dev_path);
    }, s->opt.connect_timeout_ms);
}

void Bus::begin_connect(const std::shared_ptr<Session>& s)
{
    sessions.push_back(s);
    auto fail = [this, s](const std::string& why) { end_session(s, why, true); };
    if (!conn.connected())
        return fail("bluetooth service unavailable");
    const std::string ap = adapter_path();
    if (ap.empty())
        return fail("no bluetooth adapter");
    s->dev_path = find_device(s->address);
    s->deadline_id = add_deadline(s->opt.connect_timeout_ms, [this, s] {
        s->deadline_id = 0;
        if (!s->ready && !s->dead)
        {
            // One call: a request_disconnect() and then an end_session()
            // ended the session quietly first, and "timed out" never reached
            // the handle, which stayed Connecting.
            request_disconnect(s, "timed out", true);
        }
    });
    auto connect = [this, s] {
        // The device may already be up (another program connected it).
        const Obj& o = objs[s->dev_path];
        const Value* c = prop(o, kDevice, "Connected");
        s->connecting = true;
        s->connected  = c && c->boolean();
        if (s->connected)
        {
            check_session_state(s->dev_path);
            return;
        }
        connect_attempt(s);
    };
    if (s->dev_path.empty())
    {
        // BlueZ has not seen it: Adapter1.ConnectDevice (BlueZ run with --experimental) makes it and connects.
        Value args = Value::Dict();
        args.dict_set("Address", Value::String(s->address));
        conn.call_async(Message::method_call(kBluez, ap, kAdapter, "ConnectDevice", { args }), [this, s, fail, connect](const Message& r) {
            if (s->dead)
                return;
            if (r.is_error())
            {
                if (s->deadline_id)
                    cancel_deadline(s->deadline_id);
                s->deadline_id = 0;
                fail("unknown device " + s->address + " (scan for it first)");
                return;
            }
            s->dev_path = !r.body.empty() ? r.body[0].s : find_device(s->address);
            s->connected = true;
            check_session_state(s->dev_path);
        }, s->opt.connect_timeout_ms);
        return;
    }
    connect();
}

// A device property moved (or a GATT object arrived): decide what a link waiting on it does next.
void Bus::check_session_state(const std::string& dev_path)
{
    auto ss = sessions;
    for (auto& s : ss)
    {
        if (s->dev_path != dev_path || s->dead)
            continue;
        auto it = objs.find(dev_path);
        const Value* c = it == objs.end() ? nullptr : prop(it->second, kDevice, "Connected");
        const bool connected = c && c->boolean();
        if (!connected && (s->ready || (s->connected && s->connecting && c)))
        {
            // Lost: while up, or while waiting for its services after Connect said yes.
            if (s->deadline_id)
                cancel_deadline(s->deadline_id);
            s->deadline_id = 0;
            end_session(s, "disconnected", true);
            continue;
        }
        const Value* rs = it == objs.end() ? nullptr : prop(it->second, kDevice, "ServicesResolved");
        if (connected && rs && rs->boolean() && !s->ready)
            finish_ready(s);
    }
}

void Bus::finish_ready(const std::shared_ptr<Session>& s)
{
    s->ready      = true;
    s->connecting = false;
    if (s->deadline_id)
        cancel_deadline(s->deadline_id);
    s->deadline_id = 0;
    std::vector<Service> services;
    for (auto& kv : objs)
    {
        const Value* dev = prop(kv.second, kService, "Device");
        const Value* su  = prop(kv.second, kService, "UUID");
        if (!dev || !su || dev->s != s->dev_path)
            continue;
        Service svc;
        svc.uuid = uuid(su->s);
        for (auto& ck : objs)
        {
            const Value* sp = prop(ck.second, kChar, "Service");
            const Value* cu = prop(ck.second, kChar, "UUID");
            if (sp && cu && sp->s == kv.first)
            {
                Characteristic c;
                c.uuid       = uuid(cu->s);
                c.properties = properties_of(prop(ck.second, kChar, "Flags"));
                svc.characteristics.push_back(c);
            }
        }
        services.push_back(svc);
    }
    const int mtu = device_mtu(s->dev_path);
    std::weak_ptr<GattImpl> owner = s->owner;
    dil::post([owner, services, mtu] {
        if (auto g = owner.lock())
            g->became_ready(services, mtu);
    });
    pump(s);
}

void Bus::submit(const std::shared_ptr<Session>& s, Op op)
{
    if (s->dead)
    {
        std::weak_ptr<GattImpl> owner = s->owner;
        Done d = op.done;
        dil::post([owner, d] {
            if (auto g = owner.lock())
                g->complete(d, [] { Result r; r.error = "disconnected"; return r; }());
        });
        return;
    }
    s->ops.push_back(std::move(op));
    pump(s);
}

void Bus::pump(const std::shared_ptr<Session>& s)
{
    if (s->busy || !s->ready || s->dead || s->ops.empty())
        return;
    Op op = std::move(s->ops.front());
    s->ops.pop_front();
    s->busy = true;
    s->inflight = op.done;
    run_op(s, std::move(op));
}

void Bus::op_done(const std::shared_ptr<Session>& s, Done done, Result r)
{
    if (s->dead)   // the link ended first: end_session() already answered it
        return;
    s->inflight = nullptr;
    s->busy    = false;
    s->reading.clear();
    std::weak_ptr<GattImpl> owner = s->owner;
    dil::post([owner, done, r] {
        if (auto g = owner.lock())
            g->complete(done, r);
    });
    pump(s);
}

void Bus::run_op(const std::shared_ptr<Session>& s, Op op)
{
    auto finish = [this, s, done = op.done](Result r) { op_done(s, done, r); };
    auto failure = [finish](const std::string& why) { Result r; r.error = why; finish(r); };
    if (!conn.connected())
        return failure("disconnected");

    if (op.kind == Op::Mtu)
    {
        Result r;
        r.ok = true;
        r.number = device_mtu(s->dev_path);
        return finish(r);
    }
    if (op.kind == Op::Rssi)
    {
        auto it = objs.find(s->dev_path);
        const Value* v = it == objs.end() ? nullptr : prop(it->second, kDevice, "RSSI");
        if (!v)
            return failure("rssi not available");
        Result r;
        r.ok = true;
        r.number = (int)v->sint();
        return finish(r);
    }

    std::string svc_path;
    const std::string cp = find_char(*s, op.svc, op.chr, &svc_path);
    if (cp.empty())
        return failure("no such characteristic");
    const int flags = properties_of(prop(objs[cp], kChar, "Flags"));
    const int timeout = s->opt.op_timeout_ms;

    if (op.kind == Op::Read)
    {
        s->reading = cp;
        conn.call_async(Message::method_call(kBluez, cp, kChar, "ReadValue", { Value::Dict() }), [finish](const Message& r) {
            Result out;
            if (r.is_error())
                out.error = error_text_of(r);
            else
            {
                out.ok = true;
                if (!r.body.empty())
                    out.value = r.body[0].s;
            }
            finish(out);
        }, timeout);
    }
    else if (op.kind == Op::Write)
    {
        bool with_response = op.type == WriteType::WithResponse ||
                             (op.type == WriteType::Default && (flags & kWrite));
        if (op.type == WriteType::Default && !(flags & kWrite))
            with_response = false;
        Value opts = Value::Dict();
        opts.dict_set("type", Value::String(with_response ? "request" : "command"));
        conn.call_async(Message::method_call(kBluez, cp, kChar, "WriteValue", { Value::Bytes(op.value), opts }), [finish](const Message& r) {
            Result out;
            if (r.is_error())
                out.error = error_text_of(r);
            else
                out.ok = true;
            finish(out);
        }, timeout);
    }
    else if (op.kind == Op::Subscribe)
    {
        const bool on = op.on;
        conn.call_async(Message::method_call(kBluez, cp, kChar, on ? "StartNotify" : "StopNotify"), [s, cp, on, finish](const Message& r) {
            Result out;
            if (r.is_error() && !(on && r.error_name == "org.bluez.Error.InProgress"))
            {
                out.error = error_text_of(r);
                // A StartNotify BlueZ refused: the path taken early below is
                // given back, or its Value changes (a read's, another
                // program's notify) kept arriving as notifications of a
                // subscription that failed (dilc review 2026-11-04h).
                if (on)
                    s->subscribed.erase(cp);
            }
            else
            {
                out.ok = true;
                if (on)
                    s->subscribed.insert(cp);
                else
                    s->subscribed.erase(cp);
            }
            finish(out);
        }, timeout);
        if (on)
            s->subscribed.insert(cp);   // a value that races the reply is still a notification
    }
}

//-----------------------------------------------------------------------------
// The frame-thread objects
//-----------------------------------------------------------------------------

} // namespace


//-----------------------------------------------------------------------------
// Frame-thread handles, continued
//-----------------------------------------------------------------------------

void ScanImpl::stop()
{
    if (!live)
        return;
    live = false;
    timer.cancel();
    const int i = id;
    bus().run([i] { bus().stop_scan(i); });
}

void GattImpl::queue(Op op)
{
    if (closed || !session)
    {
        // The device dropped the link (on_closed has run, or is on its way):
        // the call still gets its one answer, as dil_bt.h promises -- only
        // after the app's own close() does nothing come back.
        if (!app_closed && op.done)
        {
            std::weak_ptr<GattImpl> self = weak_from_this();
            Done d = std::move(op.done);
            dil::post([self, d] {
                auto g = self.lock();
                if (g && !g->app_closed)
                    d([] { Result r; r.error = "disconnected"; return r; }());
            });
        }
        return;
    }
    auto s = session;
    bus().run([s, op]() mutable { bus().submit(s, std::move(op)); });
}

void GattImpl::close()
{
    app_closed = true;
    if (closed)
    {
        session.reset();
        return;
    }
    closed = true;
    st     = State::Closed;
    if (session)
    {
        auto s = session;
        session.reset();
        bus().run([s] { bus().request_disconnect(s); });
    }
}

//-----------------------------------------------------------------------------
// dil_bt.h
//-----------------------------------------------------------------------------

Power power() { return bus().power_now(); }

void on_power_changed(std::function<void(Power)> fn) { bus().set_power_cb(std::move(fn)); }

bool request_power_on()
{
    // Before the first picture of BlueZ nothing says there is no adapter: the request waits for it.
    if (bus().known() && bus().power_now() == Power::Unsupported)
        return false;
    bus().run([] { bus().set_powered(true); });
    return true;
}

std::vector<std::string> access_permissions() { return {}; }
bool                     has_access() { return true; }

void request_access(std::function<void(bool)> done)
{
    if (done)
        dil::after(0, [done] { done(true); });
}

bool scan_needs_location_on() { return false; }

std::vector<Device> paired() { return bus().paired_now(); }

std::shared_ptr<Scan> Scan::start(const ScanOptions& options, std::function<void(const Advert&)> on_found,
                                  std::function<void(const std::string&)> on_stopped)
{
    bus().ensure();
    auto s        = std::make_shared<ScanImpl>();
    s->on_found   = std::move(on_found);
    s->on_stopped = std::move(on_stopped);
    static int next = 1;
    s->id         = next++;
    ScanSub sub;
    sub.owner    = s;
    sub.services = options.services;
    sub.filter   = std::make_shared<AdvertFilter>(options.every_advert);
    const int id = s->id;
    bus().run([id, sub]() mutable { bus().start_scan(id, std::move(sub)); });
    if (options.duration_ms > 0)
    {
        std::weak_ptr<ScanImpl> w = s;
        s->timer = dil::after(options.duration_ms, [w] {
            if (auto p = w.lock())
                if (p->live)
                {
                    p->stop();
                    if (p->on_stopped)
                        p->on_stopped("");
                }
        });
    }
    return s;
}

namespace {

// Classic stays a stub on Linux (decision 19): what dil_bt_none.cpp says.
const char kUnsupported[] = "unsupported";

class NoDiscovery : public Discovery
{
public:
    bool live = true;
    bool running() const override { return live; }
    void stop() override { live = false; }
};

class NoRfcomm : public Rfcomm
{
public:
    State state() const override { return State::Closed; }
    bool  send(const std::string&) override { return false; }
    void  close() override { token.reset(); }
    std::shared_ptr<bool> token = std::make_shared<bool>(true);
};

} // namespace

std::shared_ptr<Discovery> Discovery::start(std::function<void(const Device&)>, std::function<void(const std::string&)> on_finished)
{
    auto d = std::make_shared<NoDiscovery>();
    std::weak_ptr<NoDiscovery> w = d;
    dil::after(0, [w, on_finished] {
        auto p = w.lock();
        if (!p || !p->live)
            return;
        p->live = false;
        if (on_finished)
            on_finished(kUnsupported);
    });
    return d;
}

std::shared_ptr<Rfcomm> Rfcomm::connect(const std::string&, const RfcommOptions&, StreamEvents events)
{
    auto r = std::make_shared<NoRfcomm>();
    std::weak_ptr<bool> alive = r->token;
    auto on_closed = events.on_closed;
    dil::after(0, [alive, on_closed] {
        if (alive.lock() && on_closed)
            on_closed(kUnsupported);
    });
    return r;
}

std::shared_ptr<Gatt> Gatt::connect(const std::string& address, const GattOptions& options, GattEvents events)
{
    bus().ensure();
    auto g    = std::make_shared<GattImpl>();
    g->addr   = address;
    g->events = std::move(events);
    auto s    = std::make_shared<Session>();
    s->address      = address;
    s->opt          = options;
    s->retries_left = options.retries;
    s->owner        = g;
    g->session      = s;
    bus().run([s] { bus().begin_connect(s); });
    return g;
}

namespace bluez {

void set_bus_address(const char* address)
{
    std::lock_guard<std::mutex> l(g_bus_mutex);
    g_bus_address = address ? address : "";
}

void reset()
{
    Bus* b;
    {
        std::lock_guard<std::mutex> l(g_bus_mutex);
        b = g_bus;
    }
    if (b)
        b->stop();
}

} // namespace bluez

} // namespace bt
} // namespace dil
