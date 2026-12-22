#include "pulse_link.h"

#include <stdlib.h>

namespace pulse {

using namespace dil::bt;

namespace {

// Android and Linux hand back "AA:BB:...", a Mac its own identifier in upper
// case; what was saved may have been typed or come from elsewhere, so compare
// without the case.
bool same_address(const std::string& a, const std::string& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        char x = a[i], y = b[i];
        if (x >= 'a' && x <= 'z') x = char(x - 'a' + 'A');
        if (y >= 'a' && y <= 'z') y = char(y - 'a' + 'A');
        if (x != y)
            return false;
    }
    return true;
}

bool contains(const std::string& s, const char* what) { return s.find(what) != std::string::npos; }

} // namespace

const char* phase_name(Phase p)
{
    switch (p)
    {
    case Phase::Off:        return "bluetooth off";
    case Phase::NoAccess:   return "no permission";
    case Phase::Idle:       return "not connected";
    case Phase::Connecting: return "connecting";
    case Phase::Connected:  return "connected";
    case Phase::Waiting:    return "waiting to retry";
    }
    return "";
}

PulseLink::PulseLink(DeviceStore& store, PulseEvents events) : store_(store), ev_(std::move(events)) {}

PulseLink::~PulseLink() { stop(); }

int PulseLink::backoff_ms(int failures)
{
    static const int kSteps[] = { 1000, 2000, 5000, 10000, 30000 };
    const int        last     = (int)(sizeof kSteps / sizeof kSteps[0]) - 1;
    return kSteps[failures < 0 ? 0 : failures > last ? last : failures];
}

//-----------------------------------------------------------------------------
// Starting, stopping, the adapter
//-----------------------------------------------------------------------------

void PulseLink::start()
{
    running_ = true;
    saved_   = store_.load();
    error_.clear();
    failures_ = 0;
    // Access before power: on a Mac the adapter reads "off" until the person
    // has answered the permission prompt, which request_access() is what shows.
    const Power p = power();
    if (p == Power::Unsupported)
        set_phase(Phase::Off);
    else if (!has_access())
        set_phase(Phase::NoAccess);
    else if (p != Power::On)
        set_phase(Phase::Off);
    else if (!saved_.empty())
        open(saved_.address, false);   // no scan first: a known address connects directly
    else
        set_phase(Phase::Idle);
}

void PulseLink::stop()
{
    running_ = false;
    retry_timer_.cancel();
    stop_scan();
    close_gatt();
    phase_ = Phase::Idle;
}

void PulseLink::power_changed(Power p)
{
    if (!running_)
        return;
    if (p == Power::On && phase_ == Phase::Off)
        start();   // the adapter is back: carry on where we were
    else if (p == Power::Off || p == Power::Unsupported)
    {
        // Every link and scan ends by itself (on_closed / on_stopped with a
        // reason); closing them here first keeps those from scheduling retries.
        retry_timer_.cancel();
        stop_scan();
        close_gatt();
        set_phase(Phase::Off);
    }
}

//-----------------------------------------------------------------------------
// Scanning: the list the person picks from
//-----------------------------------------------------------------------------

void PulseLink::scan()
{
    stop_scan();
    found_.clear();
    error_.clear();

    ScanOptions o;
    o.services    = { kHeartRateService };   // straps only; also what Android allows with the screen off
    o.duration_ms = 20000;                    // one long scan beats several short ones (the 5-in-30-s throttle)
    o.every_advert = true;                    // the list shows each strap's signal as it moves
    scan_for_saved_ = false;
    scan_ = Scan::start(
        o,
        [this](const Advert& a) {
            // Bound to one strap: the others are not even shown.
            if (saved_.bound && !same_address(a.address, saved_.address))
                return;
            for (Found& f : found_)
                if (same_address(f.address, a.address))
                {
                    // The same strap again, many times a second: only say so
                    // when something the list shows really moved.
                    const bool named = f.name.empty() && !a.name.empty();
                    if (!named && abs(f.rssi - a.rssi) < 4)
                        return;
                    if (named)
                        f.name = a.name;
                    f.rssi = a.rssi;
                    changed();
                    return;
                }
            Found f;
            f.address = a.address;
            f.name    = a.name;
            f.rssi    = a.rssi;
            f.saved   = same_address(a.address, saved_.address);
            found_.push_back(f);
            changed();
        },
        [this](const std::string& why) {
            scan_.reset();
            if (!why.empty())
                error_ = "scan: " + why;
            changed();
        });
    changed();
}

void PulseLink::stop_scan()
{
    if (!scan_)
        return;
    scan_->stop();   // no callback of it runs again
    scan_.reset();
    scan_for_saved_ = false;
    changed();
}

