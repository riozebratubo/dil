// dil::bt::Link -- a remembered BLE peripheral: scan,
// connect, reconnect, or let the person pick from a list, on top of
// dil::bt::Scan and dil::bt::Gatt (dil_bt.h). What an app that talks to one
// particular kind of gadget, worn under a settings screen with a device
// picker, needs above the raw GATT primitives -- an app's BleLink is the
// first user.
//
//     dil::bt::LinkConfig cfg;
//     cfg.name_prefix = "an app";
//     dil::bt::LinkEvents ev;
//     ev.on_ready = [](std::shared_ptr<dil::bt::Gatt> g) {
//         if (!g->find("180d", "2a37")) return false;   // not one of ours
//         g->subscribe("180d", "2a37", true, [](auto&) {});
//         return true;                                   // keep it
//     };
//     ev.on_disconnected = [](const std::string& why) { ... };
//     auto link = dil::bt::Link::create(cfg, ev);
//     link->set_remembered("AA:BB:CC:DD:EE:FF");   // "" = none yet
//     link->start();
//
// The idle loop (start(), and again after every disconnect or rejection):
//
//   - a remembered address connects directly (Gatt::connect() needs no
//     prior scan: Android can open a GATT link from a bare address). After
//     `remembered_attempts` failed attempts in a row (connect failed, timed
//     out, or on_ready said no), the next round is a scan instead -- the
//     remembered device may have changed its own advertising state, or this
//     may be the first time this address is seen at all. That scan takes the
//     remembered address whatever it advertises as its name (unless its last
//     try connected and on_ready said no -- the address works then, and the
//     scan treats it like any other device), and any other name-prefix match
//     too (on_ready is where an app bound to one device says no to the
//     others); the round after it tries the address again;
//   - with nothing remembered, a name-prefix scan looks for a candidate and
//     connects to the first one found, in the order seen (not necessarily
//     address order);
//   - scans made by this loop carry LinkConfig::services as their filter
//     (Android refuses an unfiltered scan while the screen is off; with a
//     filter it keeps scanning);
//   - `on_ready` decides whether a connected candidate is kept: false (the
//     GATT service this app wants is missing, say) is exactly like the
//     device having never been found, and the loop moves on;
//   - an attempt that fails before on_ready fires on_connect_failed, then
//     waits retry_delay_ms;
//   - a lost connection (on_disconnected, after having been up) restarts the
//     loop from the top, immediately (on the next frame) -- reconnecting is
//     finding a device again, nothing more; only a failure of that first
//     attempt waits retry_delay_ms.
//
// Selector mode (open_selector()/close_selector()) is a second idle state
// that never auto-connects: a continuous scan with no name filter (every
// device this radio can see, not just ones with the right name; the service
// filter only with LinkConfig::selector_uses_services), so a picker screen can
// list them all and connect_now(address) to whichever the person taps.
// Closing it resumes the normal loop.
//
// Threads: every call is the frame thread's; every event fires there too,
// the same rule dil::bt itself follows (dil_bt.h's own file comment).
//
// Not itself Android-only: Link is written only against dil::bt's public
// interface (Scan, Gatt), so it compiles and works anywhere those do,
// fake peripheral included (dil_bt_fake.h).
#pragma once

#include "dil_bt.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dil {
namespace bt {

struct LinkConfig
{
    // "" accepts any advertised name as a candidate (still has to pass
    // `on_ready` once connected); otherwise a case-insensitive prefix match,
    // the same test the BluetoothManager and an app's own
    // RoasterLink make against the advertised name.
    std::string name_prefix;

    // How long one normal (non-selector) scan runs before giving up and
    // retrying later. Android throttles an app scanning more than five times
    // in thirty seconds to finding nothing, so this should not be too short.
    int scan_duration_ms = 15000;

    // Between one failed attempt (scan timed out empty, connect failed, the
    // candidate was rejected) and the next. Not before the first attempt
    // after a lost connection, which goes at once.
    int retry_delay_ms = 5000;

    // Failed attempts in a row on the remembered address before one round
    // scans instead (see the file comment). 0 never scans while something
    // is remembered: the address alone, retried for ever.
    int remembered_attempts = 3;

    // Only devices advertising one of these services (short or full form):
    // the filter every scan the idle loop makes carries. Empty hears every
    // device, which Android refuses to do while the screen is off -- give it
    // the service the gadget advertises when the app keeps the link up in
    // the background. A device that advertises its name but not the service
    // is not found with a filter.
    std::vector<std::string> services;

