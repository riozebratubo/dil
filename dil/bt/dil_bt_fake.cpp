// dil::bt::fake's implementation, and dil::bt's own platform functions on top
// of it -- the whole alternative backend a test target links instead of
// dil_bt_none.cpp/dil_bt_android.cpp. See dil_bt_fake.h.

#include "dil_bt_fake.h"

#include "dil/runtime/dil_after.h"

#include <algorithm>

namespace dil {
namespace bt {
namespace fake {

namespace {
// Every live Peripheral, registered/unregistered by its own ctor/dtor.
// Non-owning: a Peripheral is the test's own object (a local, a member, a
// unique_ptr -- never this file's to keep alive), so the registry's job is
// only to be findable by address while it lives.
std::vector<Peripheral*>& registry()
{
    static std::vector<Peripheral*> r;
    return r;
}

Peripheral* find_peripheral(const std::string& address)
{
    for (Peripheral* p : registry())
        if (p->address == address)
            return p;
    return nullptr;
}
} // namespace

Peripheral::Peripheral(std::string addr, std::string nm) : address(std::move(addr)), name(std::move(nm))
{
    registry().push_back(this);
}

Peripheral::~Peripheral()
{
    if (sink_)
        sink_->force_close("peripheral gone");
    registry().erase(std::remove(registry().begin(), registry().end(), this), registry().end());
}

Peripheral::CharState* Peripheral::find_state(const std::string& service, const std::string& characteristic)
{
    const std::string s = dil::bt::uuid(service), c = dil::bt::uuid(characteristic);
    for (CharState& st : chars_)
        if (st.service == s && st.characteristic == c)
            return &st;
    return nullptr;
}

const Peripheral::CharState* Peripheral::find_state(const std::string& service,
                                                     const std::string& characteristic) const
{
    return const_cast<Peripheral*>(this)->find_state(service, characteristic);
}

void Peripheral::add_characteristic(const std::string& service, const std::string& characteristic, int properties,
                                     std::string initial_value)
{
    if (CharState* st = find_state(service, characteristic))
    {
        st->properties = properties;
        return;
    }
    CharState st;
    st.service        = dil::bt::uuid(service);
    st.characteristic = dil::bt::uuid(characteristic);
    st.properties      = properties;
    st.value           = std::move(initial_value);
    chars_.push_back(std::move(st));
}

void Peripheral::set_value(const std::string& service, const std::string& characteristic, std::string value)
{
    if (CharState* st = find_state(service, characteristic))
        st->value = std::move(value);
}

void Peripheral::notify(const std::string& service, const std::string& characteristic, const std::string& value)
{
    CharState* st = find_state(service, characteristic);
    if (!st || !st->subscribed)
        return;
    st->value = value;
    if (sink_)
        sink_->deliver_notify(dil::bt::uuid(service), dil::bt::uuid(characteristic), value);
}

bool Peripheral::is_subscribed(const std::string& service, const std::string& characteristic) const
{
    const CharState* st = find_state(service, characteristic);
    return st && st->subscribed;
}

void Peripheral::disconnect_now(const std::string& why)
{
    if (!sink_)
        return;
    ConnectionSink* s = sink_;
    sink_             = nullptr; // the link is gone from here on; force_close()'s own async
                                  // on_closed callback is the last thing it does
    s->force_close(why);
}

bool Peripheral::find_characteristic(const std::string& service, const std::string& characteristic,
                                     int* properties_out) const
{
    const CharState* st = find_state(service, characteristic);
    if (!st)
        return false;
    if (properties_out)
        *properties_out = st->properties;
    return true;
}

std::string Peripheral::characteristic_value(const std::string& service, const std::string& characteristic,
                                              bool* found) const
{
    const CharState* st = find_state(service, characteristic);
    if (found)
        *found = st != nullptr;
    return st ? st->value : std::string();
}

void Peripheral::write_characteristic(const std::string& service, const std::string& characteristic,
                                      const std::string& value, bool with_response)
{
    CharState* st = find_state(service, characteristic);
    if (!st)
        return;
    st->value = value;
    WriteLogEntry e;
    e.service        = st->service;
    e.characteristic = st->characteristic;
    e.value          = value;
    e.with_response  = with_response;
    log_.push_back(std::move(e));
}

void Peripheral::set_subscribed(const std::string& service, const std::string& characteristic, bool on)
{
    if (CharState* st = find_state(service, characteristic))
        st->subscribed = on;
}

std::vector<std::string> Peripheral::advertised() const
{
    std::vector<std::string> out;
    if (!advertised_services.empty())
    {
        for (const std::string& u : advertised_services)
            out.push_back(dil::bt::uuid(u));
        return out;
    }
    for (const CharState& st : chars_)
        if (std::find(out.begin(), out.end(), st.service) == out.end())
            out.push_back(st.service);
    return out;
}

std::vector<Service> Peripheral::service_table() const
{
    std::vector<Service> out;
    for (const CharState& st : chars_)
    {
        Service* target = nullptr;
        for (Service& sv : out)
            if (sv.uuid == st.service)
            {
                target = &sv;
                break;
            }
        if (!target)
        {
            Service sv;
            sv.uuid = st.service;
            out.push_back(sv);
            target = &out.back();
        }
        Characteristic ch;
        ch.uuid       = st.characteristic;
        ch.properties = st.properties;
        target->characteristics.push_back(ch);
    }
    return out;
}

//-----------------------------------------------------------------------------
// The Gatt/Scan backend on top of it, and dil::bt's platform functions.
//-----------------------------------------------------------------------------

namespace {

class FakeGatt : public Gatt, public Peripheral::ConnectionSink, public std::enable_shared_from_this<FakeGatt>
{
public:
    std::string      addr;
    GattOptions      opts;
    GattEvents       ev;
    State            st = State::Connecting;
    std::vector<Service> svc_list;
    int              negotiated_mtu = 23;
    bool             ended          = false;
    Peripheral*      peer           = nullptr; // valid only while attached (until close()/peripheral gone)
    dil::TimerHandle connect_timer;