// The fallback when a direct connect keeps failing: listen for the saved strap
// (filtered to Heart Rate, so it is cheap) and connect the moment it is heard.
// It is also the only way back on a Mac that has forgotten the identifier.
void PulseLink::scan_for_saved()
{
    stop_scan();
    ScanOptions o;
    o.services      = { kHeartRateService };
    o.duration_ms   = 15000;
    scan_for_saved_ = true;
    scan_ = Scan::start(
        o,
        [this](const Advert& a) {
            if (!same_address(a.address, saved_.address))
                return;
            const std::string address = a.address;   // stop() below frees the advert's scan
            stop_scan();
            open(address, false);
        },
        [this](const std::string& why) {
            scan_.reset();
            scan_for_saved_ = false;
            if (!why.empty())
                error_ = "scan: " + why;
            schedule_retry();   // not heard this time either
        });
    changed();
}

//-----------------------------------------------------------------------------
// Connecting
//-----------------------------------------------------------------------------

void PulseLink::connect(const std::string& address)
{
    if (saved_.bound && !same_address(address, saved_.address))
    {
        error_ = "bound to " + (saved_.name.empty() ? saved_.address : saved_.name) + ": unbind it first";
        changed();
        return;
    }
    stop_scan();
    retry_timer_.cancel();
    failures_ = 0;
    open(address, true);
}

std::string PulseLink::name_of(const std::string& address) const
{
    for (const Found& f : found_)
        if (same_address(f.address, address) && !f.name.empty())
            return f.name;
    return same_address(address, saved_.address) ? saved_.name : std::string();
}

void PulseLink::open(const std::string& address, bool picked)
{
    close_gatt();
    const int attempt = ++attempt_;
    was_up_  = false;
    picked_  = picked;
    address_ = address;
    name_    = name_of(address);

    GattOptions o;
    o.connect_timeout_ms = 15000;   // a strap out of range fails here, not never
    // o.mtu stays 0: a Heart Rate notification fits the default 20 bytes.

    GattEvents ev;
    ev.on_ready  = [this, attempt] { on_ready(attempt); };
    ev.on_notify = [this, attempt](const std::string& svc, const std::string& chr, const std::string& value) {
        if (attempt != attempt_)
            return;
        // What dil::bt hands back is the full lower-case UUID; uuid() makes
        // the short ones the same shape.
        if (chr == uuid(kMeasurement))
        {
            const HeartRate hr = parse_heart_rate(value);
            if (hr.ok && ev_.on_heart_rate)
                ev_.on_heart_rate(hr);
        }
        else if (chr == uuid(kBatteryLevel) && !value.empty() && ev_.on_battery)
            ev_.on_battery((unsigned char)value[0]);
        (void)svc;
    };
    ev.on_closed = [this, attempt](const std::string& why) { on_closed(attempt, why); };

    set_phase(Phase::Connecting);
    gatt_ = Gatt::connect(address, o, std::move(ev));
}

void PulseLink::on_ready(int attempt)
{
    if (attempt != attempt_ || !gatt_)
        return;

    // Is it what we want? A device that connects is not necessarily a strap.
    if (!gatt_->find(kHeartRateService, kMeasurement))
    {
        close_gatt();
        error_ = "that device is not a heart-rate monitor";
        if (picked_)
            set_phase(Phase::Idle);
        else
            schedule_retry();
        return;
    }
    // Bound: the identity check belongs here too, not only in the list.
    if (saved_.bound && !same_address(gatt_->address(), saved_.address))
    {
        close_gatt();
        error_ = "not the bound strap";
        set_phase(Phase::Idle);
        return;
    }

    // Operations queue, so these may be asked all at once.
    gatt_->subscribe(kHeartRateService, kMeasurement, true, [this, attempt](const Result& r) {
        if (attempt != attempt_ || r.ok)
            return;
        // Connected but deaf is worse than disconnected: give it up and retry.
        error_ = "subscribe: " + r.error;
        close_gatt();
        schedule_retry();
    });
    if (gatt_->find(kHeartRateService, kBodyLocation))
        gatt_->read(kHeartRateService, kBodyLocation, [this, attempt](const Result& r) {
            if (attempt == attempt_ && r.ok && !r.value.empty() && ev_.on_location)
                ev_.on_location(body_location_name((unsigned char)r.value[0]));
        });
    if (const Characteristic* battery = gatt_->find(kBatteryService, kBatteryLevel))
    {
        read_battery();
        if (battery->has(kNotify))
            gatt_->subscribe(kBatteryService, kBatteryLevel, true, [](const Result&) {});
    }
    // A strap that advertised no name, or one connected straight from its
    // address with nothing remembered: ask the device itself (GAP Device Name).
    if (name_.empty() && gatt_->find(kGapService, kGapDeviceName))
        gatt_->read(kGapService, kGapDeviceName, [this, attempt](const Result& r) {
            if (attempt != attempt_ || !r.ok || r.value.empty())
                return;
            name_ = r.value;
            remember(address_, name_);
            changed();
        });
    if (gatt_->find(kDeviceInfoService, kManufacturerName))
        gatt_->read(kDeviceInfoService, kManufacturerName, [this, attempt](const Result& r) {
            if (attempt == attempt_ && r.ok && ev_.on_maker)
                ev_.on_maker(r.value);
        });

    was_up_   = true;
    failures_ = 0;
    error_.clear();
    remember(gatt_->address(), name_);
    set_phase(Phase::Connected);
}

