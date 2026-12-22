// dil::bt on the Mac: a CoreBluetooth LE central behind dil_bt.h, with
// `Link` (dil_bt_link.h) on top unchanged. Classic (Discovery, Rfcomm, paired()) stays a stub, as on Windows and
// Linux.
//
// Layers. Everything CoreBluetooth is behind `apple::Central`, a thin C++ interface (one call per CoreBluetooth
// call, one CentralSink event per delegate callback, GATT objects named by integer handles). The logic -- scans
// shared by reference count, one link's connect / discover / operation queue / timeouts, routing values to a read
// or a notification -- is the `Hub`, which only ever talks to a Central. CoreBluetooth's Central is `CBCentral`
// here; dil/bt/test/apple/ has a fake one, put in with apple::set_platform(), and runs the Hub under ASan and
// TSan against it.
//
// Threads. One CBCentralManager, created on a private serial dispatch queue, so every delegate callback runs on
// that queue; the Hub and the Central live on it and nowhere else. The frame thread's calls become closures
// dispatched to the queue; everything the queue learns (an advert, a notification, a result, a state change)
// goes back through dil::post(), so every callback runs on the frame thread, never inside the call that caused it,
// and never after close()/stop() (each frame-thread handle checks its own flag before it calls out) -- the
// BlueZ backend's contract (dil_bt_bluez.cpp) exactly.
//
// Mapping to dil_bt.h.
//   power()              CBCentralManager.state: PoweredOn -> On, PoweredOff -> Off, Resetting -> TurningOn,
//                        Unsupported -> Unsupported, Unauthorized -> Off (and has_access() false), Unknown (not
//                        settled yet, e.g. the TCC prompt is up) -> Off. The first call waits up to a second for
//                        the manager's first state. request_power_on() is false: a Mac app cannot ask.
//   has_access()         CBManager.authorization == AllowedAlways (reading it never prompts).
//   request_access()     creates the manager, which is what shows the TCC prompt, and answers once its state
//                        settles. access_permissions() is empty: there is no Android-style permission name.
//   Scan                 scanForPeripheralsWithServices: (AllowDuplicates, so RSSI moves arrive as on BlueZ),
//                        shared by every Scan and every link looking for its device; the services filter is
//                        handed to CoreBluetooth when every live scan has one, and always applied per scan here.
//                        Advert: local name (else the peripheral's cached name), RSSI (127 = unavailable -> 0),
//                        IsConnectable, ServiceUUIDs + OverflowServiceUUIDs (full form), the manufacturer data's
//                        company id (its first two bytes, little-endian) and the bytes after it. Service data
//                        has no field in dil::bt::Advert and is dropped.
//   Gatt::connect        retrievePeripheralsWithIdentifiers: (or a peripheral a scan already returned), then
//                        connectPeripheral:, discoverServices:nil, discoverCharacteristics:nil per service; the
//                        connect timeout covers all of it, and `retries` covers didFailToConnect. An identifier
//                        this host does not know yet is looked for with a scan (the "scan match" fallback) until
//                        it is heard or the connect timeout runs out.
//   read                 readValueForCharacteristic:; its didUpdateValue is the read's answer, any other
//                        didUpdateValue on a subscribed characteristic is a notification.
//   write                writeValue:type:WithResponse (didWriteValue answers), or WithoutResponse: when
//                        canSendWriteWithoutResponse is false the write waits for
//                        peripheralIsReadyToSendWriteWithoutResponse:, and a value longer than
//                        maximumWriteValueLengthForType:WithoutResponse fails instead of being cut short.
//   subscribe            setNotifyValue:forCharacteristic: (notify or indicate, CoreBluetooth picks; the CCCD
//                        descriptor is CoreBluetooth's, so descriptors are not discovered).
//   mtu / request_mtu    CoreBluetooth negotiates the ATT MTU itself and an app cannot ask: both answer
//                        maximumWriteValueLengthForType:WithoutResponse + 3 (the ATT header), what was negotiated.
//   read_rssi            readRSSI.
//   close                cancelPeripheralConnection:. A connect to the same device right after waits for that
//                        cancel's didDisconnect (or 1.5 s) so the two cannot cross.
//   connection loss      didDisconnectPeripheral: -> on_closed("disconnected"); the adapter going off or
//                        unauthorized ends every link and scan with the reason.
//
// Addresses. CoreBluetooth never shows a MAC address: a peripheral is known by an identifier
// UUID that THIS Mac made up for it (NSUUID, "6F1A...-...") and that another Mac, or this one after the
// Bluetooth caches reset, does not share. That string, upper-case as NSUUID writes it, is what Advert::address,
// Gatt::address() and Link's remembered address carry here; connect() accepts it in either case. A MAC address
// saved on another platform matches nothing on a Mac: Gatt::connect fails with "unknown device ..." and the app
// finds the device again by scanning (an app's saved-device key tolerates both forms).
//
// The usage string. A Mac app that touches CoreBluetooth without NSBluetoothAlwaysUsageDescription in its
// Info.plist is killed by TCC. MacManifest.json's "usage": {"bluetooth": "..."} is what puts it there; when it is
// missing this backend never creates a CBCentralManager: power() says Unsupported, has_access() is false, and
// every scan and connect fails with an error that says what to add.
//
// Built with -fobjc-arc (dil/CMakeLists.txt's macos branch compiles every .mm so), -fno-exceptions -fno-rtti.

#include "dil/bt/dil_bt.h"
#include "dil/bt/dil_bt_filter.h"

#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_log.h"

#import <CoreBluetooth/CoreBluetooth.h>
#import <Foundation/Foundation.h>
#include <dispatch/dispatch.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#if !__has_feature(objc_arc)
#error "dil_bt_apple.mm is built with -fobjc-arc"
#endif