    State                       state() const override { return st; }
    const std::string&          address() const override { return addr; }
    const std::vector<Service>& services() const override { return svc_list; }
    int                         mtu() const override { return negotiated_mtu; }

    const Characteristic* find(const std::string& service, const std::string& characteristic) const override
    {
        const std::string s = dil::bt::uuid(service), c = dil::bt::uuid(characteristic);
        for (const Service& sv : svc_list)
            if (sv.uuid == s)
                for (const Characteristic& ch : sv.characteristics)
                    if (ch.uuid == c)
                        return &ch;
        return nullptr;
    }

    void finish(Done done, Result r)
    {
        if (!done)
            return;
        std::shared_ptr<FakeGatt> self = shared_from_this();
        dil::after(0, [self, done, r] {
            if (!self->ended)
                done(r);
        });
    }

    void read(const std::string& service, const std::string& characteristic, Done done) override
    {
        if (ended)
            return;
        Result      r;
        bool        found = false;
        std::string value = peer ? peer->characteristic_value(service, characteristic, &found) : std::string();
        if (!found)
            r.error = "no such characteristic";
        else
        {
            r.ok    = true;
            r.value = value;
        }
        finish(done, r);
    }

    void write(const std::string& service, const std::string& characteristic, const std::string& value,
              WriteType type, Done done) override
    {
        if (ended)
            return;
        Result r;
        int    properties = 0;
        if (!peer || !peer->find_characteristic(service, characteristic, &properties))
        {
            r.error = "no such characteristic";
            finish(done, r);
            return;
        }
        peer->write_characteristic(service, characteristic, value, type != WriteType::NoResponse);
        r.ok = true;
        finish(done, r);
    }

