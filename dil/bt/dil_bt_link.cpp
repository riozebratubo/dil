// dil::bt::Link's implementation. See dil_bt_link.h for the state machine.

#include "dil_bt_link.h"

#include "dil/runtime/dil_after.h"

namespace dil {
namespace bt {

namespace {

bool starts_with_ci(const std::string& s, const std::string& prefix)
{
    if (prefix.empty())
        return true;
    if (s.size() < prefix.size())
        return false;
    for (size_t i = 0; i < prefix.size(); ++i)
    {
        char a = s[i], b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = char(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = char(b - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}

class LinkImpl final : public Link
{
public:
    LinkImpl(const LinkConfig& config, LinkEvents events) : config_(config), events_(std::move(events)) {}

    ~LinkImpl() override { stop(); }

    void start() override
    {
        if (running_)
            return;
        running_ = true;
        if (selector_open_)
            selector_scan();
        else
            idle();
    }

    void stop() override
    {
        running_ = false;
        retry_timer_.cancel();
        stop_scan();
        close_gatt();
        connected_ = false;
    }

    void set_remembered(const std::string& address) override
    {
        if (address != remembered_)
        {
            remembered_failures_ = 0;
            remembered_rejected_ = false;
        }
        remembered_ = address;
    }
    std::string remembered() const override { return remembered_; }

    void set_name_prefix(const std::string& prefix) override { config_.name_prefix = prefix; }
    void set_scan_duration_ms(int ms) override { config_.scan_duration_ms = ms > 0 ? ms : config_.scan_duration_ms; }
    void set_services(const std::vector<std::string>& services) override { config_.services = services; }

    void open_selector() override
    {
        if (selector_open_)
            return;
        selector_open_ = true;
        discovered_.clear();
        if (events_.on_discovered_changed)
            events_.on_discovered_changed();

        // A clean slate: drop any connection or attempt in progress -- as
        // BluetoothManager::startDeviceScan() does the same, on the reasoning
        // that a selector open to pick a *different* device should not stay
        // parked on whatever the auto-connect loop found first.
        retry_timer_.cancel();
        stop_scan();
        const bool was_connected = connected_;
        close_gatt();
        connected_ = false;
        if (was_connected && events_.on_disconnected)
            events_.on_disconnected("selector opened");

        if (running_)
            selector_scan();
    }

    void close_selector() override
    {
        if (!selector_open_)
            return;
        selector_open_ = false;
        stop_scan();
        if (running_)
            idle();
    }

    void connect_now(const std::string& address) override
    {
        selector_open_ = false;
        retry_timer_.cancel();
        stop_scan();
        // A connection that is up goes first, and says so, as open_selector()
        // has it: try_connect() closed it quietly and left connected_ true,
        // so connected() and gatt() spoke for the attempt, and an attempt
        // that failed was reported as that connection being lost
        // (review 2026-11-06b).
        const bool was_connected = connected_;
        close_gatt();
        connected_ = false;
        if (was_connected && events_.on_disconnected)
            events_.on_disconnected("connecting to another device");
        try_connect(address);
    }

    bool                   connected() const override { return connected_; }
    bool                   scanning() const override { return scanning_; }
    std::string            device_name() const override { return device_name_; }
    std::string            device_address() const override { return device_address_; }
    std::vector<Device>    discovered() const override { return discovered_; }
    std::shared_ptr<Gatt>  gatt() const override { return connected_ ? gatt_ : nullptr; }

    void set_device_name(const std::string& name) override
    {
        if (connected_ && !name.empty())
            device_name_ = name;
    }

private:
    void set_scanning(bool v)
    {
        if (scanning_ == v)
            return;
        scanning_ = v;
        if (events_.on_scanning_changed)
            events_.on_scanning_changed();
    }

    void stop_scan()
    {
        if (scan_)
        {
            scan_->stop();
            scan_.reset();
        }
        set_scanning(false);
    }

    void close_gatt()
    {
        if (gatt_)
        {
            gatt_->close();
            gatt_.reset();
        }
    }

    void schedule_retry()
    {
        retry_timer_.cancel();
        retry_timer_ = dil::after(config_.retry_delay_ms, [this] {
            if (running_ && !selector_open_ && !connected_)
                idle();
        });
    }

    // The normal (non-selector) idle loop: prefer the remembered device,
    // otherwise scan for a name-prefix candidate. After
    // remembered_attempts failures in a row on the remembered address, one
    // round is a scan instead (which takes the remembered address too,
    // whatever its name); the round after that tries the address again.
    void idle()
    {
        if (!running_ || connected_ || selector_open_)
            return;
        if (!remembered_.empty())
        {
            const int limit = config_.remembered_attempts;
            if (limit <= 0 || remembered_failures_ < limit)
            {
                try_connect(remembered_);
                return;
            }
            remembered_failures_ = 0;
        }
        scan_for_prefix();
    }

    // Called once a lost connection's on_disconnected has run: the first
    // attempt goes now (on the next frame, outside Gatt's own callback), and
    // only a failure of that one waits retry_delay_ms.
    void reconnect_now()
    {
        retry_timer_.cancel();
        retry_timer_ = dil::after(0, [this] {
            if (running_ && !selector_open_ && !connected_)
                idle();
        });
    }

    void scan_for_prefix()
    {
        stop_scan();
        scan_matched_ = false;
        last_scan_address_.clear();
        last_scan_name_.clear();

        ScanOptions opts;
        opts.duration_ms = config_.scan_duration_ms;
        opts.services    = config_.services;
        scan_ = Scan::start(
            opts,
            [this](const Advert& a) {
                if (scan_matched_)
                    return;
                // The remembered address is a candidate whatever its name --
                // unless the last try already reached it and on_ready said
                // no: the bare address works then, and finding it again by
                // scanning would only repeat the rejection.
                const bool is_remembered = !remembered_.empty() && a.address == remembered_ && !remembered_rejected_;
                if (!is_remembered && !starts_with_ci(a.name, config_.name_prefix))
                    return;
                scan_matched_      = true;
                last_scan_address_ = a.address;
                last_scan_name_    = a.name;
                const std::string addr = a.address;
                stop_scan();
                try_connect(addr);
            },
            [this](const std::string&) {
                scan_.reset();
                set_scanning(false);
                if (!scan_matched_)
                    schedule_retry();
            });
        set_scanning(true);
    }

    void selector_scan()
    {
        stop_scan();
        ScanOptions opts;
        opts.duration_ms = config_.scan_duration_ms;
        // Every device this radio can see, not just ones with the right name
        // -- the selector lists everything, the same as
        // discoveryAgent (no name filter at the scan level); the service
        // filter only when the app asked for it there too.
        if (config_.selector_uses_services)
            opts.services = config_.services;
        scan_ = Scan::start(
            opts,
            [this](const Advert& a) {
                for (const Device& d : discovered_)
                    if (d.address == a.address)
                        return;
                Device d;
                d.address = a.address;
                d.name    = a.name;
                d.kind    = Kind::Le;
                d.rssi    = a.rssi;
                discovered_.push_back(d);
                if (events_.on_discovered_changed)
                    events_.on_discovered_changed();
            },
            [this](const std::string&) {
                scan_.reset();
                set_scanning(false);
                if (selector_open_ && running_)
                {
                    // A short pause before the next sweep -- Android's own
                    // scan-rate throttle (five in thirty seconds) is the
                    // reason this is not immediate.
                    retry_timer_.cancel();
                    retry_timer_ = dil::after(1000, [this] {
                        if (selector_open_ && running_)
                            selector_scan();
                    });
                }
            });
        set_scanning(true);
    }

    void try_connect(const std::string& address)
    {
        close_gatt();

        std::string name;
        for (const Device& d : discovered_)
            if (d.address == address) { name = d.name; break; }
        if (name.empty() && address == last_scan_address_)
            name = last_scan_name_;

        pending_address_ = address;
        pending_name_    = name;

        GattEvents ev;
        ev.on_notify = [this](const std::string& service, const std::string& characteristic,
                              const std::string& value) {
            if (events_.on_notify)
                events_.on_notify(service, characteristic, value);
        };
        ev.on_ready = [this] {
            if (!gatt_)
                return;
            const bool keep = events_.on_ready && events_.on_ready(gatt_);
            if (!keep)
            {
                close_gatt();
                note_failure(pending_address_);
                if (pending_address_ == remembered_)
                    remembered_rejected_ = true;
                schedule_retry();
                return;
            }
            device_address_ = pending_address_;
            device_name_    = pending_name_.empty() ? pending_address_ : pending_name_;
            connected_      = true;
            if (pending_address_ == remembered_)
            {
                remembered_failures_ = 0;
                remembered_rejected_ = false;
            }
        };
        ev.on_closed = [this](const std::string& why) {
            const bool was_connected = connected_;
            connected_ = false;
            gatt_.reset();
            if (was_connected)
            {
                if (events_.on_disconnected)
                    events_.on_disconnected(why);
                if (running_ && !selector_open_)
                    reconnect_now();
                return;
            }
            // Never got as far as on_ready: the attempt itself failed.
            const std::string address = pending_address_;
            note_failure(address);
            if (address == remembered_)
                remembered_rejected_ = false;
            if (events_.on_connect_failed)
                events_.on_connect_failed(address, why);
            if (running_ && !selector_open_)
                schedule_retry();
        };
        gatt_ = Gatt::connect(address, config_.gatt, std::move(ev));
    }

    // A failed or rejected attempt on the remembered address counts toward
    // the scan fallback; one on any other address does not.
    void note_failure(const std::string& address)
    {
        if (!remembered_.empty() && address == remembered_)
            ++remembered_failures_;
    }

    LinkConfig  config_;
    LinkEvents  events_;

    bool running_       = false;
    bool selector_open_ = false;
    bool scanning_      = false;
    bool connected_     = false;
    bool scan_matched_  = false;
    int  remembered_failures_ = 0;
    bool remembered_rejected_ = false;   // its last try connected, and on_ready said no

    std::string remembered_;
    std::string device_name_;
    std::string device_address_;
    std::string pending_address_;
    std::string pending_name_;
    std::string last_scan_address_;
    std::string last_scan_name_;

    std::vector<Device>   discovered_;
    std::shared_ptr<Scan> scan_;
    std::shared_ptr<Gatt> gatt_;
    dil::TimerHandle      retry_timer_;
};

} // namespace

std::shared_ptr<Link> Link::create(const LinkConfig& config, LinkEvents events)
{
    return std::make_shared<LinkImpl>(config, std::move(events));
}

} // namespace bt
} // namespace dil