namespace dil {
namespace bt {
namespace apple {

//-----------------------------------------------------------------------------
// The Central: what the Hub needs from CoreBluetooth, and nothing else
//-----------------------------------------------------------------------------

// CBManagerState, and CBManagerAuthorization.
enum class CentralState
{
    Unknown,
    Resetting,
    Unsupported,
    Unauthorized,
    PoweredOff,
    PoweredOn,
};

enum class Authorization
{
    NotDetermined,
    Restricted,
    Denied,
    Allowed,
};

struct AdvertInfo
{
    std::string              id;     // the peripheral's identifier (upper-case NSUUID string)
    std::string              name;
    int                      rssi = 0;
    bool                     connectable = true;
    std::vector<std::string> services;   // full form
    int                      manufacturer_id = -1;
    std::string              manufacturer_data;
};

struct ServiceInfo
{
    uint64_t    handle = 0;
    std::string uuid;   // full form
};

struct CharInfo
{
    uint64_t    handle = 0;
    std::string uuid;   // full form
    int         properties = 0;   // dil::bt::Property bits (CBCharacteristicProperties' low byte is the same)
};

// The Central's events. Every one runs on the Hub's queue. `error` is "" for success.
class CentralSink
{
public:
    virtual ~CentralSink() {}
    virtual void on_state(CentralState s) = 0;
    virtual void on_advert(const AdvertInfo& a) = 0;
    virtual void on_connected(const std::string& id) = 0;
    virtual void on_connect_failed(const std::string& id, const std::string& error) = 0;
    // `error` "" when the disconnect was ours (cancel()).
    virtual void on_disconnected(const std::string& id, const std::string& error) = 0;
    virtual void on_services(const std::string& id, const std::vector<ServiceInfo>& s, const std::string& error) = 0;
    virtual void on_characteristics(const std::string& id, uint64_t service, const std::vector<CharInfo>& c,
                                    const std::string& error) = 0;
    // A read's answer or a notification: CoreBluetooth does not say which.
    virtual void on_value(const std::string& id, uint64_t chr, const std::string& value, const std::string& error) = 0;
    virtual void on_wrote(const std::string& id, uint64_t chr, const std::string& error) = 0;
    virtual void on_notify_state(const std::string& id, uint64_t chr, bool on, const std::string& error) = 0;
    virtual void on_rssi(const std::string& id, int rssi, const std::string& error) = 0;
    virtual void on_ready_to_write(const std::string& id) = 0;
};

// One CBCentralManager. Every call is made on the Hub's queue.
class Central
{
public:
    virtual ~Central() {}
    // Creates the manager; on_state follows (at least once).
    virtual void start(CentralSink* sink) = 0;
    // Starts or retargets the scan: full-form service UUIDs, empty for every advert.
    virtual void scan(const std::vector<std::string>& services) = 0;
    virtual void stop_scan() = 0;
    // Whether this host knows the peripheral (retrievePeripheralsWithIdentifiers:, or one a scan returned).
    virtual bool retrieve(const std::string& id, std::string* name) = 0;
    virtual void connect(const std::string& id) = 0;
    virtual void cancel(const std::string& id) = 0;
    virtual void discover_services(const std::string& id) = 0;
    virtual void discover_characteristics(const std::string& id, uint64_t service) = 0;
    virtual void read(const std::string& id, uint64_t chr) = 0;
    virtual void write(const std::string& id, uint64_t chr, const std::string& value, bool with_response) = 0;
    virtual bool can_write_without_response(const std::string& id) = 0;
    virtual int  max_write(const std::string& id, bool with_response) = 0;
    virtual void set_notify(const std::string& id, uint64_t chr, bool on) = 0;
    virtual void read_rssi(const std::string& id) = 0;
};

// What the Hub asks of the system. Empty members mean CoreBluetooth's own answer.
struct Platform
{
    std::function<bool()>                                     usage_present;   // the Info.plist usage string
    std::function<Authorization()>                            authorization;   // CBManager.authorization
    std::function<std::unique_ptr<Central>(dispatch_queue_t)> make_central;
};

// Test hooks (dil/bt/test/apple). Frame thread; set_platform() before the first dil::bt call or after reset().
void set_platform(Platform p);
// Ends every scan and link without a word, drops the Central, and forgets the adapter state, so the next call
// starts afresh. An app never needs it.
void reset();

//-----------------------------------------------------------------------------
// Small things
//-----------------------------------------------------------------------------

namespace {

const char kTag[] = "dil.bt";

const char kNoUsage[] =
    "bluetooth needs NSBluetoothAlwaysUsageDescription in the app's Info.plist: add "
    "\"usage\": {\"bluetooth\": \"<why this app uses Bluetooth>\"} to MacManifest.json";
const char kNoPermission[] =
    "no permission (allow this app in System Settings > Privacy & Security > Bluetooth)";
const char kOff[]         = "bluetooth is off";
const char kUnsupported[] = "unsupported";

void trampoline(void* c)
{
    auto* f = static_cast<std::function<void()>*>(c);
    (*f)();
    delete f;
}

void run_on(dispatch_queue_t q, std::function<void()> fn)
{
    dispatch_async_f(q, new std::function<void()>(std::move(fn)), trampoline);
}

void run_after(dispatch_queue_t q, int ms, std::function<void()> fn)
{
    dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, (int64_t)std::max(ms, 0) * (int64_t)NSEC_PER_MSEC), q,
                     new std::function<void()>(std::move(fn)), trampoline);
}

void run_sync(dispatch_queue_t q, const std::function<void()>& fn)
{
    dispatch_sync_f(q, const_cast<std::function<void()>*>(&fn),
                    [](void* c) { (*static_cast<std::function<void()>*>(c))(); });
}

std::string upper(std::string s)
{
    for (char& c : s)
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
    return s;
}

bool is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

// "6F1A2B3C-...": what an NSUUID string looks like (8-4-4-4-12).
bool uuid_shaped(const std::string& s)
{
    if (s.size() != 36)
        return false;
    for (size_t i = 0; i < s.size(); ++i)
    {
        const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? s[i] != '-' : !is_hex(s[i]))
            return false;
    }
    return true;
}

Power power_of(CentralState s)
{
    switch (s)
    {
    case CentralState::PoweredOn:    return Power::On;
    case CentralState::PoweredOff:   return Power::Off;
    case CentralState::Resetting:    return Power::TurningOn;
    case CentralState::Unsupported:  return Power::Unsupported;
    case CentralState::Unauthorized: return Power::Off;
    case CentralState::Unknown:      return Power::Off;
    }
    return Power::Off;
}

// Why nothing can start in this state; "" when it can (On) or may soon (Unknown, Resetting).
std::string state_error(CentralState s)
{
    switch (s)
    {
    case CentralState::PoweredOff:   return kOff;
    case CentralState::Unauthorized: return kNoPermission;
    case CentralState::Unsupported:  return kUnsupported;
    default:                         return std::string();
    }
}

Result failed(const std::string& why)
{
    Result r;
    r.error = why;
    return r;
}

} // namespace

//-----------------------------------------------------------------------------
// Frame-thread handles
//-----------------------------------------------------------------------------

struct Session;

struct Op
{
    enum Kind
    {
        Read,
        Write,
        Subscribe,
        Mtu,
        Rssi
    } kind = Read;
    std::string svc, chr, value;
    WriteType   type = WriteType::Default;
    bool        on   = false;
    Done        done;   // the frame thread's: only ever called from a post
};

class ScanImpl : public Scan
{
public:
    std::function<void(const Advert&)>     on_found;
    std::function<void(const std::string&)> on_stopped;
    bool        live = true;
    int         id   = 0;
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
    std::string              addr;
    GattEvents               events;
    State                    st = State::Connecting;
    std::vector<Service>     svcs;
    int                      mtu_ = 23;
    std::shared_ptr<Session> session;
    bool                     closed     = false;   // the link is over, whoever ended it
    bool                     app_closed = false;   // close(): no callback runs again

    State                       state() const override { return st; }
    const std::string&          address() const override { return addr; }
    const std::vector<Service>& services() const override { return svcs; }
    int                         mtu() const override { return mtu_; }
    const Characteristic*       find(const std::string& service, const std::string& characteristic) const override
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
        Op o;
        o.kind = Op::Read;
        o.svc  = service;
        o.chr  = characteristic;
        o.done = std::move(done);
        queue(std::move(o));
    }
    void write(const std::string& service, const std::string& characteristic, const std::string& value,
               WriteType type, Done done) override
    {
        Op o;
        o.kind  = Op::Write;
        o.svc   = service;
        o.chr   = characteristic;
        o.value = value;
        o.type  = type;
        o.done  = std::move(done);
        queue(std::move(o));
    }
    void subscribe(const std::string& service, const std::string& characteristic, bool on, Done done) override
    {
        Op o;
        o.kind = Op::Subscribe;
        o.svc  = service;
        o.chr  = characteristic;
        o.on   = on;
        o.done = std::move(done);
        queue(std::move(o));
    }
    void request_mtu(int, Done done) override
    {
        Op o;
        o.kind = Op::Mtu;
        o.done = std::move(done);
        queue(std::move(o));
    }
    void read_rssi(Done done) override
    {
        Op o;
        o.kind = Op::Rssi;
        o.done = std::move(done);
        queue(std::move(o));
    }
    void close() override;
    ~GattImpl() override { close(); }

    // Posted from the queue; each checks the handle is still open.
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
    // Every call's one answer, as dil_bt.h promises -- the "disconnected" ones
    // end_session() posts included, which may land after closed_by_device() has
    // run (an operation submitted while the drop was on its way). Only after
    // the app's own close() does nothing come back.
    void complete(const Done& d, const Result& r)
    {
        if (!app_closed && d)
            d(r);
    }
};

//-----------------------------------------------------------------------------
// The Hub's side of one link (queue only)
//-----------------------------------------------------------------------------

struct ChrRec
{
    uint64_t    handle = 0;
    std::string svc, uuid;   // full form
    int         props = 0;
};

struct Session
{
    enum Phase
    {
        Waiting,         // for the adapter to settle (Unknown / Resetting)
        WaitingCancel,   // for an earlier link's cancel of this device to finish
        Hunting,         // for a scan to hear this identifier
        Connecting,
        Discovering,
        Ready,
        Dead,
    };

    std::string             id;   // upper-cased
    GattOptions             opt;
    std::weak_ptr<GattImpl> owner;
    Phase                   phase        = Waiting;
    int                     retries_left = 0;

    std::vector<Service>         services;
    std::map<uint64_t, size_t>   service_index;   // service handle -> services[]
    std::vector<ChrRec>          chrs;
    int                          discovering = 0;  // characteristic discoveries outstanding

    std::deque<Op> ops;
    bool           busy = false;
    Op             inflight;
    uint64_t       inflight_chr = 0;
    bool           inflight_waits_ready = false;   // a write without response waiting for flow control
    uint64_t       op_gen = 0;
    std::set<uint64_t> subscribed;

    bool live() const { return phase != Dead; }
    bool linked() const { return phase == Connecting || phase == Discovering || phase == Ready; }