    void subscribe(const std::string& service, const std::string& characteristic, bool on, Done done) override
    {
        if (ended)
            return;
        Result r;
        int    properties = 0;
        if (!peer || !peer->find_characteristic(service, characteristic, &properties))
            r.error = "no such characteristic";
        else
        {
            peer->set_subscribed(service, characteristic, on);
            r.ok = true;
        }
        finish(done, r);
    }

    void request_mtu(int m, Done done) override
    {
        if (ended)
            return;
        negotiated_mtu = std::max(23, std::min(m, 517));
        Result r;
        r.ok     = true;
        r.number = negotiated_mtu;
        finish(done, r);
    }

    void read_rssi(Done done) override
    {
        Result r;
        r.ok     = true;
        r.number = peer ? peer->rssi : -60;
        finish(done, r);
    }

    void close() override
    {
        if (ended)
            return;
        ended = true;
        st    = State::Closed;
        connect_timer.cancel();
        if (peer)
        {
            peer->detach(this);
            peer = nullptr;
        }
    }

    // Peripheral::ConnectionSink
    void deliver_notify(const std::string& service, const std::string& characteristic,
                        const std::string& value) override
    {
        if (ended || !ev.on_notify)
            return;
        std::shared_ptr<FakeGatt> self = shared_from_this();
        auto                      cb   = ev.on_notify;
        dil::after(0, [self, cb, service, characteristic, value] {
            if (!self->ended)
                cb(service, characteristic, value);
        });
    }

    void force_close(const std::string& why) override
    {
        if (ended)
            return;
        ended = true;
        st    = State::Closed;
        connect_timer.cancel();
        peer = nullptr; // the peripheral is already dropping us; nothing left to detach() from
        std::shared_ptr<FakeGatt> self = shared_from_this();
        auto                      cb   = ev.on_closed;
        dil::after(0, [self, cb, why] {
            if (cb)
                cb(why);
        });
    }
};

class FakeScan : public Scan
{
public:
    bool             live = true;
    dil::TimerHandle stop_timer;
    std::function<void(const std::string&)> on_stopped;

    bool running() const override { return live; }
    void stop() override
    {
        live = false;
        stop_timer.cancel();
    }

    // Ends it from the radio's side: on_stopped(why) on the next frame.
    void end(const std::string& why)
    {
        if (!live)
            return;
        live = false;
        stop_timer.cancel();
        auto cb = on_stopped;
        dil::after(0, [cb, why] {
            if (cb)
                cb(why);
        });
    }
};

// The scripted radio (set_power() and friends).
struct Radio
{
    Power                      power           = Power::On;
    bool                       power_on_answer = true;
    bool                       access          = true;
    bool                       access_answer   = true;
    std::function<void(Power)> listener;

