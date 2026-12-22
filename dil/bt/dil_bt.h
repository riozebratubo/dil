// dil::bt -- Bluetooth: BLE central (scan, GATT client) and Classic RFCOMM.
//
// What an app that talks to a gadget needs: find it, connect, and exchange
// bytes. Two radios, one shape:
//
//     // BLE: a heart-rate strap
//     auto scan = dil::bt::Scan::start(opts, [](const dil::bt::Advert& a) { ... },
//                                      [](const std::string& why) { ... });
//     dil::bt::GattEvents ev;
//     ev.on_ready  = [] { ... };        // connected, services discovered
//     ev.on_notify = [](const std::string& svc, const std::string& chr, const std::string& value) { ... };
//     ev.on_closed = [](const std::string& why) { ... };
//     auto dev = dil::bt::Gatt::connect(address, {}, ev);
//     dev->subscribe("180d", "2a37", true, [](const dil::bt::Result& r) { ... });
//
//     // Classic: a serial adapter (HC-05), the same events as dil::net::tcp
//     auto link = dil::bt::Rfcomm::connect(address, {}, stream_events);
//     link->send("AT\r\n");
//
// Threads: every call is the frame thread's, and every callback runs on the
// frame thread (through dil::post()), so a handler may write a screen's
// properties exactly as an onClicked does. A callback never runs inside the
// call that caused it.
//
// Lifetimes: the shared_ptr a start/connect returns is the only thing keeping
// it alive. Dropping the last reference closes it, as close() does, and after
// close() no callback of it runs again -- not even on_closed.
//
// UUIDs are strings, and a short one ("180d", "2a37", "0x2A37") means the
// Bluetooth base UUID's 16- or 32-bit form. What dil::bt hands back is always
// the full lower-case form; uuid() normalises one for comparing.
//
// Permissions are the app's: the manifest declares them (see
// samples/btprobe/AndroidManifest.xml for the set, by Android version) and
// request_access() asks for the ones this Android version wants at runtime.
//
// Platforms: Android (DilBluetooth over JNI), Windows (WinRT BLE; Classic
// RFCOMM and inquiry answer "unsupported"), Linux (BlueZ over D-Bus; Classic
// likewise). Anywhere else -- the preview without a radio -- power() says
// Unsupported and every start or connect fails on the next frame with
// "unsupported", so an app that uses Bluetooth still builds and runs there.
// An app that names nothing here links none of it, its Java included.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dil {
namespace bt {

//-----------------------------------------------------------------------------
// The adapter, and the permissions it needs
//-----------------------------------------------------------------------------

enum class Power
{
    Unsupported,   // no Bluetooth on this device (or this platform)
    Off,
    TurningOn,
    On,
    TurningOff,
};

const char* power_name(Power p);   // "unsupported", "off", "turning on", ...

// As the system says now. Frame thread. Never waits: where the system is asked over a bus (Linux's BlueZ)
// the first answer can take seconds, or never come with no adapter, so until it does this says Unsupported;
// on_power_changed() then tells the real state -- an app that decides from power() at launch listens there too.
Power power();

// Called on the frame thread whenever the adapter's state changes -- the
// person switching Bluetooth on or off, or request_power_on() working. One
// listener; a second call replaces it, and an empty function stops listening.
void on_power_changed(std::function<void(Power)> fn);

// Shows the system's "allow this app to turn on Bluetooth?" prompt. False
// when it could not be shown (no adapter, or no permission to ask: it needs
// access() on Android 12+). The answer arrives through on_power_changed().
bool request_power_on();

// The runtime permissions scanning and connecting need on this Android
// version: BLUETOOTH_SCAN and BLUETOOTH_CONNECT from Android 12 (API 31),
// ACCESS_FINE_LOCATION before it.
std::vector<std::string> access_permissions();

// Whether every one of access_permissions() is granted.
bool has_access();

// Asks for access_permissions() -- the system's dialog, when any is missing
// -- and calls `done` on the frame thread with whether all were granted.
void request_access(std::function<void(bool granted)> done);

// Before Android 12 a BLE scan also needs the phone's location switched on,
// and finds nothing, silently, without it. True when that is what is
// stopping a scan now; false from Android 12 on.
bool scan_needs_location_on();

// "0000180d-0000-1000-8000-00805f9b34fb" for "180d", "0x180D" or the full
// form in any case. Anything that is not a UUID comes back lower-cased.
std::string uuid(const std::string& short_or_full);

//-----------------------------------------------------------------------------
// Devices the phone already knows
//-----------------------------------------------------------------------------

enum class Kind
{
    Unknown,
    Classic,
    Le,
    Dual,
};

struct Device
{
    std::string address;   // "00:11:22:AA:BB:CC"
    std::string name;      // may be empty
    Kind        kind = Kind::Unknown;
    int         rssi = 0;  // dBm, 0 when not known (paired())
};

// The paired (bonded) devices. Needs access() on Android 12+; empty without.
std::vector<Device> paired();

//-----------------------------------------------------------------------------
// BLE scanning
//-----------------------------------------------------------------------------

// One advertisement heard. A device advertises many times a second; a scan
// hands on the first one heard from each address and then only one that says
// something new (ScanOptions::every_advert), so an app that lists devices
// still keeps them by address.
struct Advert
{
    std::string              address;
    std::string              name;           // from the advert, else the system's; may be empty
    int                      rssi = 0;       // dBm
    bool                     connectable = true;
    std::vector<std::string> services;       // advertised service UUIDs, full form
    int                      manufacturer_id = -1;   // the first manufacturer data's company id; -1 none
    std::string              manufacturer_data;      // its bytes
};

struct ScanOptions
{
    // Only devices advertising one of these services. Empty hears everything,
    // which Android refuses to do while the screen is off.
    std::vector<std::string> services;

