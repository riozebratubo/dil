#pragma once

// What btprobe.dil's `native { }` blocks reach for: the whole of the probe's
// Bluetooth code, as templates over the screen so nothing here names the
// generated class. Every dil::bt callback runs on the frame thread, so each
// one writes the screen's properties exactly as an onClicked would.
//
// The screen lives for the process, so `&s` is safe to keep in a callback.

#include "dil/bt/dil_bt.h"

#include <stdio.h>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace ui {
struct Row;
}
namespace dil {
template <class Row>
class Model;
}

namespace app {

struct ChrRef
{
    std::string svc, chr;
    int         props = 0;
};

struct State
{
    // BLE
    std::shared_ptr<dil::bt::Scan> scan;
    std::vector<std::string>       found;     // addresses, in the found list's order
    std::shared_ptr<dil::bt::Gatt> gatt;
    std::vector<ChrRef>            chrs;      // the characteristics list's rows
    int                            sel = -1;  // the characteristic acted on

    // Classic
    std::shared_ptr<dil::bt::Discovery> discovery;
    std::vector<std::string>            classic;   // addresses, in the list's order
    std::shared_ptr<dil::bt::Rfcomm>    link;

    std::string log;
};

extern State state;

// btprobe_rows.cpp: the three lists the screen repeats.
enum Which
{
    kFound   = 0,
    kChars   = 1,
    kClassic = 2,
};
dil::Model<ui::Row>* rows(int which);
void                 rows_put(int which, int index, const std::string& title, const std::string& detail);
void                 rows_clear(int which);

//-----------------------------------------------------------------------------
// Little helpers
//-----------------------------------------------------------------------------

inline std::string clock_text()
{
    using namespace std::chrono;
    const long long ms = duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
    char            buf[32];
    snprintf(buf, sizeof buf, "%lld.%03lld", (ms / 1000) % 10000, ms % 1000);
    return buf;
}

// Newest first, capped, so the Log tab stays cheap to lay out.
template <class Screen>
void log(Screen& s, const std::string& line)
{
    state.log = clock_text() + "  " + line + "\n" + state.log;
    if (state.log.size() > 6000)
    {
        const size_t cut = state.log.rfind('\n', 5000);
        state.log.resize(cut == std::string::npos ? 5000 : cut + 1);
    }
    s.set_logText(state.log);
    s.set_lastLine(line);
}

// "0a 1b ff  |..A|": the bytes, and what of them is printable.
inline std::string show_bytes(const std::string& b)
{
    if (b.empty())
        return "(empty)";
    std::string hex, text;
    char        h[4];
    for (unsigned char c : b)
    {
        snprintf(h, sizeof h, "%02x ", c);
        hex += h;
        text += (c >= 32 && c < 127) ? (char)c : '.';
    }
    hex.pop_back();
    return hex + "  |" + text + "|";
}

// "0x01ff" or "hex: 01 ff" is bytes; anything else is sent as its text.
inline std::string parse_payload(const std::string& in)
{
    std::string body;
    if (in.compare(0, 2, "0x") == 0)
        body = in.substr(2);
    else if (in.compare(0, 4, "hex:") == 0)
        body = in.substr(4);
    else
        return in;
    std::string out;
    int         nibble = -1;
    for (char c : body)
    {
        int v = -1;
        if (c >= '0' && c <= '9') v = c - '0';
        else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
        if (v < 0)
            continue;
        if (nibble < 0)
            nibble = v;
        else
        {
            out += (char)(nibble * 16 + v);
            nibble = -1;
        }
    }
    return out;
}

inline std::string props_text(int p)
{
    std::string s;
    auto add = [&](int bit, const char* name) {
        if (p & bit)
            s += (s.empty() ? "" : " ") + std::string(name);
    };
    add(dil::bt::kRead, "read");
    add(dil::bt::kWrite, "write");
    add(dil::bt::kWriteNoResponse, "write-nr");
    add(dil::bt::kNotify, "notify");
    add(dil::bt::kIndicate, "indicate");
    return s.empty() ? "-" : s;
}

// The base UUID's 16-bit ones as "0x2a37", the rest in full.
inline std::string short_uuid(const std::string& u)
{
    static const char kBase[] = "-0000-1000-8000-00805f9b34fb";
    if (u.size() == 36 && u.compare(0, 4, "0000") == 0 && u.compare(8, 28, kBase) == 0)
        return "0x" + u.substr(4, 4);
    return u;
}

//-----------------------------------------------------------------------------
// The adapter and the permissions
//-----------------------------------------------------------------------------

template <class Screen>
void show_access(Screen& s)
{
    s.set_access(dil::bt::has_access());
    s.set_locationOff(dil::bt::scan_needs_location_on());
}

template <class Screen>
void init(Screen& s)
{
    Screen* screen = &s;
    s.set_power(dil::bt::power_name(dil::bt::power()));
    show_access(s);
    dil::bt::on_power_changed([screen](dil::bt::Power p) {
        screen->set_power(dil::bt::power_name(p));
        log(*screen, std::string("adapter: ") + dil::bt::power_name(p));
    });
    std::string perms;
    for (const std::string& p : dil::bt::access_permissions())
        perms += (perms.empty() ? "" : ", ") + p.substr(p.rfind('.') + 1);
    log(s, "started; power " + std::string(dil::bt::power_name(dil::bt::power())) + ", needs " + perms);
}

template <class Screen>
void request_access(Screen& s)
{
    Screen* screen = &s;
    log(s, "asking for access (dil::bt::request_access)");
    dil::bt::request_access([screen](bool granted) {
        show_access(*screen);
        log(*screen, granted ? "access granted" : "access refused");
    });
}

template <class Screen>
void power_on(Screen& s)
{
    log(s, dil::bt::request_power_on() ? "asked to turn Bluetooth on" : "could not ask to turn Bluetooth on");
}

//-----------------------------------------------------------------------------
// BLE: scan
//-----------------------------------------------------------------------------

template <class Screen>
void stop_scan(Screen& s)
{
    if (state.scan)
        state.scan->stop();
    state.scan.reset();
    s.set_scanning(false);
}

template <class Screen>
void start_scan(Screen& s, bool only_named)
{
    stop_scan(s);
    state.found.clear();
    rows_clear(kFound);
    s.set_foundCount(0);
    Screen* screen = &s;

    dil::bt::ScanOptions o;
    o.duration_ms = 20000;
    state.scan    = dil::bt::Scan::start(
        o,
        [screen, only_named](const dil::bt::Advert& a) {
            if (only_named && a.name.empty())
                return;
            size_t i = 0;
            while (i < state.found.size() && state.found[i] != a.address)
                ++i;
            if (i == state.found.size())
            {
                state.found.push_back(a.address);
                screen->set_foundCount((int)state.found.size());
            }
            std::string detail = a.address + "  " + std::to_string(a.rssi) + " dBm";
            if (!a.connectable)
                detail += "  not connectable";
            for (const std::string& u : a.services)
                detail += "  " + short_uuid(u);
            if (a.manufacturer_id >= 0)
            {
                char id[16];
                snprintf(id, sizeof id, "  mfr 0x%04x", a.manufacturer_id);
                detail += id;
            }
            rows_put(kFound, (int)i, a.name.empty() ? "(no name)" : a.name, detail);
        },
        [screen](const std::string& why) {
            screen->set_scanning(false);
            log(*screen, why.empty() ? "scan finished" : "scan stopped: " + why);
        });
    s.set_scanning(true);
    log(s, "scanning");
}

//-----------------------------------------------------------------------------
// BLE: a connection
//-----------------------------------------------------------------------------

template <class Screen>
void show_selected(Screen& s)
{
    const bool    any = state.sel >= 0 && state.sel < (int)state.chrs.size();
    const ChrRef* c   = any ? &state.chrs[(size_t)state.sel] : nullptr;
    s.set_selName(c ? short_uuid(c->chr) + " in " + short_uuid(c->svc) : std::string());
    s.set_selRead(c && (c->props & dil::bt::kRead));
    s.set_selWrite(c && (c->props & (dil::bt::kWrite | dil::bt::kWriteNoResponse)));
    s.set_selNotify(c && (c->props & (dil::bt::kNotify | dil::bt::kIndicate)));
}

template <class Screen>
void disconnect_ble(Screen& s)
{
    if (state.gatt)
    {
        state.gatt->close();
        log(s, "disconnected (by the app)");
    }
    state.gatt.reset();
    state.chrs.clear();
    state.sel = -1;
    rows_clear(kChars);
    s.set_gattState("not connected");
    s.set_device("");
    s.set_mtu(0);
    show_selected(s);
}

template <class Screen>
void connect_ble(Screen& s, int index)
{
    if (index < 0 || index >= (int)state.found.size())
        return;
    stop_scan(s);
    disconnect_ble(s);
    const std::string address = state.found[(size_t)index];
    Screen*           screen  = &s;

    dil::bt::GattOptions o;
    o.mtu = 247;
    dil::bt::GattEvents ev;
    ev.on_ready = [screen] {
        state.chrs.clear();
        rows_clear(kChars);
        for (const dil::bt::Service& sv : state.gatt->services())
            for (const dil::bt::Characteristic& c : sv.characteristics)
            {
                ChrRef r;
                r.svc   = sv.uuid;
                r.chr   = c.uuid;
                r.props = c.properties;
                rows_put(kChars, (int)state.chrs.size(), short_uuid(c.uuid),
                         "in " + short_uuid(sv.uuid) + "  " + props_text(c.properties));
                state.chrs.push_back(r);
            }
        screen->set_gattState("connected");
        screen->set_mtu(state.gatt->mtu());
        screen->set_tab(1);
        log(*screen, "ready: " + std::to_string(state.gatt->services().size()) + " services, " +
                         std::to_string(state.chrs.size()) + " characteristics, MTU " +
                         std::to_string(state.gatt->mtu()));
    };
    ev.on_notify = [screen](const std::string&, const std::string& chr, const std::string& value) {
        screen->set_lastValue(show_bytes(value));
        screen->set_notifyCount(screen->notifyCount() + 1);
        log(*screen, "notify " + short_uuid(chr) + ": " + show_bytes(value));
    };
    ev.on_closed = [screen](const std::string& why) {
        screen->set_gattState(why.empty() ? "disconnected" : "closed: " + why);
        log(*screen, why.empty() ? "the device disconnected" : "connection closed: " + why);
    };
    state.gatt = dil::bt::Gatt::connect(address, o, ev);
    s.set_device(address);
    s.set_gattState("connecting");
    s.set_notifyCount(0);
    s.set_lastValue("");
    log(s, "connecting to " + address);
}

template <class Screen>
void select_chr(Screen& s, int index)
{
    state.sel = index;
    show_selected(s);
}

// What every operation's answer does: say so.
template <class Screen>
dil::bt::Done report(Screen& s, const std::string& what)
{
    Screen* screen = &s;
    return [screen, what](const dil::bt::Result& r) {
        if (!r.ok)
        {
            log(*screen, what + " failed: " + r.error);
            return;
        }
        std::string more;
        if (!r.value.empty())
        {
            more = ": " + show_bytes(r.value);
            screen->set_lastValue(show_bytes(r.value));
        }
        else if (r.number != 0)
            more = ": " + std::to_string(r.number);
        log(*screen, what + " ok" + more);
        if (state.gatt)
            screen->set_mtu(state.gatt->mtu());
    };
}

inline const ChrRef* selected()
{
    return state.gatt && state.sel >= 0 && state.sel < (int)state.chrs.size() ? &state.chrs[(size_t)state.sel]
                                                                              : nullptr;
}

template <class Screen>
void read_chr(Screen& s)
{
    if (const ChrRef* c = selected())
        state.gatt->read(c->svc, c->chr, report(s, "read " + short_uuid(c->chr)));
}

template <class Screen>
void write_chr(Screen& s, const std::string& text)
{
    if (const ChrRef* c = selected())
    {
        const std::string bytes = parse_payload(text);
        state.gatt->write(c->svc, c->chr, bytes, dil::bt::WriteType::Default,
                          report(s, "write " + short_uuid(c->chr) + " (" + std::to_string(bytes.size()) + " bytes)"));
    }
}

template <class Screen>
void subscribe_chr(Screen& s, bool on)
{
    if (const ChrRef* c = selected())
        state.gatt->subscribe(c->svc, c->chr, on,
                              report(s, std::string(on ? "subscribe " : "unsubscribe ") + short_uuid(c->chr)));
}

template <class Screen>
void read_rssi(Screen& s)
{
    if (state.gatt)
        state.gatt->read_rssi(report(s, "rssi"));
}

//-----------------------------------------------------------------------------
// Classic
//-----------------------------------------------------------------------------

inline const char* kind_text(dil::bt::Kind k)
{
    switch (k)
    {
    case dil::bt::Kind::Classic: return "classic";
    case dil::bt::Kind::Le:      return "le";
    case dil::bt::Kind::Dual:    return "dual";
    default:                     return "?";
    }
}

template <class Screen>
void put_classic(Screen& s, const dil::bt::Device& d, const char* where)
{
    size_t i = 0;
    while (i < state.classic.size() && state.classic[i] != d.address)
        ++i;
    if (i == state.classic.size())
        state.classic.push_back(d.address);
    std::string detail = d.address + "  " + kind_text(d.kind) + "  " + where;
    if (d.rssi != 0)
        detail += "  " + std::to_string(d.rssi) + " dBm";
    rows_put(kClassic, (int)i, d.name.empty() ? "(no name)" : d.name, detail);
    s.set_classicCount((int)state.classic.size());
}

template <class Screen>
void list_paired(Screen& s)
{
    state.classic.clear();
    rows_clear(kClassic);
    const std::vector<dil::bt::Device> devices = dil::bt::paired();
    for (const dil::bt::Device& d : devices)
        put_classic(s, d, "paired");
    s.set_classicCount((int)state.classic.size());
    log(s, std::to_string(devices.size()) + " paired devices");
}

template <class Screen>
void discover(Screen& s)
{
    if (state.discovery)
        state.discovery->stop();
    Screen* screen  = &s;
    state.discovery = dil::bt::Discovery::start(
        [screen](const dil::bt::Device& d) { put_classic(*screen, d, "found"); },
        [screen](const std::string& why) {
            screen->set_discovering(false);
            log(*screen, why.empty() ? "discovery finished" : "discovery: " + why);
        });
    s.set_discovering(true);
    log(s, "discovering");
}

template <class Screen>
void close_classic(Screen& s)
{
    if (state.link)
    {
        state.link->close();
        log(s, "link closed (by the app)");
    }
    state.link.reset();
    s.set_linkState("not connected");
}

template <class Screen>
void connect_classic(Screen& s, int index, bool secure)
{
    if (index < 0 || index >= (int)state.classic.size())
        return;
    if (state.discovery)
        state.discovery->stop();
    s.set_discovering(false);
    close_classic(s);
    const std::string address = state.classic[(size_t)index];
    Screen*           screen  = &s;

    dil::bt::RfcommOptions o;
    o.secure = secure;
    dil::bt::StreamEvents ev;
    ev.on_connected = [screen] {
        screen->set_linkState("connected");
        log(*screen, "rfcomm connected");
    };
    ev.on_data = [screen](const std::string& bytes) {
        std::string rx = screen->rxText() + bytes;
        if (rx.size() > 3000)
            rx.erase(0, rx.size() - 3000);
        screen->set_rxText(rx);
        log(*screen, "rx " + show_bytes(bytes));
    };
    ev.on_closed = [screen](const std::string& why) {
        screen->set_linkState(why.empty() ? "closed by the device" : "closed: " + why);
        log(*screen, why.empty() ? "rfcomm closed by the device" : "rfcomm closed: " + why);
    };
    state.link = dil::bt::Rfcomm::connect(address, o, ev);
    s.set_linkState("connecting");
    s.set_linkDevice(address);
    log(s, std::string("rfcomm ") + (secure ? "secure" : "insecure") + " connect to " + address);
}

template <class Screen>
void send_classic(Screen& s, const std::string& text, bool crlf)
{
    if (!state.link)
        return;
    std::string bytes = parse_payload(text);
    if (crlf)
        bytes += "\r\n";
    log(s, state.link->send(bytes) ? "tx " + show_bytes(bytes) : std::string("tx refused: not connected"));
}

} // namespace app