    const ChrRec* find(const std::string& svc, const std::string& chr) const
    {
        const std::string su = uuid(svc), cu = uuid(chr);
        for (const ChrRec& c : chrs)
            if (c.svc == su && c.uuid == cu)
                return &c;
        return nullptr;
    }
    const ChrRec* by_handle(uint64_t h) const
    {
        for (const ChrRec& c : chrs)
            if (c.handle == h)
                return &c;
        return nullptr;
    }
};

struct ScanSub
{
    std::weak_ptr<ScanImpl>  owner;
    std::vector<std::string> services;   // full form
    std::shared_ptr<AdvertFilter> filter;   // the hub's thread's: what is news to this scan
};

//-----------------------------------------------------------------------------
// The Hub
//-----------------------------------------------------------------------------

namespace {

class Hub : public CentralSink
{
public:
    Hub() { q_ = dispatch_queue_create("dil.bt.corebluetooth", DISPATCH_QUEUE_SERIAL); }

    // ---- frame thread ----

    // Starts the Central once, and waits (up to a second) for its first state.
    void ensure();
    bool usage_ok()
    {
        ensure();
        std::lock_guard<std::mutex> l(m_);
        return usage_ok_;
    }
    Power power_now()
    {
        ensure();
        return (Power)power_.load();
    }
    void set_power_cb(std::function<void(Power)> fn)
    {
        std::lock_guard<std::mutex> l(m_);
        power_cb_ = std::move(fn);
    }
    void add_access_waiter(std::function<void(bool)> fn);
    void set_platform(Platform p)
    {
        std::lock_guard<std::mutex> l(m_);
        platform_ = std::move(p);
    }
    Authorization authorization();
    void reset();
    void run(std::function<void()> fn) { run_on(q_, std::move(fn)); }

    // ---- queue ----
    void start_scan(int id, ScanSub sub);
    void stop_scan(int id);
    void begin_connect(const std::shared_ptr<Session>& s);
    void request_disconnect(const std::shared_ptr<Session>& s);
    void submit(const std::shared_ptr<Session>& s, Op op);

    // CentralSink
    void on_state(CentralState s) override;
    void on_advert(const AdvertInfo& a) override;
    void on_connected(const std::string& id) override;
    void on_connect_failed(const std::string& id, const std::string& error) override;
    void on_disconnected(const std::string& id, const std::string& error) override;
    void on_services(const std::string& id, const std::vector<ServiceInfo>& s, const std::string& error) override;
    void on_characteristics(const std::string& id, uint64_t service, const std::vector<CharInfo>& c,
                            const std::string& error) override;
    void on_value(const std::string& id, uint64_t chr, const std::string& value, const std::string& error) override;
    void on_wrote(const std::string& id, uint64_t chr, const std::string& error) override;
    void on_notify_state(const std::string& id, uint64_t chr, bool on, const std::string& error) override;
    void on_rssi(const std::string& id, int rssi, const std::string& error) override;
    void on_ready_to_write(const std::string& id) override;

private:
    // queue
    void attempt(const std::shared_ptr<Session>& s);
    void end_session(const std::shared_ptr<Session>& s, const std::string& why, bool tell);
    void fail_everything(const std::string& why);
    void update_scan();
    void finish_ready(const std::shared_ptr<Session>& s);
    void pump(const std::shared_ptr<Session>& s);
    void run_op(const std::shared_ptr<Session>& s);
    void complete_op(const std::shared_ptr<Session>& s, const Result& r);
    void kick_waiting(const std::string& id_or_empty, Session::Phase phase);
    void cancel_link(const std::string& id);
    std::shared_ptr<Session> linked_session(const std::string& id) const;
    void publish(CentralState s);

    dispatch_queue_t q_;

    // Frame thread + queue, under m_.
    std::mutex                             m_;
    std::condition_variable                cv_;
    Platform                               platform_;
    bool                                   started_ = false, settled_ = false, usage_ok_ = true;
    std::function<void(Power)>             power_cb_;
    std::vector<std::function<void(bool)>> access_waiters_;
    Power                                  last_power_ = Power::Unsupported;
    CentralState                           last_state_ = CentralState::Unknown;
    std::atomic<int>                       power_{ (int)Power::Unsupported };

    // Queue only.
    std::unique_ptr<Central>              central_;
    CentralState                          cstate_ = CentralState::Unknown;
    std::map<int, ScanSub>                scans_;
    std::vector<std::shared_ptr<Session>> sessions_;
    std::map<std::string, uint64_t>       cancelling_;   // id -> the cancel's generation
    // Cancels whose 1.5 s wait ran out before CoreBluetooth answered: that
    // answer -- a didDisconnect with no error -- may still come, and belongs
    // to the old link, not the one connected since (dilc review 2026-11-04h).
    std::map<std::string, int>            late_cancels_;
    uint64_t                              cancel_gen_ = 0;
    uint64_t                              epoch_      = 0;   // reset() moves it; timers from before do nothing
    bool                                  scanning_   = false;
    std::vector<std::string>              scan_filter_;
};

Hub* g_hub = nullptr;
std::mutex g_hub_mutex;

Hub& hub()
{
    std::lock_guard<std::mutex> l(g_hub_mutex);
    if (!g_hub)
        g_hub = new Hub;   // lives as long as the process: the queue's timers may still name it
    return *g_hub;
}

//-----------------------------------------------------------------------------
// CoreBluetooth's Central
//-----------------------------------------------------------------------------

bool default_usage_present()
{
    id v = [NSBundle.mainBundle objectForInfoDictionaryKey:@"NSBluetoothAlwaysUsageDescription"];
    return [v isKindOfClass:[NSString class]] && [(NSString*)v length] > 0;
}

Authorization default_authorization()
{
    switch (CBManager.authorization)
    {
    case CBManagerAuthorizationAllowedAlways: return Authorization::Allowed;
    case CBManagerAuthorizationDenied:        return Authorization::Denied;
    case CBManagerAuthorizationRestricted:    return Authorization::Restricted;
    default:                                  return Authorization::NotDetermined;
    }
}

} // namespace
} // namespace apple
} // namespace bt
} // namespace dil

namespace dil {
namespace bt {
namespace apple {
namespace {
class CBCentral;
}
} // namespace apple
} // namespace bt
} // namespace dil

// The delegate for the manager and every peripheral. `owner` is cleared before the Central goes.
@interface DilBtCentralDelegate : NSObject <CBCentralManagerDelegate, CBPeripheralDelegate>
{
@public
    dil::bt::apple::CBCentral* owner;
}
@end

namespace dil {
namespace bt {
namespace apple {
namespace {

std::string text_of(NSString* s) { return s ? std::string(s.UTF8String ? s.UTF8String : "") : std::string(); }

std::string bytes_of(NSData* d) { return d ? std::string((const char*)d.bytes, d.length) : std::string(); }

std::string error_of(NSError* e)
{
    if (!e)
        return std::string();
    const std::string what = text_of(e.localizedDescription);
    if ([e.domain isEqualToString:CBATTErrorDomain])
        return "GATT status " + std::to_string((long)e.code) + " (" + what + ")";
    return what.empty() ? text_of(e.domain) + " " + std::to_string((long)e.code) : what;
}

std::string uuid_of(CBUUID* u) { return u ? uuid(text_of(u.UUIDString)) : std::string(); }

// dil's full form -> the CBUUID CoreBluetooth compares with (16- and 32-bit base forms shortened); nil for a
// string CBUUID would throw on.
CBUUID* cbuuid_of(const std::string& in)
{
    std::string s = uuid(in);
    // A constant, not a std::string static: that is built on first use with no
    // lock in a DIL build (-fno-threadsafe-statics), and this runs on Core
    // Bluetooth's queue as well as the frame thread.
    static const char kBase[] = "-0000-1000-8000-00805f9b34fb";
    if (s.size() == 36 && s.compare(8, std::string::npos, kBase) == 0)
        s = s.compare(0, 4, "0000") == 0 ? s.substr(4, 4) : s.substr(0, 8);
    bool ok = s.size() == 4 || s.size() == 8 ? std::all_of(s.begin(), s.end(), is_hex) : uuid_shaped(s);
    if (!ok)
        return nil;
    return [CBUUID UUIDWithString:[NSString stringWithUTF8String:s.c_str()]];
}

std::string id_of(CBPeripheral* p) { return p ? upper(text_of(p.identifier.UUIDString)) : std::string(); }

CentralState state_of(CBManagerState s)
{
    switch (s)
    {
    case CBManagerStateResetting:    return CentralState::Resetting;
    case CBManagerStateUnsupported:  return CentralState::Unsupported;
    case CBManagerStateUnauthorized: return CentralState::Unauthorized;
    case CBManagerStatePoweredOff:   return CentralState::PoweredOff;
    case CBManagerStatePoweredOn:    return CentralState::PoweredOn;
    default:                         return CentralState::Unknown;
    }
}

class CBCentral : public Central
{
public:
    explicit CBCentral(dispatch_queue_t q) : q_(q) {}