    enum class Mode
    {
        LowPower,
        Balanced,
        LowLatency,
    };
    // Balanced is a scan uses: the radio listens
    // about a quarter of the time. LowLatency listens all the time, finds a
    // device sooner and costs the phone the most.
    Mode mode = Mode::Balanced;

    // Stops on its own after this long (then on_stopped("")); 0 runs until
    // stop(). Android throttles an app that starts more than five scans in
    // thirty seconds -- the sixth quietly finds nothing -- so a scan that
    // runs a while beats several short ones.
    int duration_ms = 15000;

    // False: each address is handed on once per scan, and again only when its
    // name, services, manufacturer data or connectability change -- as
    // deviceDiscovered. Its signal strength alone is not news. Twenty-odd
    // adverts a second from the devices around were each a frame of the app's
    // (an app, 2026-10-20); filtered here they never reach the frame
    // thread. True: every advert heard, for an app that follows the signal.
    bool every_advert = false;
};

class Scan
{
public:
    // Starts at once; results arrive as they are heard. `on_stopped` comes
    // once: "" when duration_ms ran out, or why it failed ("bluetooth is
    // off", "no permission", "scanning too frequently", ...). Never null.
    static std::shared_ptr<Scan> start(const ScanOptions& options, std::function<void(const Advert&)> on_found,
                                       std::function<void(const std::string& why)> on_stopped);

    virtual ~Scan() {}
    virtual bool running() const = 0;

    // Stops it; no callback of it runs again. Safe to call twice.
    virtual void stop() = 0;
};

//-----------------------------------------------------------------------------
// Classic discovery: finding devices that are not paired yet
//-----------------------------------------------------------------------------

class Discovery
{
public:
    // The system's inquiry, about twelve seconds. `on_found` per device (the
    // same one can come twice), `on_finished` once, with why when it could
    // not start. Discovery slows every Bluetooth link the phone has while it
    // runs, and Rfcomm::connect() cancels it. Never null.
    static std::shared_ptr<Discovery> start(std::function<void(const Device&)> on_found,
                                            std::function<void(const std::string& why)> on_finished);

    virtual ~Discovery() {}
    virtual bool running() const = 0;
    virtual void stop() = 0;
};

//-----------------------------------------------------------------------------
// GATT: a BLE device's services and characteristics
//-----------------------------------------------------------------------------

// A characteristic's properties, Android's (and the specification's) bits.
enum Property
{
    kBroadcast       = 0x01,
    kRead            = 0x02,
    kWriteNoResponse = 0x04,
    kWrite           = 0x08,
    kNotify          = 0x10,
    kIndicate        = 0x20,
    kSignedWrite     = 0x40,
    kExtended        = 0x80,
};

struct Characteristic
{
    std::string uuid;         // full form
    int         properties = 0;

