// dil::bt::fake -- a scriptable in-process BLE peripheral, standing in for
// the real radio so that code written against dil::bt (dil_bt.h,
// dil_bt_link.h) runs in a desktop dil::test suite, unchanged (an app's port
// F15; an app's controller-variant suites are the first user).
//
// dil_bt_fake.cpp is a whole alternative implementation of dil::bt's
// platform functions (Scan::start, Gatt::connect, power(), ...) -- the same
// role dil_bt_none.cpp plays for the desktop preview. A test target links
// dil_bt.cpp + dil_bt_fake.cpp instead of dil_bt.cpp + dil_bt_none.cpp (or
// dil_bt_android.cpp); never more than one backend at once, the rule
// dil_bt_none.cpp and dil_bt_android.cpp already follow.
//
//     dil::bt::fake::Peripheral peer("AA:BB:CC:DD:EE:FF", "an app");
//     peer.add_characteristic("180d", "2a37", dil::bt::kNotify | dil::bt::kRead);
//     // ... start the code under test (dil::bt::Link, BleLink, ...) ...
//     peer.notify("180d", "2a37", "\x01\x02");
//     VERIFY(peer.write_log().size() == 1);
//     peer.disconnect_now("out of range");
//
// The radio's own state -- power, permission -- is scripted too: see
// set_power()/set_access() at the end of this header.
//
// Every live Peripheral advertises and accepts connections; its destructor
// withdraws it (a running Scan stops seeing it, a connected Gatt is closed
// with "peripheral gone"). More than one can exist at once -- a suite that
// wants a selector-mode scan to list several devices makes several.
//
// A plain, everything-public test double, not a pimpl'd one: the fields a
// script sets (advertising, connectable, ...) and the ones only
// dil_bt_fake.cpp's own Gatt/Scan implementations touch (find_characteristic,
// attach/detach, ...) sit side by side, told apart by the comment, not by
// access control -- this header has exactly one translation unit that
// implements it.
//
// Threads: same rule as the real backends -- every call from the test is the
// frame thread's, and callbacks run there too, through dil::after(), so a
// suite drives them with dil::run_posted()/dil::run_due_timers() (dil/test's
// own pump_until() pattern) exactly as it would the real thing.
#pragma once

#include "dil_bt.h"

#include <string>
#include <vector>

namespace dil {
namespace bt {
namespace fake {

struct WriteLogEntry
{
    std::string service;         // full-form uuid
    std::string characteristic;  // full-form uuid
    std::string value;
    bool        with_response = false;
};

class Peripheral
{
public:
    Peripheral(std::string address, std::string name);
    ~Peripheral();

    Peripheral(const Peripheral&)            = delete;
    Peripheral& operator=(const Peripheral&) = delete;

    // ---- what a test script calls -----------------------------------------

    // Declares a characteristic; `properties` is dil::bt's own bitmask
    // (kRead, kWrite, kWriteNoResponse, kNotify, ...). Re-declaring the same
    // (service, characteristic) replaces its properties and keeps its value
    // and subscription.
    void add_characteristic(const std::string& service, const std::string& characteristic, int properties,
                             std::string initial_value = {});

    // What a `read` returns from now on (until the next set_value or write).
    void set_value(const std::string& service, const std::string& characteristic, std::string value);

    // Pushes a notify to whichever central is subscribed; a no-op with none,
    // matching a real peripheral's own CCCD gate.
    void notify(const std::string& service, const std::string& characteristic, const std::string& value);

    bool is_subscribed(const std::string& service, const std::string& characteristic) const;

    // Every write the fake received, in call order.
    std::vector<WriteLogEntry> write_log() const { return log_; }
    void                       clear_write_log() { log_.clear(); }

    // As if the peer walked out of range or powered off: a connected Gatt
    // gets on_closed(why); a running Scan simply stops reporting it. Safe
    // with no live connection (a no-op then).
    void disconnect_now(const std::string& why);

    // Scripting knobs for the paths Link (F14) exercises:
    std::string address;
    std::string name;
    int         rssi              = -50;
    bool        advertising       = true;   // false: Scan never reports it
    bool        connectable       = true;   // false: the next connect attempt fails at once
    bool        fail_next_connect = false;  // one-shot; cleared after it fires
    int         mtu               = 23;     // negotiated, unless GattOptions.mtu asks higher
    int         connect_delay_ms  = 0;      // 0 = the next frame

