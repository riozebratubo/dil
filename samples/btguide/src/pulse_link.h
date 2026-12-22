#pragma once

// PulseLink: everything Pulse does over Bluetooth, in plain C++.
//
// It knows dil::bt and the Heart Rate profile (hr_protocol.h); it does not
// know the screen. What it learns goes out through PulseEvents, and the
// bridge (pulse_bridge.cpp) copies it into the `Ble` global the .dil reads.
// That split is what lets tests/tst_pulse_link.cpp run all of it against
// dil::bt::fake with no screen at all (docs/BLUETOOTH.md, "Testing").
//
// Threads: the frame thread's, every call and every event -- dil::bt's rule.

#include "hr_protocol.h"

#include "dil/bt/dil_bt.h"
#include "dil/runtime/dil_after.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace pulse {

enum class Phase
{
    Off,          // the adapter is off, or there is no Bluetooth here
    NoAccess,     // the permissions are missing
    Idle,         // nothing to do: no remembered strap, or the person disconnected
    Connecting,
    Connected,    // subscribed; beats arrive
    Waiting,      // lost or failed; a retry is scheduled
};

const char* phase_name(Phase p);

// The strap Pulse remembers between runs.
struct SavedDevice
{
    std::string address;      // a MAC address, or a Mac's per-host identifier
    std::string name;
    bool        bound = false;   // "only this strap": others are not listed and cannot connect

    bool empty() const { return address.empty(); }
};

// Where SavedDevice lives. An interface so a test hands in one in memory; the
// app's is dil::settings (settings_store()).
class DeviceStore
{
public:
    virtual ~DeviceStore() {}
    virtual SavedDevice load()                       = 0;
    virtual void        save(const SavedDevice& d)   = 0;
};

DeviceStore& settings_store();   // device_store.cpp

// One strap a scan heard.
struct Found
{
    std::string address;
    std::string name;
    int         rssi  = 0;
    bool        saved = false;   // the remembered one
};

struct PulseEvents
{
    std::function<void()>                   on_changed;     // phase, device, list or error moved
    std::function<void(const HeartRate&)>   on_heart_rate;
    std::function<void(int percent)>        on_battery;
    std::function<void(const std::string&)> on_location;    // "chest", ...
    std::function<void(const std::string&)> on_maker;       // Device Information's manufacturer name
};

class PulseLink
{
public:
    PulseLink(DeviceStore& store, PulseEvents events);
    ~PulseLink();

    // Reads the remembered strap and connects to it, when there is one. Call
    // once access is granted and whenever the adapter comes back on.
    void start();
    // Closes everything; nothing fires again until start().
    void stop();

    // The adapter moved (dil::bt::on_power_changed).
    void power_changed(dil::bt::Power p);

    // The person's actions.
    void scan();
    void stop_scan();
    void connect(const std::string& address);   // from the list: it becomes the remembered strap
    void disconnect();                          // and stay disconnected
    void forget();                              // drop the remembered strap
    void set_bound(bool on);
    void reset_energy();                        // a write to the control point
    void read_battery();                        // a read
    void retry_now();                           // skip the back-off (the app came to the front)

    Phase                     phase() const { return phase_; }
    bool                      scanning() const { return scan_ && !scan_for_saved_; }   // the person's list scan
    const std::string&        device_address() const { return address_; }
    const std::string&        device_name() const { return name_; }
    const SavedDevice&        saved() const { return saved_; }
    const std::vector<Found>& found() const { return found_; }
    const std::string&        last_error() const { return error_; }
    int                       attempts() const { return failures_; }

    // How long the next retry waits: 1, 2, 5, 10, then 30 seconds.
    static int backoff_ms(int failures);

private:
    void set_phase(Phase p);
    void changed();
    void open(const std::string& address, bool picked);
    void on_ready(int attempt);
    void on_closed(int attempt, const std::string& why);
    void schedule_retry();
    void retry();
    void scan_for_saved();
    void close_gatt();
    void remember(const std::string& address, const std::string& name);
    std::string name_of(const std::string& address) const;

    DeviceStore&                   store_;
    PulseEvents                    ev_;
    SavedDevice                    saved_;
    Phase                          phase_ = Phase::Idle;
    bool                           running_ = false;

    std::shared_ptr<dil::bt::Scan> scan_;
    bool                           scan_for_saved_ = false;   // a scan only looking for saved_.address
    std::vector<Found>             found_;

    std::shared_ptr<dil::bt::Gatt> gatt_;
    int                            attempt_ = 0;     // a callback of an older attempt is ignored
    bool                           was_up_  = false; // this attempt reached Connected
    bool                           picked_  = false; // this attempt is the person's, not a retry
    std::string                    address_, name_;

    int                            failures_ = 0;    // in a row, for the back-off
    dil::TimerHandle               retry_timer_;
    std::string                    error_;
};

} // namespace pulse