    bool has(Property p) const { return (properties & p) != 0; }
};

struct Service
{
    std::string                 uuid;
    std::vector<Characteristic> characteristics;
};

enum class State
{
    Connecting,
    Connected,   // Gatt: connected and services discovered
    Closed,
};

// What an operation came back with: `value` for a read, `number` for an MTU
// or an RSSI, `error` when !ok ("GATT status 5 (insufficient authentication)",
// "timed out", "disconnected", "no such characteristic", ...).
struct Result
{
    bool        ok = false;
    std::string value;
    int         number = 0;
    std::string error;
};

using Done = std::function<void(const Result&)>;

struct GattOptions
{
    // Android's autoConnect: wait for the device to come into range, as long
    // as it takes, rather than trying now. Slower, and only for a device the
    // phone has seen before.
    bool auto_connect = false;

    // From connect() to on_ready (connected and services discovered).
    int  connect_timeout_ms = 20000;

    // Asked for right after the services are discovered, before on_ready; 0
    // keeps the default 23 (20 bytes of payload per write or notification).
    // 247 is the common ask; the device may settle for less -- mtu() says.
    int  mtu = 0;

    // How long one operation may wait for its answer before it fails with
    // "timed out" and the next one goes.
    int  op_timeout_ms = 10000;

    // Android's status 133 (a connect that failed, often for no reason the
    // phone will say) is retried this many times before on_closed.
    int  retries = 2;
};

struct GattEvents
{
    std::function<void()> on_ready;
    std::function<void(const std::string& service, const std::string& characteristic, const std::string& value)>
        on_notify;
    std::function<void(const std::string& why)> on_closed;   // "" for the device disconnecting cleanly
};

// Writes go with a response when the characteristic allows one, unless asked
// otherwise.
enum class WriteType
{
    Default,
    WithResponse,
    NoResponse,
};

class Gatt
{
public:
    static std::shared_ptr<Gatt> connect(const std::string& address, const GattOptions& options,
                                         GattEvents events);

    virtual ~Gatt() {}

    virtual State                       state() const    = 0;
    virtual const std::string&          address() const  = 0;
    virtual const std::vector<Service>& services() const = 0;   // once on_ready has run
    virtual int                         mtu() const      = 0;

    // The characteristic, when the device has it; null otherwise.
    virtual const Characteristic* find(const std::string& service, const std::string& characteristic) const = 0;

    // Operations queue: Android does one at a time and drops what arrives while
    // one is outstanding, so each waits for the one before it. `done` comes
    // exactly once per call -- failed with "disconnected" if the link drops
    // first -- except after close(). Asked before on_ready, they wait for it.
    virtual void read(const std::string& service, const std::string& characteristic, Done done) = 0;
    virtual void write(const std::string& service, const std::string& characteristic, const std::string& value,
                       WriteType type, Done done)                                                  = 0;
    // Notifications, or indications when that is all the characteristic has;
    // they arrive through GattEvents::on_notify.
    virtual void subscribe(const std::string& service, const std::string& characteristic, bool on, Done done) = 0;
    virtual void request_mtu(int mtu, Done done) = 0;
    virtual void read_rssi(Done done)            = 0;

    // Disconnects; no callback runs again. Safe to call twice.
    virtual void close() = 0;
};

//-----------------------------------------------------------------------------
// RFCOMM: Classic Bluetooth's serial stream
//-----------------------------------------------------------------------------

// The Serial Port Profile, which is what a serial adapter (HC-05, HC-06) and
// most "Bluetooth serial" gadgets speak.
// Header-only: the preview links dil::bt from a DLL, which exports functions
// but no data.
inline constexpr char kSerialPortUuid[] = "00001101-0000-1000-8000-00805f9b34fb";

struct RfcommOptions
{
    std::string uuid = kSerialPortUuid;

    // An encrypted, authenticated link, which pairs first when the device is
    // not paired yet (the system asks the person for the PIN). Off for a
    // device that cannot pair.
    bool secure = true;

    int connect_timeout_ms = 15000;
};

// dil::net::tcp's shape, so code that speaks a protocol over one can speak it
// over the other.
struct StreamEvents
{
    std::function<void()>                   on_connected;
    std::function<void(const std::string&)> on_data;     // a chunk, as it arrived
    std::function<void(const std::string&)> on_closed;   // why; "" for the peer closing
};

class Rfcomm
{
public:
    static std::shared_ptr<Rfcomm> connect(const std::string& address, const RfcommOptions& options,
                                           StreamEvents events);

    virtual ~Rfcomm() {}
    virtual State state() const = 0;

    // Queues the bytes, in order. False when not connected.
    virtual bool send(const std::string& bytes) = 0;

    // Shuts the link; no callback runs again. Safe to call twice.
    virtual void close() = 0;
};

} // namespace bt
} // namespace dil