    // The service UUIDs its advertisement carries (short or full form) --
    // what a scan's ScanOptions::services filter is matched against, and
    // Advert::services. Empty: every service add_characteristic() declared,
    // which is what most gadgets do for their main service. Set it to
    // something narrower to test a device that advertises less than it has.
    std::vector<std::string> advertised_services;

    // The full-form UUIDs this peripheral advertises right now (the field
    // above, or its declared services).
    std::vector<std::string> advertised() const;

    // ---- dil_bt_fake.cpp's own reach into this peripheral -----------------
    // Not part of the scripting surface above; public because this header
    // has exactly one implementer.
    class ConnectionSink
    {
    public:
        virtual ~ConnectionSink() {}
        virtual void deliver_notify(const std::string& service, const std::string& characteristic,
                                    const std::string& value) = 0;
        virtual void force_close(const std::string& why) = 0;
    };

    bool                  find_characteristic(const std::string& service, const std::string& characteristic,
                                              int* properties_out) const;
    std::string           characteristic_value(const std::string& service, const std::string& characteristic,
                                                bool* found) const;
    void                  write_characteristic(const std::string& service, const std::string& characteristic,
                                               const std::string& value, bool with_response);
    void                  set_subscribed(const std::string& service, const std::string& characteristic, bool on);
    std::vector<Service>  service_table() const;

    // One connected Gatt at a time (a real peripheral has one radio link);
    // attach() replaces whatever was there, detach() clears it only if it is
    // still the caller's own -- a stale detach from a Gatt that already lost
    // the slot to a newer connection is a no-op.
    void attach(ConnectionSink* sink) { sink_ = sink; }
    void detach(ConnectionSink* sink)
    {
        if (sink_ == sink)
            sink_ = nullptr;
    }

private:
    struct CharState
    {
        std::string service, characteristic; // full-form uuids
        int         properties = 0;
        std::string value;
        bool        subscribed = false;
    };
    CharState*       find_state(const std::string& service, const std::string& characteristic);
    const CharState* find_state(const std::string& service, const std::string& characteristic) const;

    std::vector<CharState>     chars_;
    std::vector<WriteLogEntry> log_;
    ConnectionSink*            sink_ = nullptr;
};

//-----------------------------------------------------------------------------
// The radio itself: power and permission, scripted.
//
// By default the fake is a powered-on, always-permitted adapter. These knobs
// let a case walk the paths an app takes when it is not:
//
//     dil::bt::fake::set_power(dil::bt::Power::Off);   // the person switched it off
//     // ... running scans end with on_stopped("bluetooth is off"), live
//     //     connections close with "bluetooth is off", new ones fail so ...
//     dil::bt::fake::set_power(dil::bt::Power::On);
//
//     dil::bt::fake::set_access(false);                // permission refused
//     dil::bt::fake::set_access_answer(true);          // ...until the dialog says yes
//
// Every change of power reaches dil::bt::on_power_changed()'s listener on
// the next frame. reset_radio() puts everything back (a fixture's cleanup()).
//-----------------------------------------------------------------------------

// The adapter's state. Off or TurningOff ends every running Scan (on_stopped
// "bluetooth is off") and closes every Gatt (on_closed "bluetooth is off");
// while it is not On, Scan::start() and Gatt::connect() fail on the next
// frame with that reason, the same words the real backends use.
void set_power(Power p);

// What request_power_on() does while the adapter is Off: true (the default)
// is the person tapping "Allow" -- TurningOn, then On, a frame apart; false
// is "Deny" -- nothing changes. Either way request_power_on() returns true
// (the prompt was shown).
void set_power_on_answer(bool allow);

// Whether access_permissions() are granted. False makes has_access() false
// and Scan::start()/Gatt::connect() fail with "no permission".
void set_access(bool granted);

// What request_access() answers -- the system dialog's outcome. True (the
// default) grants access from then on; false leaves it refused.
void set_access_answer(bool grant);

// Power On, access granted, both answers "yes": the fake's starting state.
void reset_radio();

} // namespace fake
} // namespace bt
} // namespace dil