    ~CBCentral() override
    {
        if (manager_)
        {
            if (manager_.isScanning)
                [manager_ stopScan];
            for (auto& kv : peers_)
            {
                CBPeripheral* p = kv.second.p;
                p.delegate      = nil;
                if (p.state == CBPeripheralStateConnected || p.state == CBPeripheralStateConnecting)
                    [manager_ cancelPeripheralConnection:p];
            }
            manager_.delegate = nil;
        }
        if (delegate_)
            delegate_->owner = nullptr;
    }

    void start(CentralSink* sink) override
    {
        sink_            = sink;
        delegate_        = [[DilBtCentralDelegate alloc] init];
        delegate_->owner = this;
        manager_ = [[CBCentralManager alloc] initWithDelegate:delegate_
                                                        queue:q_
                                                      options:@{ CBCentralManagerOptionShowPowerAlertKey : @NO }];
    }

    void scan(const std::vector<std::string>& services) override
    {
        NSMutableArray<CBUUID*>* list = nil;
        if (!services.empty())
        {
            list = [NSMutableArray array];
            for (const std::string& s : services)
                if (CBUUID* u = cbuuid_of(s))
                    [list addObject:u];
            if (list.count == 0)
                list = nil;
        }
        [manager_ scanForPeripheralsWithServices:list
                                         options:@{ CBCentralManagerScanOptionAllowDuplicatesKey : @YES }];
    }

    void stop_scan() override { [manager_ stopScan]; }

    bool retrieve(const std::string& id, std::string* name) override
    {
        auto it = peers_.find(id);
        if (it == peers_.end())
        {
            NSUUID* u = [[NSUUID alloc] initWithUUIDString:[NSString stringWithUTF8String:id.c_str()]];
            if (!u)
                return false;
            NSArray<CBPeripheral*>* found = [manager_ retrievePeripheralsWithIdentifiers:@[ u ]];
            if (found.count == 0)
                return false;
            it = remember(found[0]);
        }
        if (name)
            *name = text_of(it->second.p.name);
        return true;
    }

    void connect(const std::string& id) override
    {
        if (CBPeripheral* p = peripheral(id))
        {
            p.delegate = delegate_;
            [manager_ connectPeripheral:p options:nil];
        }
        else
            sink_->on_connect_failed(id, "unknown device");
    }

    void cancel(const std::string& id) override
    {
        if (CBPeripheral* p = peripheral(id))
            [manager_ cancelPeripheralConnection:p];
    }

    void discover_services(const std::string& id) override
    {
        if (CBPeripheral* p = peripheral(id))
            [p discoverServices:nil];
    }

    void discover_characteristics(const std::string& id, uint64_t service) override
    {
        auto it = peers_.find(id);
        if (it == peers_.end())
            return;
        auto s = it->second.services.find(service);
        if (s != it->second.services.end())
            [it->second.p discoverCharacteristics:nil forService:s->second];
    }

    void read(const std::string& id, uint64_t chr) override
    {
        if (CBCharacteristic* c = characteristic(id, chr))
            [c.service.peripheral readValueForCharacteristic:c];
        else
            sink_->on_value(id, chr, std::string(), "no such characteristic");
    }

    void write(const std::string& id, uint64_t chr, const std::string& value, bool with_response) override
    {
        CBCharacteristic* c = characteristic(id, chr);
        if (!c)
        {
            if (with_response)
                sink_->on_wrote(id, chr, "no such characteristic");
            return;
        }
        NSData* d = [NSData dataWithBytes:value.data() length:value.size()];
        [c.service.peripheral writeValue:d
                       forCharacteristic:c
                                    type:with_response ? CBCharacteristicWriteWithResponse
                                                       : CBCharacteristicWriteWithoutResponse];
    }

    bool can_write_without_response(const std::string& id) override
    {
        CBPeripheral* p = peripheral(id);
        return p && p.canSendWriteWithoutResponse;
    }

    int max_write(const std::string& id, bool with_response) override
    {
        CBPeripheral* p = peripheral(id);
        if (!p)
            return 20;
        return (int)[p maximumWriteValueLengthForType:with_response ? CBCharacteristicWriteWithResponse
                                                                     : CBCharacteristicWriteWithoutResponse];
    }

    void set_notify(const std::string& id, uint64_t chr, bool on) override
    {
        if (CBCharacteristic* c = characteristic(id, chr))
            [c.service.peripheral setNotifyValue:on forCharacteristic:c];
        else
            sink_->on_notify_state(id, chr, on, "no such characteristic");
    }

    void read_rssi(const std::string& id) override
    {
        if (CBPeripheral* p = peripheral(id))
            [p readRSSI];
        else
            sink_->on_rssi(id, 0, "unknown device");
    }

    // ---- from the delegate (the queue) ----

    void did_update_state()
    {
        const CBManagerState st = manager_.state;
        if (st != CBManagerStatePoweredOn)
        {
            // Off drops every connection and its GATT objects; below Off (resetting, unauthorized, ...) every
            // CBPeripheral this manager handed out is invalid too and must be retrieved or scanned again.
            if (st == CBManagerStatePoweredOff)
                for (auto& kv : peers_)
                {
                    kv.second.services.clear();
                    kv.second.chars.clear();
                }
            else
                peers_.clear();
        }
        sink_->on_state(state_of(st));
    }

    void did_discover(CBPeripheral* p, NSDictionary<NSString*, id>* adv, NSNumber* rssi)
    {
        prune();
        remember(p);
        AdvertInfo a;
        a.id = id_of(p);
        NSString* local = adv[CBAdvertisementDataLocalNameKey];
        a.name          = [local isKindOfClass:[NSString class]] ? text_of(local) : text_of(p.name);
        if (a.name.empty())
            a.name = text_of(p.name);
        const int r = rssi.intValue;
        a.rssi      = r == 127 ? 0 : r;
        NSNumber* conn = adv[CBAdvertisementDataIsConnectable];
        a.connectable  = [conn isKindOfClass:[NSNumber class]] ? conn.boolValue : true;
        for (NSString* key in @[ CBAdvertisementDataServiceUUIDsKey, CBAdvertisementDataOverflowServiceUUIDsKey ])
        {
            NSArray* list = adv[key];
            if (![list isKindOfClass:[NSArray class]])
                continue;
            for (id u in list)
                if ([u isKindOfClass:[CBUUID class]])
                {
                    const std::string s = uuid_of(u);
                    if (std::find(a.services.begin(), a.services.end(), s) == a.services.end())
                        a.services.push_back(s);
                }
        }
        NSData* m = adv[CBAdvertisementDataManufacturerDataKey];
        if ([m isKindOfClass:[NSData class]] && m.length >= 2)
        {
            const uint8_t* b    = (const uint8_t*)m.bytes;
            a.manufacturer_id   = b[0] | (b[1] << 8);
            a.manufacturer_data = std::string((const char*)b + 2, m.length - 2);
        }
        sink_->on_advert(a);
    }

    void did_connect(CBPeripheral* p) { sink_->on_connected(id_of(p)); }

    void did_fail_to_connect(CBPeripheral* p, NSError* e)
    {
        sink_->on_connect_failed(id_of(p), e ? error_of(e) : std::string("connect failed"));
    }

    void did_disconnect(CBPeripheral* p, NSError* e)
    {
        auto it = peers_.find(id_of(p));
        if (it != peers_.end())
        {
            it->second.services.clear();
            it->second.chars.clear();
        }
        sink_->on_disconnected(id_of(p), error_of(e));
    }

    void did_discover_services(CBPeripheral* p, NSError* e)
    {
        const std::string id = id_of(p);
        std::vector<ServiceInfo> list;
        auto it = peers_.find(id);
        if (it == peers_.end())
            return;
        it->second.services.clear();
        it->second.chars.clear();
        if (!e)
            for (CBService* s in p.services)
            {
                const uint64_t h           = next_handle_++;
                it->second.services[h]     = s;
                ServiceInfo si;
                si.handle = h;
                si.uuid   = uuid_of(s.UUID);
                list.push_back(si);
            }
        sink_->on_services(id, list, error_of(e));
    }