void PulseLink::on_closed(int attempt, const std::string& why)
{
    if (attempt != attempt_)
        return;
    gatt_.reset();
    if (was_up_)
        error_ = why.empty() ? "the strap disconnected" : "lost: " + why;
    else
        error_ = "could not connect: " + (why.empty() ? std::string("no answer") : why);

    // The person picked a strap and it never came up: tell them, do not insist.
    if (picked_ && !was_up_)
    {
        set_phase(Phase::Idle);
        return;
    }
    schedule_retry();
}

void PulseLink::schedule_retry()
{
    if (!running_ || phase_ == Phase::Off)
        return;
    if (saved_.empty())
    {
        set_phase(Phase::Idle);
        return;
    }
    const int wait = backoff_ms(failures_);
    ++failures_;
    retry_timer_.cancel();
    retry_timer_ = dil::after(wait, [this] { retry(); });
    set_phase(Phase::Waiting);
}

// Two straight connects to the saved address, then a scan for it every third
// try -- and at once when the platform no longer knows the address at all.
void PulseLink::retry()
{
    if (!running_ || saved_.empty())
        return;
    if (power() != Power::On)
    {
        set_phase(Phase::Off);
        return;
    }
    if (failures_ % 3 == 0 || contains(error_, "unknown device"))
        scan_for_saved();
    else
        open(saved_.address, false);
}

void PulseLink::retry_now()
{
    if (phase_ != Phase::Waiting)
        return;
    retry_timer_.cancel();
    retry();
}

//-----------------------------------------------------------------------------
// The person's other actions
//-----------------------------------------------------------------------------

void PulseLink::disconnect()
{
    retry_timer_.cancel();
    if (scan_for_saved_)
        stop_scan();
    close_gatt();
    error_.clear();
    set_phase(Phase::Idle);
}

void PulseLink::forget()
{
    disconnect();
    saved_ = SavedDevice();
    store_.save(saved_);
    for (Found& f : found_)
        f.saved = false;
    changed();
}

void PulseLink::set_bound(bool on)
{
    if (saved_.empty() || saved_.bound == on)
        return;
    saved_.bound = on;
    store_.save(saved_);
    if (on)
    {
        std::vector<Found> keep;
        for (const Found& f : found_)
            if (f.saved)
                keep.push_back(f);
        found_.swap(keep);
    }
    changed();
}

void PulseLink::reset_energy()
{
    if (phase_ != Phase::Connected || !gatt_)
        return;
    if (!gatt_->find(kHeartRateService, kControlPoint))
    {
        error_ = "this strap has no control point";
        changed();
        return;
    }
    const int attempt = attempt_;
    gatt_->write(kHeartRateService, kControlPoint, std::string("\x01", 1), WriteType::WithResponse,
                 [this, attempt](const Result& r) {
                     if (attempt != attempt_)
                         return;
                     error_ = r.ok ? std::string() : "reset: " + r.error;
                     changed();
                 });
}

void PulseLink::read_battery()
{
    if (!gatt_ || !gatt_->find(kBatteryService, kBatteryLevel))
        return;
    const int attempt = attempt_;
    gatt_->read(kBatteryService, kBatteryLevel, [this, attempt](const Result& r) {
        if (attempt == attempt_ && r.ok && !r.value.empty() && ev_.on_battery)
            ev_.on_battery((unsigned char)r.value[0]);
    });
}

//-----------------------------------------------------------------------------
// Little things
//-----------------------------------------------------------------------------

void PulseLink::close_gatt()
{
    if (!gatt_)
        return;
    ++attempt_;      // whatever of the old one is still in flight is now stale
    gatt_->close();  // and no callback of it runs again anyway
    gatt_.reset();
}

void PulseLink::remember(const std::string& address, const std::string& name)
{
    const bool same = same_address(address, saved_.address);
    saved_.address  = address;
    if (!name.empty())
        saved_.name = name;
    else if (!same)
        saved_.name.clear();
    if (!same)
        saved_.bound = false;   // binding is to one strap; a new one starts unbound
    store_.save(saved_);
    for (Found& f : found_)
        f.saved = same_address(f.address, address);
}

void PulseLink::set_phase(Phase p)
{
    phase_ = p;
    changed();
}

void PulseLink::changed()
{
    if (ev_.on_changed)
        ev_.on_changed();
}

} // namespace pulse
