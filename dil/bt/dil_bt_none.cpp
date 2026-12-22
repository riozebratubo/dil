// dil::bt where there is no Bluetooth backend -- the desktop preview. See
// dil_bt.h: power() says Unsupported, and everything started fails on the
// next frame with "unsupported", so an app that uses Bluetooth still builds
// and runs.

#include "dil/bt/dil_bt.h"
#include "dil/runtime/dil_after.h"

namespace dil {
namespace bt {

namespace {

const char kUnsupported[] = "unsupported";

class NoScan : public Scan
{
public:
    bool live = true;
    bool running() const override { return live; }
    void stop() override { live = false; }
};

class NoDiscovery : public Discovery
{
public:
    bool live = true;
    bool running() const override { return live; }
    void stop() override { live = false; }
};

class NoGatt : public Gatt
{
public:
    std::string          addr;
    std::vector<Service> none;
    bool                 closed = false;

    State                       state() const override { return State::Closed; }
    const std::string&          address() const override { return addr; }
    const std::vector<Service>& services() const override { return none; }
    int                         mtu() const override { return 23; }
    const Characteristic*       find(const std::string&, const std::string&) const override { return nullptr; }

    void fail(Done done)
    {
        if (!done)
            return;
        std::weak_ptr<bool> alive = token;
        dil::after(0, [done, alive] {
            if (alive.lock())
            {
                Result r;
                r.error = kUnsupported;
                done(r);
            }
        });
    }
    void read(const std::string&, const std::string&, Done done) override { fail(done); }
    void write(const std::string&, const std::string&, const std::string&, WriteType, Done done) override
    {
        fail(done);
    }
    void subscribe(const std::string&, const std::string&, bool, Done done) override { fail(done); }
    void request_mtu(int, Done done) override { fail(done); }
    void read_rssi(Done done) override { fail(done); }
    void close() override { token.reset(); }

    std::shared_ptr<bool> token = std::make_shared<bool>(true);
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

Power power() { return Power::Unsupported; }
void  on_power_changed(std::function<void(Power)>) {}
bool  request_power_on() { return false; }

std::vector<std::string> access_permissions() { return {}; }
bool                     has_access() { return true; }

void request_access(std::function<void(bool)> done)
{
    if (done)
        dil::after(0, [done] { done(true); });
}

bool scan_needs_location_on() { return false; }

std::vector<Device> paired() { return {}; }

std::shared_ptr<Scan> Scan::start(const ScanOptions&, std::function<void(const Advert&)>,
                                  std::function<void(const std::string&)> on_stopped)
{
    auto s = std::make_shared<NoScan>();
    std::weak_ptr<NoScan> w = s;
    dil::after(0, [w, on_stopped] {
        auto p = w.lock();
        if (!p || !p->live)
            return;
        p->live = false;
        if (on_stopped)
            on_stopped(kUnsupported);
    });
    return s;
}

std::shared_ptr<Discovery> Discovery::start(std::function<void(const Device&)>,
                                            std::function<void(const std::string&)> on_finished)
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

std::shared_ptr<Gatt> Gatt::connect(const std::string& address, const GattOptions&, GattEvents events)
{
    auto g  = std::make_shared<NoGatt>();
    g->addr = address;
    std::weak_ptr<bool> alive = g->token;
    auto on_closed = events.on_closed;
    dil::after(0, [alive, on_closed] {
        if (alive.lock() && on_closed)
            on_closed(kUnsupported);
    });
    return g;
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

} // namespace bt
} // namespace dil