    void did_discover_characteristics(CBPeripheral* p, CBService* s, NSError* e)
    {
        const std::string id = id_of(p);
        auto it              = peers_.find(id);
        if (it == peers_.end())
            return;
        uint64_t sh = 0;
        for (auto& kv : it->second.services)
            if (kv.second == s)
                sh = kv.first;
        if (!sh)
            return;
        std::vector<CharInfo> list;
        if (!e)
            for (CBCharacteristic* c in s.characteristics)
            {
                const uint64_t h      = next_handle_++;
                it->second.chars[h]   = c;
                CharInfo ci;
                ci.handle     = h;
                ci.uuid       = uuid_of(c.UUID);
                ci.properties = (int)(c.properties & 0xff);
                list.push_back(ci);
            }
        sink_->on_characteristics(id, sh, list, error_of(e));
    }

    void did_update_value(CBPeripheral* p, CBCharacteristic* c, NSError* e)
    {
        const std::string id = id_of(p);
        if (uint64_t h = handle_of(id, c))
            sink_->on_value(id, h, bytes_of(c.value), error_of(e));
    }

    void did_write(CBPeripheral* p, CBCharacteristic* c, NSError* e)
    {
        const std::string id = id_of(p);
        if (uint64_t h = handle_of(id, c))
            sink_->on_wrote(id, h, error_of(e));
    }

    void did_update_notify(CBPeripheral* p, CBCharacteristic* c, NSError* e)
    {
        const std::string id = id_of(p);
        if (uint64_t h = handle_of(id, c))
            sink_->on_notify_state(id, h, c.isNotifying, error_of(e));
    }

    void did_read_rssi(CBPeripheral* p, NSNumber* rssi, NSError* e)
    {
        sink_->on_rssi(id_of(p), rssi ? rssi.intValue : 0, error_of(e));
    }

    void ready_to_write(CBPeripheral* p) { sink_->on_ready_to_write(id_of(p)); }

private:
    struct Peer
    {
        CBPeripheral*                          p = nil;
        std::map<uint64_t, CBService*>         services;
        std::map<uint64_t, CBCharacteristic*> chars;
    };

    std::map<std::string, Peer>::iterator remember(CBPeripheral* p)
    {
        const std::string id = id_of(p);
        auto it              = peers_.find(id);
        if (it == peers_.end())
        {
            it            = peers_.emplace(id, Peer()).first;
            it->second.p  = p;
        }
        return it;
    }

    // A long scan in a busy room returns thousands of peripherals: keep the ones in use.
    void prune()
    {
        if (peers_.size() < 1024)
            return;
        for (auto it = peers_.begin(); it != peers_.end();)
            if (it->second.p.state == CBPeripheralStateDisconnected && it->second.services.empty())
                it = peers_.erase(it);
            else
                ++it;
    }

    CBPeripheral* peripheral(const std::string& id)
    {
        auto it = peers_.find(id);
        return it == peers_.end() ? nil : it->second.p;
    }

    CBCharacteristic* characteristic(const std::string& id, uint64_t h)
    {
        auto it = peers_.find(id);
        if (it == peers_.end())
            return nil;
        auto c = it->second.chars.find(h);
        return c == it->second.chars.end() ? nil : c->second;
    }

    uint64_t handle_of(const std::string& id, CBCharacteristic* c)
    {
        auto it = peers_.find(id);
        if (it == peers_.end())
            return 0;
        for (auto& kv : it->second.chars)
            if (kv.second == c)
                return kv.first;
        return 0;
    }

    dispatch_queue_t            q_;
    CentralSink*                sink_     = nullptr;
    CBCentralManager*           manager_  = nil;
    DilBtCentralDelegate*       delegate_ = nil;
    std::map<std::string, Peer> peers_;
    uint64_t                    next_handle_ = 1;
};

} // namespace
} // namespace apple
} // namespace bt
} // namespace dil

@implementation DilBtCentralDelegate

- (void)centralManagerDidUpdateState:(CBCentralManager*)central
{
    (void)central;
    if (owner)
        owner->did_update_state();
}

- (void)centralManager:(CBCentralManager*)central
    didDiscoverPeripheral:(CBPeripheral*)peripheral
        advertisementData:(NSDictionary<NSString*, id>*)advertisementData
                     RSSI:(NSNumber*)RSSI
{
    (void)central;
    if (owner)
        owner->did_discover(peripheral, advertisementData, RSSI);
}

- (void)centralManager:(CBCentralManager*)central didConnectPeripheral:(CBPeripheral*)peripheral
{
    (void)central;
    if (owner)
        owner->did_connect(peripheral);
}

- (void)centralManager:(CBCentralManager*)central
    didFailToConnectPeripheral:(CBPeripheral*)peripheral
                         error:(NSError*)error
{
    (void)central;
    if (owner)
        owner->did_fail_to_connect(peripheral, error);
}

- (void)centralManager:(CBCentralManager*)central
    didDisconnectPeripheral:(CBPeripheral*)peripheral
                      error:(NSError*)error
{
    (void)central;
    if (owner)
        owner->did_disconnect(peripheral, error);
}

- (void)peripheral:(CBPeripheral*)peripheral didDiscoverServices:(NSError*)error
{
    if (owner)
        owner->did_discover_services(peripheral, error);
}

- (void)peripheral:(CBPeripheral*)peripheral
    didDiscoverCharacteristicsForService:(CBService*)service
                                   error:(NSError*)error
{
    if (owner)
        owner->did_discover_characteristics(peripheral, service, error);
}

- (void)peripheral:(CBPeripheral*)peripheral
    didUpdateValueForCharacteristic:(CBCharacteristic*)characteristic
                              error:(NSError*)error
{
    if (owner)
        owner->did_update_value(peripheral, characteristic, error);
}

- (void)peripheral:(CBPeripheral*)peripheral
    didWriteValueForCharacteristic:(CBCharacteristic*)characteristic
                             error:(NSError*)error
{
    if (owner)
        owner->did_write(peripheral, characteristic, error);
}

- (void)peripheral:(CBPeripheral*)peripheral
    didUpdateNotificationStateForCharacteristic:(CBCharacteristic*)characteristic
                                          error:(NSError*)error
{
    if (owner)
        owner->did_update_notify(peripheral, characteristic, error);
}

- (void)peripheral:(CBPeripheral*)peripheral didReadRSSI:(NSNumber*)RSSI error:(NSError*)error
{
    if (owner)
        owner->did_read_rssi(peripheral, RSSI, error);
}

- (void)peripheralIsReadyToSendWriteWithoutResponse:(CBPeripheral*)peripheral
{
    if (owner)
        owner->ready_to_write(peripheral);
}

@end