    // Live scans and connections, so switching the adapter off can end them.
    std::vector<std::weak_ptr<FakeScan>> scans;
    std::vector<std::weak_ptr<FakeGatt>> gatts;
};

Radio& radio()
{
    static Radio r;
    return r;
}

// Why a scan or connect cannot start now; "" when it can.
std::string refusal()
{
    if (!radio().access)
        return "no permission";
    if (radio().power != Power::On)
        return "bluetooth is off";
    return {};
}

template <typename T> void prune(std::vector<std::weak_ptr<T>>& v)
{
    v.erase(std::remove_if(v.begin(), v.end(), [](const std::weak_ptr<T>& w) { return w.expired(); }), v.end());
}

void announce_power()
{
    const Power p  = radio().power;
    auto        cb = radio().listener;
    if (cb)
        dil::after(0, [cb, p] { cb(p); });
}

} // namespace

void set_power(Power p)
{
    if (radio().power == p)
        return;
    radio().power = p;
    if (p == Power::Off || p == Power::TurningOff || p == Power::Unsupported)
    {
        // Copies: ending one may drop the last reference to another.
        auto scans = radio().scans;
        auto gatts = radio().gatts;
        for (auto& w : scans)
            if (auto s = w.lock())
                s->end("bluetooth is off");
        for (auto& w : gatts)
            if (auto g = w.lock())
            {
                if (g->peer)
                    g->peer->detach(g.get());
                g->force_close("bluetooth is off");
            }
        prune(radio().scans);
        prune(radio().gatts);
    }
    announce_power();
}

void set_power_on_answer(bool allow) { radio().power_on_answer = allow; }
void set_access(bool granted) { radio().access = granted; }
void set_access_answer(bool grant) { radio().access_answer = grant; }

void reset_radio()
{
    Radio& r          = radio();
    r.power_on_answer = true;
    r.access          = true;
    r.access_answer   = true;
    if (r.power != Power::On)
        set_power(Power::On);
}

} // namespace fake

//-----------------------------------------------------------------------------
// dil::bt's own platform functions (see dil_bt.h): by default the fake stands
// in for a powered-on, always-permitted radio, so Link's/an app's own
// permission and power checks fall straight through to the scan/connect
// paths under test; fake::set_power()/set_access() script the other paths.
//-----------------------------------------------------------------------------

Power power() { return fake::radio().power; }
void  on_power_changed(std::function<void(Power)> fn) { fake::radio().listener = std::move(fn); }

bool request_power_on()
{
    fake::Radio& r = fake::radio();
    if (r.power == Power::Unsupported)
        return false;
    if (r.power == Power::Off && r.power_on_answer)
    {
        // TurningOn now (heard on the next frame), On a frame after that.
        dil::after(0, [] {
            if (fake::radio().power != Power::Off)
                return;
            fake::set_power(Power::TurningOn);
            dil::after(1, [] {
                if (fake::radio().power == Power::TurningOn)
                    fake::set_power(Power::On);
            });
        });
    }
    return true;
}

// Android 12's pair, so a screen that lists what it is asking for has
// something to show.
std::vector<std::string> access_permissions()
{
    return { "android.permission.BLUETOOTH_SCAN", "android.permission.BLUETOOTH_CONNECT" };
}
bool has_access() { return fake::radio().access; }

void request_access(std::function<void(bool)> done)
{
    if (fake::radio().access_answer)
        fake::radio().access = true;
    const bool granted = fake::radio().access;
    if (done)
        dil::after(0, [done, granted] { done(granted); });
}

bool scan_needs_location_on() { return false; }

std::vector<Device> paired() { return {}; }

std::shared_ptr<Scan> Scan::start(const ScanOptions& options, std::function<void(const Advert&)> on_found,
                                  std::function<void(const std::string&)> on_stopped)
{
    auto s        = std::make_shared<fake::FakeScan>();
    s->on_stopped = on_stopped;

    // The adapter off, or no permission: it fails on the next frame, as the
    // real backends do.
    const std::string refused = fake::refusal();
    if (!refused.empty())
    {
        s->end(refused);
        return s;
    }
    fake::prune(fake::radio().scans);
    fake::radio().scans.push_back(s);

    // Only devices advertising one of these (empty: every device).
    std::vector<std::string> wanted;
    for (const std::string& u : options.services)
        wanted.push_back(dil::bt::uuid(u));
    auto passes = [wanted](const fake::Peripheral& p) {
        if (wanted.empty())
            return true;
        for (const std::string& u : p.advertised())
            if (std::find(wanted.begin(), wanted.end(), u) != wanted.end())
                return true;
        return false;
    };

    // One synthetic sweep: every currently-advertising Peripheral is "seen"
    // once, a few milliseconds apart (so a caller that stops on its first
    // match does not see the rest), then the scan ends on schedule. A device
    // added after the sweep started is not retroactively seen -- Link (F14)
    // never needs that, and a test wanting it starts a fresh scan.
    std::vector<std::string> addresses;
    for (fake::Peripheral* p : fake::registry())
        if (p->advertising && passes(*p))
            addresses.push_back(p->address);

    std::weak_ptr<fake::FakeScan> w = s;
    for (size_t i = 0; i < addresses.size(); ++i)
    {
        dil::after(int(i) * 5 + 1, [w, address = addresses[i], on_found, passes] {
            auto p = w.lock();
            if (!p || !p->live)
                return;
            fake::Peripheral* peer = fake::find_peripheral(address);
            if (!peer || !peer->advertising || !passes(*peer))
                return;
            Advert a;
            a.address     = peer->address;
            a.name        = peer->name;
            a.rssi        = peer->rssi;
            a.connectable = peer->connectable;
            a.services    = peer->advertised();
            if (on_found)
                on_found(a);
        });
    }

    const int duration = options.duration_ms > 0 ? options.duration_ms : 15000;
    s->stop_timer       = dil::after(duration, [w, on_stopped] {
        auto p = w.lock();
        if (!p || !p->live)
            return;
        p->live = false;
        if (on_stopped)
            on_stopped("");
    });
    return s;
}

std::shared_ptr<Discovery> Discovery::start(std::function<void(const Device&)>,
                                            std::function<void(const std::string&)> on_finished)
{
    // Classic discovery is not exercised by anything this fake backs (BLE
    // only) -- "unsupported", the same answer dil_bt_none.cpp gives.
    class NoDiscovery : public Discovery
    {
    public:
        bool live = true;
        bool running() const override { return live; }
        void stop() override { live = false; }
    };
    auto                       d = std::make_shared<NoDiscovery>();
    std::weak_ptr<NoDiscovery> w = d;
    dil::after(0, [w, on_finished] {
        auto p = w.lock();
        if (!p || !p->live)
            return;
        p->live = false;
        if (on_finished)
            on_finished("unsupported");
    });
    return d;
}

std::shared_ptr<Gatt> Gatt::connect(const std::string& address, const GattOptions& options, GattEvents events)
{
    auto g  = std::make_shared<fake::FakeGatt>();
    g->addr = address;
    g->opts = options;
    g->ev   = std::move(events);

    fake::prune(fake::radio().gatts);
    fake::radio().gatts.push_back(g);

    fake::Peripheral* peer = fake::find_peripheral(address);

    const int                delay = peer ? std::max(0, peer->connect_delay_ms) : 0;
    std::weak_ptr<fake::FakeGatt> w = g;
    g->connect_timer                = dil::after(delay, [w, address] {
        auto self = w.lock();
        if (!self || self->ended)
            return;
        const std::string refused = fake::refusal();
        if (!refused.empty())
        {
            self->force_close(refused);
            return;
        }
        fake::Peripheral* p = fake::find_peripheral(address);
        if (!p || !p->connectable || p->fail_next_connect)
        {
            if (p)
                p->fail_next_connect = false;
            self->force_close(p ? "connection failed" : "no such device");
            return;
        }
        p->attach(self.get());
        self->peer           = p;
        self->negotiated_mtu = self->opts.mtu > 0 ? std::max(23, std::min(self->opts.mtu, 517)) : p->mtu;
        self->svc_list       = p->service_table();
        self->st             = State::Connected;
        if (self->ev.on_ready)
            self->ev.on_ready();
    });
    return g;
}

std::shared_ptr<Rfcomm> Rfcomm::connect(const std::string&, const RfcommOptions&, StreamEvents events)
{
    // Classic RFCOMM is not part of what this fake models -- "unsupported".
    class NoRfcomm : public Rfcomm
    {
    public:
        State state() const override { return State::Closed; }
        bool  send(const std::string&) override { return false; }
        void  close() override {}
    };
    auto r = std::make_shared<NoRfcomm>();
    if (events.on_closed)
        dil::after(0, [cb = events.on_closed] { cb("unsupported"); });
    return r;
}

} // namespace bt
} // namespace dil