    // Whether selector mode's scan uses `services` too. Off by default: a
    // picker usually wants to show everything nearby.
    bool selector_uses_services = false;

    // Handed straight to Gatt::connect() for every attempt.
    GattOptions gatt;
};

struct LinkEvents
{
    // A candidate is connected and its services are known: true keeps it
    // (the caller looks up characteristics, subscribes, reads whatever it
    // needs -- `gatt` is Link's own and stays valid, and connected(), until
    // on_disconnected); false rejects it (e.g. a required characteristic is
    // missing) and Link behaves as though it had never found this device.
    // Never null once passed to create().
    std::function<bool(std::shared_ptr<Gatt> gatt)> on_ready;

    // A connection that was accepted (on_ready returned true) is gone --
    // `why` is Gatt's own on_closed reason. Not called for a candidate that
    // was merely rejected (the caller already knows: on_ready said no).
    std::function<void(const std::string& why)> on_disconnected;

    // An attempt to connect to `address` failed before it was ready -- the
    // connect itself failed or timed out (`why` is Gatt's own on_closed
    // reason). Not called for a candidate on_ready rejected, nor for a
    // connection that was up and then lost (on_disconnected). The loop
    // retries after retry_delay_ms either way; this is for telling the
    // person, or counting.
    std::function<void(const std::string& address, const std::string& why)> on_connect_failed;

    // A subscribed characteristic notified. Gatt's own GattEvents::on_notify
    // is set once, at the Gatt::connect() Link itself makes -- so this is
    // the only way the caller (which never sees that connect() call) can
    // reach it; forwarded verbatim for the life of one accepted connection.
    std::function<void(const std::string& service, const std::string& characteristic, const std::string& value)>
        on_notify;

    std::function<void()> on_scanning_changed;
    // Selector mode's list moved (a new device seen, or the list cleared for
    // a fresh scan).
    std::function<void()> on_discovered_changed;
};

class Link
{
public:
    static std::shared_ptr<Link> create(const LinkConfig& config, LinkEvents events);

    virtual ~Link() {}

    // Begins the idle loop. A second call is a no-op until stop().
    virtual void start() = 0;
    // Tears everything down (any scan, any connection); no event fires
    // again. Safe to call twice, and from a destructor.
    virtual void stop() = 0;

    // Persistence is the caller's (a setting, a database row) -- Link only
    // acts on what it is told. "" forgets the device: the idle loop falls
    // back to scanning by name_prefix.
    virtual void        set_remembered(const std::string& address) = 0;
    virtual std::string remembered() const = 0;

    // Changes what a *future* scan filters on; a scan already running keeps
    // using the prefix it started with, the same "changes take effect on the
    // next scan" a settings screen already has to tell the person for the
    // real radio's own sake (Android's scan-rate throttle makes restarting
    // one on every keystroke of a text field the wrong trade).
    virtual void set_name_prefix(const std::string& prefix) = 0;

    // Same "next scan" rule as set_name_prefix().
    virtual void set_scan_duration_ms(int ms) = 0;
    // LinkConfig::services, same "next scan" rule.
    virtual void set_services(const std::vector<std::string>& services) = 0;

    // Selector mode: see the file comment. Reopening while already open, or
    // closing while already closed, is a no-op.
    virtual void open_selector() = 0;
    virtual void close_selector() = 0;
    // Connects straight to `address` (selector mode's own "Select" action) --
    // works whether or not it is the remembered device, and whether or not
    // it appeared in discovered() at all. Does not itself change what is
    // remembered; the caller decides that separately.
    virtual void connect_now(const std::string& address) = 0;

    virtual bool connected() const = 0;
    virtual bool scanning() const = 0;
    // "" while not connected.
    virtual std::string device_name() const = 0;
    // Overrides the connected device's display name -- for a caller that can
    // learn it only after connecting (an advert with no name, but a GAP
    // Device Name characteristic to read once services are up). A no-op
    // while not connected, and superseded by the next connection's own
    // advertised name if it has one.
    virtual void set_device_name(const std::string& name) = 0;
    virtual std::string device_address() const = 0;
    // Selector mode's list, deduped by address, in the order first seen.
    // Empty outside selector mode.
    virtual std::vector<Device> discovered() const = 0;
    // The live connection, or null (not connected, or a candidate mid-way
    // through on_ready's own decision).
    virtual std::shared_ptr<Gatt> gatt() const = 0;
};

} // namespace bt
} // namespace dil