namespace dil {
namespace bt {
namespace apple {
namespace {

//-----------------------------------------------------------------------------
// The Hub: frame thread
//-----------------------------------------------------------------------------

void Hub::ensure()
{
    std::unique_lock<std::mutex> l(m_);
    if (!started_)
    {
        started_ = true;
        settled_ = false;
        usage_ok_ = platform_.usage_present ? platform_.usage_present() : default_usage_present();
        if (!usage_ok_)
        {
            // Never create a CBCentralManager: TCC would kill the process.
            log_error(kTag, "%s", kNoUsage);
            settled_ = true;
            power_.store((int)Power::Unsupported);
            last_power_ = Power::Unsupported;
            return;
        }
        auto make = platform_.make_central;
        dispatch_queue_t q = q_;
        run_on(q_, [this, make, q] {
            central_ = make ? make(q) : std::unique_ptr<Central>(new CBCentral(q));
            if (central_)
                central_->start(this);
            else
                on_state(CentralState::Unsupported);
        });
        // The first answer waits for the manager's first state (CoreBluetooth says within milliseconds). Only
        // the first: while the TCC prompt is up the state stays Unknown, and later calls answer Off at once.
        cv_.wait_for(l, std::chrono::milliseconds(1000), [this] { return settled_; });
    }
}

Authorization Hub::authorization()
{
    std::function<Authorization()> f;
    {
        std::lock_guard<std::mutex> l(m_);
        f = platform_.authorization;
    }
    return f ? f() : default_authorization();
}

void Hub::add_access_waiter(std::function<void(bool)> fn)
{
    {
        std::lock_guard<std::mutex> l(m_);
        if (!settled_ || last_state_ == CentralState::Resetting)
        {
            access_waiters_.push_back(std::move(fn));
            return;
        }
    }
    // Already settled: the answer is the authorization now.
    const bool granted = authorization() == Authorization::Allowed;
    dil::after(0, [fn, granted] { fn(granted); });
}

void Hub::reset()
{
    bool started;
    {
        std::lock_guard<std::mutex> l(m_);
        started = started_;
    }
    if (started)
        run_sync(q_, [this] {
            ++epoch_;
            for (auto& s : sessions_)
                s->phase = Session::Dead;
            sessions_.clear();
            scans_.clear();
            cancelling_.clear();
            late_cancels_.clear();
            scanning_ = false;
            scan_filter_.clear();
            central_.reset();
            cstate_ = CentralState::Unknown;
        });
    std::lock_guard<std::mutex> l(m_);
    started_ = settled_ = false;
    usage_ok_   = true;
    last_state_ = CentralState::Unknown;
    access_waiters_.clear();
    power_.store((int)Power::Unsupported);
    last_power_ = Power::Unsupported;
}

//-----------------------------------------------------------------------------
// The Hub: the adapter (queue)
//-----------------------------------------------------------------------------

void Hub::publish(CentralState s)
{
    const Power p = power_of(s);
    std::function<void(Power)>             cb;
    std::vector<std::function<void(bool)>> waiters;
    bool changed = false;
    {
        std::lock_guard<std::mutex> l(m_);
        changed     = p != last_power_;
        last_power_ = p;
        last_state_ = s;
        power_.store((int)p);
        cb = power_cb_;
        if (s != CentralState::Unknown)
        {
            settled_ = true;
            if (s != CentralState::Resetting)
                waiters.swap(access_waiters_);
        }
    }
    cv_.notify_all();
    if (changed && cb)
        dil::post([cb, p] { cb(p); });
    if (!waiters.empty())
    {
        const bool granted = s != CentralState::Unauthorized && authorization() == Authorization::Allowed;
        for (auto& w : waiters)
            dil::post([w, granted] { w(granted); });
    }
}

void Hub::on_state(CentralState s)
{
    const CentralState was = cstate_;
    cstate_ = s;
    publish(s);
    if (s == was)
        return;
    const std::string why = state_error(s);
    if (!why.empty())
    {
        fail_everything(why);
        return;
    }
    if (s == CentralState::Resetting)
    {
        // CoreBluetooth drops every connection and the scan; scans resume when it is back.
        scanning_ = false;
        auto ss   = sessions_;
        for (auto& x : ss)
            if (x->linked())
                end_session(x, "disconnected", true);
        return;
    }
    if (s == CentralState::PoweredOn)
    {
        scanning_ = false;   // whatever ran before is gone
        update_scan();
        kick_waiting(std::string(), Session::Waiting);
    }
}

// The adapter can no longer be used: every scan and every link ends with `why`.
void Hub::fail_everything(const std::string& why)
{
    auto subs = scans_;
    scans_.clear();
    scanning_ = false;
    scan_filter_.clear();
    for (auto& kv : subs)
    {
        auto owner = kv.second.owner;
        dil::post([owner, why] {
            if (auto p = owner.lock())
                p->stopped(why);
        });
    }
    cancelling_.clear();
    late_cancels_.clear();   // the adapter's connections are gone, answers and all
    auto ss = sessions_;
    for (auto& s : ss)
        end_session(s, why, true);
}

//-----------------------------------------------------------------------------
// The Hub: scanning (queue)
//-----------------------------------------------------------------------------

// One CoreBluetooth scan for every Scan and every link hunting for its device. The filter goes to CoreBluetooth
// only when every Scan has one (and no link is hunting); each Scan filters its own adverts regardless.
void Hub::update_scan()
{
    if (!central_ || cstate_ != CentralState::PoweredOn)
        return;
    bool hunting = false;
    for (auto& s : sessions_)
        hunting = hunting || s->phase == Session::Hunting;
    const bool want = hunting || !scans_.empty();
    if (!want)
    {
        if (scanning_)
            central_->stop_scan();
        scanning_ = false;
        scan_filter_.clear();
        return;
    }
    std::vector<std::string> filter;
    bool all_filtered = !hunting;
    for (auto& kv : scans_)
    {
        if (kv.second.services.empty())
            all_filtered = false;
        for (const std::string& u : kv.second.services)
            if (std::find(filter.begin(), filter.end(), u) == filter.end())
                filter.push_back(u);
    }
    if (!all_filtered)
        filter.clear();
    std::sort(filter.begin(), filter.end());
    if (scanning_ && filter == scan_filter_)
        return;
    scanning_    = true;
    scan_filter_ = filter;
    central_->scan(filter);
}

void Hub::start_scan(int id, ScanSub sub)
{
    const std::string why = state_error(cstate_);
    if (!central_ || !why.empty())
    {
        auto owner = sub.owner;
        const std::string w = central_ ? why : std::string(kUnsupported);
        dil::post([owner, w] {
            if (auto p = owner.lock())
                p->stopped(w);
        });
        return;
    }
    for (std::string& u : sub.services)
        u = uuid(u);
    scans_[id] = std::move(sub);
    update_scan();   // waits for PoweredOn when the adapter has not settled
}

void Hub::stop_scan(int id)
{
    if (scans_.erase(id))
        update_scan();
}

void Hub::on_advert(const AdvertInfo& in)
{
    // A link hunting for this identifier connects now.
    bool found = false;
    for (auto& s : sessions_)
        if (s->phase == Session::Hunting && s->id == in.id)
        {
            s->phase = Session::Connecting;
            central_->connect(s->id);
            found = true;
        }
    if (found)
        update_scan();

    Advert a;
    a.address           = in.id;
    a.name              = in.name;
    a.rssi              = in.rssi;
    a.connectable       = in.connectable;
    a.services          = in.services;
    a.manufacturer_id   = in.manufacturer_id;
    a.manufacturer_data = in.manufacturer_data;
    for (auto& kv : scans_)
    {
        const ScanSub& sub = kv.second;
        if (!sub.services.empty())
        {
            bool hit = false;
            for (const std::string& w : sub.services)
                hit = hit || std::find(a.services.begin(), a.services.end(), w) != a.services.end();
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

//-----------------------------------------------------------------------------
// The Hub: links (queue)
//-----------------------------------------------------------------------------

std::shared_ptr<Session> Hub::linked_session(const std::string& id) const
{
    for (auto& s : sessions_)
        if (s->id == id && s->linked())
            return s;
    return nullptr;
}

void Hub::begin_connect(const std::shared_ptr<Session>& s)
{
    if (!s->live())   // closed before it got here
        return;
    sessions_.push_back(s);
    if (!central_)
        return end_session(s, kUnsupported, true);
    for (auto& o : sessions_)
        if (o != s && o->live() && o->id == s->id)
            return end_session(s, "already connected to this device (one Gatt per device)", true);
    const uint64_t epoch = epoch_;
    std::weak_ptr<Session> w = s;
    run_after(q_, s->opt.connect_timeout_ms > 0 ? s->opt.connect_timeout_ms : 20000, [this, w, epoch] {
        auto x = w.lock();
        if (!x || epoch != epoch_ || !x->live() || x->phase == Session::Ready)
            return;
        if (x->linked())
            cancel_link(x->id);
        const bool hunting = x->phase == Session::Hunting;
        end_session(x, x->phase == Session::Hunting ? "unknown device " + x->id + " (not heard before the timeout)"
                                                     : std::string("timed out"),
                    true);
        if (hunting)
            update_scan();
    });
    attempt(s);
}

void Hub::attempt(const std::shared_ptr<Session>& s)
{
    const std::string why = state_error(cstate_);
    if (!why.empty())
        return end_session(s, why, true);
    if (cstate_ != CentralState::PoweredOn)
    {
        s->phase = Session::Waiting;   // kick_waiting() on PoweredOn
        return;
    }
    if (cancelling_.count(s->id))
    {
        s->phase = Session::WaitingCancel;   // kick_waiting() when that cancel's didDisconnect comes
        return;
    }
    if (central_->retrieve(s->id, nullptr))
    {
        s->phase = Session::Connecting;
        central_->connect(s->id);
        return;
    }
    if (!uuid_shaped(s->id))
        return end_session(s,
                           "unknown device " + s->id +
                               " (a Mac knows a device by a per-host identifier, not its address: scan for it)",
                           true);
    // Not known to this host yet: the scan-match fallback.
    s->phase = Session::Hunting;
    update_scan();
}

void Hub::kick_waiting(const std::string& id, Session::Phase phase)
{
    auto ss = sessions_;
    for (auto& s : ss)
        if (s->phase == phase && (id.empty() || s->id == id))
            attempt(s);
}

void Hub::end_session(const std::shared_ptr<Session>& s, const std::string& why, bool tell)
{
    sessions_.erase(std::remove(sessions_.begin(), sessions_.end(), s), sessions_.end());
    if (!s->live())
        return;
    s->phase = Session::Dead;
    std::weak_ptr<GattImpl> owner = s->owner;
    std::deque<Op> ops;
    ops.swap(s->ops);
    if (s->busy)
    {
        s->busy = false;
        ops.push_front(std::move(s->inflight));
        s->inflight = Op();
    }
    s->subscribed.clear();
    for (Op& op : ops)
    {
        Done d = std::move(op.done);
        if (!d)
            continue;
        dil::post([owner, d] {
            if (auto g = owner.lock())
                g->complete(d, failed("disconnected"));
        });
    }
    if (tell)
        dil::post([owner, why] {
            if (auto g = owner.lock())
                g->closed_by_device(why);
        });
}

// cancelPeripheralConnection:, remembered so that a connect to the same device waits for this cancel's
// didDisconnect (or for 1.5 s, should CoreBluetooth send none -- a pending connect's cancel may not).
void Hub::cancel_link(const std::string& id)
{
    if (!central_)
        return;
    central_->cancel(id);
    const uint64_t gen   = ++cancel_gen_;
    cancelling_[id]      = gen;
    const uint64_t epoch = epoch_;
    run_after(q_, 1500, [this, id, gen, epoch] {
        if (epoch != epoch_)
            return;
        auto it = cancelling_.find(id);
        if (it == cancelling_.end() || it->second != gen)
            return;
        cancelling_.erase(it);
        ++late_cancels_[id];   // its answer, should it still come, is not the next link's
        kick_waiting(id, Session::WaitingCancel);
    });
}

void Hub::request_disconnect(const std::shared_ptr<Session>& s)
{
    if (!s->live())
        return;
    const bool hunting = s->phase == Session::Hunting;
    if (s->linked())
        cancel_link(s->id);
    end_session(s, std::string(), false);
    if (hunting)
        update_scan();
}

void Hub::on_connected(const std::string& id)
{
    auto s = linked_session(id);
    if (!s || s->phase != Session::Connecting)
        return;
    s->phase = Session::Discovering;
    s->services.clear();
    s->service_index.clear();
    s->chrs.clear();
    central_->discover_services(id);
}

void Hub::on_connect_failed(const std::string& id, const std::string& error)
{
    auto s = linked_session(id);
    if (!s || s->phase != Session::Connecting)
        return;
    if (s->retries_left-- > 0)
    {
        central_->connect(id);
        return;
    }
    end_session(s, error.empty() ? std::string("connect failed") : error, true);
}

void Hub::on_disconnected(const std::string& id, const std::string& error)
{
    auto c = cancelling_.find(id);
    if (c != cancelling_.end())
    {
        // Our own cancel's answer: whoever waited on it may connect now.
        cancelling_.erase(c);
        kick_waiting(id, Session::WaitingCancel);
        return;
    }
    // A cancel's answer that came after its wait ran out: an error-free
    // disconnect is our own (CentralSink), and a link to the device made
    // since must not end with it.
    if (error.empty())
    {
        auto l = late_cancels_.find(id);
        if (l != late_cancels_.end())
        {
            if (--l->second <= 0)
                late_cancels_.erase(l);
            return;
        }
    }
    auto s = linked_session(id);
    if (!s)
        return;
    if (!error.empty())
        log_info(kTag, "%s disconnected: %s", id.c_str(), error.c_str());
    end_session(s, "disconnected", true);
}

void Hub::on_services(const std::string& id, const std::vector<ServiceInfo>& list, const std::string& error)
{
    auto s = linked_session(id);
    if (!s || s->phase != Session::Discovering)
        return;
    if (!error.empty())
    {
        cancel_link(id);
        return end_session(s, "service discovery failed: " + error, true);
    }
    for (const ServiceInfo& si : list)
    {
        Service svc;
        svc.uuid                   = si.uuid;
        s->service_index[si.handle] = s->services.size();
        s->services.push_back(svc);
    }
    s->discovering = (int)list.size();
    if (list.empty())
        return finish_ready(s);
    for (const ServiceInfo& si : list)
        central_->discover_characteristics(id, si.handle);
}

void Hub::on_characteristics(const std::string& id, uint64_t service, const std::vector<CharInfo>& list,
                             const std::string& error)
{
    auto s = linked_session(id);
    if (!s || s->phase != Session::Discovering)
        return;
    auto it = s->service_index.find(service);
    if (it == s->service_index.end())
        return;
    if (!error.empty())
    {
        cancel_link(id);
        return end_session(s, "characteristic discovery failed: " + error, true);
    }
    Service& svc = s->services[it->second];
    for (const CharInfo& ci : list)
    {
        Characteristic c;
        c.uuid       = ci.uuid;
        c.properties = ci.properties;
        svc.characteristics.push_back(c);
        ChrRec r;
        r.handle = ci.handle;
        r.svc    = svc.uuid;
        r.uuid   = ci.uuid;
        r.props  = ci.properties;
        s->chrs.push_back(r);
    }
    if (--s->discovering == 0)
        finish_ready(s);
}

void Hub::finish_ready(const std::shared_ptr<Session>& s)
{
    s->phase       = Session::Ready;
    const int mtu  = central_->max_write(s->id, false) + 3;
    std::weak_ptr<GattImpl> owner = s->owner;
    std::vector<Service>    services = s->services;
    dil::post([owner, services, mtu] {
        if (auto g = owner.lock())
            g->became_ready(services, mtu);
    });
    pump(s);
}

//-----------------------------------------------------------------------------
// The Hub: operations (queue), one at a time per link
//-----------------------------------------------------------------------------

void Hub::submit(const std::shared_ptr<Session>& s, Op op)
{
    if (!s->live())
    {
        std::weak_ptr<GattImpl> owner = s->owner;
        Done d = std::move(op.done);
        if (d)
            dil::post([owner, d] {
                if (auto g = owner.lock())
                    g->complete(d, failed("disconnected"));
            });
        return;
    }
    s->ops.push_back(std::move(op));
    pump(s);
}

void Hub::pump(const std::shared_ptr<Session>& s)
{
    if (s->busy || s->phase != Session::Ready || s->ops.empty())
        return;
    s->inflight = std::move(s->ops.front());
    s->ops.pop_front();
    s->busy                 = true;
    s->inflight_chr         = 0;
    s->inflight_waits_ready = false;
    const uint64_t gen      = ++s->op_gen;
    const uint64_t epoch    = epoch_;
    std::weak_ptr<Session> w = s;
    run_after(q_, s->opt.op_timeout_ms > 0 ? s->opt.op_timeout_ms : 10000, [this, w, gen, epoch] {
        auto x = w.lock();
        if (x && epoch == epoch_ && x->busy && x->op_gen == gen && x->live())
            complete_op(x, failed("timed out"));
    });
    run_op(s);
}

void Hub::complete_op(const std::shared_ptr<Session>& s, const Result& r)
{
    if (!s->busy)
        return;
    Done d = std::move(s->inflight.done);
    s->inflight             = Op();
    s->busy                 = false;
    s->inflight_chr         = 0;
    s->inflight_waits_ready = false;
    std::weak_ptr<GattImpl> owner = s->owner;
    if (d)
        dil::post([owner, d, r] {
            if (auto g = owner.lock())
                g->complete(d, r);
        });
    pump(s);
}

void Hub::run_op(const std::shared_ptr<Session>& s)
{
    Op& op = s->inflight;
    if (op.kind == Op::Mtu)
    {
        Result r;
        r.ok     = true;
        r.number = central_->max_write(s->id, false) + 3;
        return complete_op(s, r);
    }
    if (op.kind == Op::Rssi)
    {
        central_->read_rssi(s->id);
        return;
    }
    const ChrRec* c = s->find(op.svc, op.chr);
    if (!c)
        return complete_op(s, failed("no such characteristic"));
    s->inflight_chr = c->handle;
    if (op.kind == Op::Read)
    {
        central_->read(s->id, c->handle);
    }
    else if (op.kind == Op::Write)
    {
        const bool with_response =
            op.type == WriteType::WithResponse || (op.type == WriteType::Default && (c->props & kWrite));
        if (with_response)
        {
            central_->write(s->id, c->handle, op.value, true);
            return;
        }
        op.type = WriteType::NoResponse;
        const int max = central_->max_write(s->id, false);
        if ((int)op.value.size() > max)
            return complete_op(s, failed("value too long for a write without response (" +
                                         std::to_string(op.value.size()) + " bytes, at most " +
                                         std::to_string(max) + ")"));
        if (!central_->can_write_without_response(s->id))
        {
            s->inflight_waits_ready = true;   // on_ready_to_write sends it
            return;
        }
        central_->write(s->id, c->handle, op.value, false);
        Result r;
        r.ok = true;
        complete_op(s, r);
    }
    else if (op.kind == Op::Subscribe)
    {
        if (op.on && !(c->props & (kNotify | kIndicate)))
            return complete_op(s, failed("the characteristic cannot notify"));
        if (op.on)
            s->subscribed.insert(c->handle);   // a value that races the answer is still a notification
        central_->set_notify(s->id, c->handle, op.on);
    }
}

void Hub::on_value(const std::string& id, uint64_t chr, const std::string& value, const std::string& error)
{
    auto s = linked_session(id);
    if (!s || s->phase != Session::Ready)
        return;
    if (s->busy && s->inflight.kind == Op::Read && s->inflight_chr == chr)
    {
        Result r;
        r.ok    = error.empty();
        r.value = r.ok ? value : std::string();
        r.error = error;
        return complete_op(s, r);
    }
    if (!error.empty() || !s->subscribed.count(chr))
        return;
    const ChrRec* c = s->by_handle(chr);
    if (!c)
        return;
    std::weak_ptr<GattImpl> owner = s->owner;
    const std::string svc = c->svc, cu = c->uuid;
    dil::post([owner, svc, cu, value] {
        if (auto g = owner.lock())
            g->notified(svc, cu, value);
    });
}

void Hub::on_wrote(const std::string& id, uint64_t chr, const std::string& error)
{
    auto s = linked_session(id);
    if (!s || !s->busy || s->inflight.kind != Op::Write || s->inflight_chr != chr || s->inflight_waits_ready)
        return;
    Result r;
    r.ok    = error.empty();
    r.error = error;
    complete_op(s, r);
}

void Hub::on_notify_state(const std::string& id, uint64_t chr, bool on, const std::string& error)
{
    auto s = linked_session(id);
    if (!s || !s->busy || s->inflight.kind != Op::Subscribe || s->inflight_chr != chr)
        return;
    Result r;
    r.ok    = error.empty();
    r.error = error;
    if (!r.ok || !on)
        s->subscribed.erase(chr);
    complete_op(s, r);
}

void Hub::on_rssi(const std::string& id, int rssi, const std::string& error)
{
    auto s = linked_session(id);
    if (!s || !s->busy || s->inflight.kind != Op::Rssi)
        return;
    Result r;
    r.ok     = error.empty();
    r.number = r.ok ? rssi : 0;
    r.error  = error;
    complete_op(s, r);
}

void Hub::on_ready_to_write(const std::string& id)
{
    auto s = linked_session(id);
    if (!s || !s->busy || !s->inflight_waits_ready)
        return;
    if (!central_->can_write_without_response(id))
        return;
    central_->write(id, s->inflight_chr, s->inflight.value, false);
    Result r;
    r.ok = true;
    complete_op(s, r);
}

} // namespace

//-----------------------------------------------------------------------------
// Test hooks
//-----------------------------------------------------------------------------

void set_platform(Platform p) { hub().set_platform(std::move(p)); }

void reset() { hub().reset(); }

} // namespace apple

//-----------------------------------------------------------------------------
// Frame-thread handles, continued
//-----------------------------------------------------------------------------

using apple::hub;

void apple::ScanImpl::stop()
{
    if (!live)
        return;
    live = false;
    timer.cancel();
    const int i = id;
    hub().run([i] { hub().stop_scan(i); });
}

void apple::GattImpl::queue(Op op)
{
    if (closed || !session)
    {
        // The device dropped the link (closed_by_device() has run): the call
        // still gets its one answer, as dil_bt.h promises and the other
        // backends give it. It got none here, so an app waiting on a read
        // issued from its on_closed waited for ever.
        if (!app_closed && op.done)
        {
            std::weak_ptr<GattImpl> self = weak_from_this();
            Done                    d    = std::move(op.done);
            dil::post([self, d] {
                if (auto g = self.lock())
                    g->complete(d, failed("disconnected"));
            });
        }
        return;
    }
    auto s = session;
    hub().run([s, op]() mutable { hub().submit(s, std::move(op)); });
}

void apple::GattImpl::close()
{
    app_closed = true;   // after the device's drop too: nothing more comes back
    if (closed)
        return;
    closed = true;
    st     = State::Closed;
    if (session)
    {
        auto s = session;
        session.reset();
        hub().run([s] { hub().request_disconnect(s); });
    }
}

//-----------------------------------------------------------------------------
// dil_bt.h
//-----------------------------------------------------------------------------

Power power() { return hub().power_now(); }

void on_power_changed(std::function<void(Power)> fn) { hub().set_power_cb(std::move(fn)); }

// There is no API for an app to switch a Mac's Bluetooth on (CBCentralManagerOptionShowPowerAlertKey is iOS's).
bool request_power_on() { return false; }

std::vector<std::string> access_permissions() { return {}; }

bool has_access()
{
    return hub().usage_ok() && hub().authorization() == apple::Authorization::Allowed;
}

void request_access(std::function<void(bool)> done)
{
    if (!done)
        return;
    if (!hub().usage_ok())
    {
        dil::after(0, [done] { done(false); });
        return;
    }
    const apple::Authorization a = hub().authorization();
    if (a != apple::Authorization::NotDetermined)
    {
        const bool granted = a == apple::Authorization::Allowed;
        dil::after(0, [done, granted] { done(granted); });
        return;
    }
    // Not asked yet: the manager (ensure() made it) is showing the prompt; the answer is its next settled state.
    hub().add_access_waiter(std::move(done));
}

bool scan_needs_location_on() { return false; }

std::vector<Device> paired() { return {}; }

std::shared_ptr<Scan> Scan::start(const ScanOptions& options, std::function<void(const Advert&)> on_found,
                                  std::function<void(const std::string&)> on_stopped)
{
    auto s        = std::make_shared<apple::ScanImpl>();
    s->on_found   = std::move(on_found);
    s->on_stopped = std::move(on_stopped);
    std::weak_ptr<apple::ScanImpl> w = s;
    if (!hub().usage_ok())
    {
        dil::after(0, [w] {
            if (auto p = w.lock())
                p->stopped(apple::kNoUsage);
        });
        return s;
    }
    static int next = 1;
    s->id = next++;
    apple::ScanSub sub;
    sub.owner    = s;
    sub.services = options.services;
    sub.filter   = std::make_shared<AdvertFilter>(options.every_advert);
    const int id = s->id;
    hub().run([id, sub]() mutable { hub().start_scan(id, std::move(sub)); });
    if (options.duration_ms > 0)
        s->timer = dil::after(options.duration_ms, [w] {
            if (auto p = w.lock())
                if (p->live)
                {
                    p->stop();
                    if (p->on_stopped)
                        p->on_stopped("");
                }
        });
    return s;
}

std::shared_ptr<Gatt> Gatt::connect(const std::string& address, const GattOptions& options, GattEvents events)
{
    auto g    = std::make_shared<apple::GattImpl>();
    g->addr   = address;
    g->events = std::move(events);
    std::weak_ptr<apple::GattImpl> w = g;
    if (!hub().usage_ok())
    {
        g->st = State::Connecting;
        dil::after(0, [w] {
            if (auto p = w.lock())
                p->closed_by_device(apple::kNoUsage);
        });
        return g;
    }
    auto s          = std::make_shared<apple::Session>();
    s->id           = apple::upper(address);
    s->opt          = options;
    s->retries_left = options.retries;
    s->owner        = g;
    g->session      = s;
    hub().run([s] { hub().begin_connect(s); });
    return g;
}

//-----------------------------------------------------------------------------
// Classic: a stub on the Mac (decision 16), what dil_bt_none.cpp says
//-----------------------------------------------------------------------------

namespace {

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
    State                 state() const override { return State::Closed; }
    bool                  send(const std::string&) override { return false; }
    void                  close() override { token.reset(); }
    std::shared_ptr<bool> token = std::make_shared<bool>(true);
};

} // namespace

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
            on_finished(apple::kUnsupported);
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
            on_closed(apple::kUnsupported);
    });
    return r;
}

} // namespace bt
} // namespace dil
