// The bridge: PulseLink and SerialLink on one side, the `Ble` global
// (pulse.dil) on the other. Every event lands on the frame thread, so each
// one simply calls the global's setters; a setter that does not change the
// value costs nothing downstream.

#include "pulse_bridge.h"

#include "pulse.dil.h"   // ui::Ble, ui::Strap, ui::Phase -- generated from pulse.dil

#include "pulse_link.h"
#include "serial_link.h"

#include "dil/bt/dil_bt.h"

namespace pulse {
namespace bridge {

namespace {

// Everything Ble shows about the BLE side, copied from the link.
void publish();

PulseLink& link()
{
    PulseEvents ev;
    ev.on_changed    = [] { publish(); };
    ev.on_heart_rate = [](const HeartRate& hr) {
        ui::Ble::set_bpm(hr.bpm);
        ui::Ble::set_contact(!hr.contact_supported || hr.contact);
        if (!hr.rr_ms.empty())
            ui::Ble::set_rrMs(hr.rr_ms.back());
        ui::Ble::set_beats(ui::Ble::beats() + 1);
    };
    ev.on_battery  = [](int percent) { ui::Ble::set_battery(percent); };
    ev.on_location = [](const std::string& where) { ui::Ble::set_location(where); };
    ev.on_maker    = [](const std::string& maker) { ui::Ble::set_maker(maker); };
    // Built on first use, after the settings file is open.
    static PulseLink one(settings_store(), std::move(ev));
    return one;
}

void publish()
{
    PulseLink& l = link();
    // pulse::Phase and ui::Phase list the same values in the same order.
    ui::Ble::set_phase(static_cast<ui::Phase>(static_cast<int>(l.phase())));
    ui::Ble::set_status(phase_name(l.phase()));
    ui::Ble::set_scanning(l.scanning());
    ui::Ble::set_deviceName(l.device_name().empty() ? l.device_address() : l.device_name());
    ui::Ble::set_deviceAddress(l.device_address());
    ui::Ble::set_savedAddress(l.saved().address);
    ui::Ble::set_savedName(l.saved().name.empty() ? l.saved().address : l.saved().name);
    ui::Ble::set_bound(l.saved().bound);
    ui::Ble::set_error(l.last_error());

    std::vector<ui::Strap> rows;
    for (const Found& f : l.found())
    {
        ui::Strap s;
        s.address = f.address;
        s.name    = f.name.empty() ? "(no name)" : f.name;
        s.rssi    = f.rssi;
        s.saved   = f.saved;
        rows.push_back(s);
    }
    ui::Ble::set_found(rows);   // a list is one value: the setter compares it whole

    if (l.phase() != Phase::Connected)
    {
        ui::Ble::set_bpm(0);
        ui::Ble::set_battery(-1);
    }
}

void show_access()
{
    ui::Ble::set_access(dil::bt::has_access());
    ui::Ble::set_locationOff(dil::bt::scan_needs_location_on());
}

// ---- Classic ---------------------------------------------------------------

void serial_log(const std::string& line)
{
    std::string text = ui::Ble::serialLog() + line + "\n";
    if (text.size() > 4000)
        text.erase(0, text.size() - 4000);
    ui::Ble::set_serialLog(text);
}

SerialLink& serial()
{
    SerialEvents ev;
    ev.on_state = [](const std::string& s) {
        ui::Ble::set_serialState(s);
        serial_log("-- " + s);
    };
    ev.on_line = [](const std::string& line) { serial_log("< " + line); };
    static SerialLink one(std::move(ev));
    return one;
}

} // namespace

// ---- the adapter and the permissions ----------------------------------------

void start()
{
    ui::Ble::set_power(dil::bt::power_name(dil::bt::power()));
    show_access();
    dil::bt::on_power_changed([](dil::bt::Power p) {
        ui::Ble::set_power(dil::bt::power_name(p));
        link().power_changed(p);
    });
    link().start();
}

void request_access()
{
    dil::bt::request_access([](bool granted) {
        show_access();
        if (granted)
            link().start();   // NoAccess -> connect to the remembered strap, if any
    });
}

void power_on()
{
    if (!dil::bt::request_power_on())
        ui::Ble::set_error("could not ask to turn Bluetooth on");
}

void app_activated()
{
    // Back from Settings: a permission or the adapter may have changed.
    show_access();
    if (link().phase() == Phase::NoAccess && dil::bt::has_access())
        link().start();
    link().retry_now();
}

// ---- BLE ---------------------------------------------------------------------

void scan() { link().scan(); }
void stop_scan() { link().stop_scan(); }
void connect(const std::string& address) { link().connect(address); }
void disconnect() { link().disconnect(); }
void reconnect()
{
    if (!link().saved().empty())
        link().connect(link().saved().address);
}
void forget() { link().forget(); }
void set_bound(bool on) { link().set_bound(on); }
void reset_energy() { link().reset_energy(); }
void read_battery() { link().read_battery(); }

// ---- Classic -------------------------------------------------------------------

void list_paired()
{
    std::vector<ui::PairedDevice> rows;
    for (const dil::bt::Device& d : SerialLink::paired_devices())
    {
        ui::PairedDevice p;
        p.address = d.address;
        p.name    = d.name.empty() ? d.address : d.name;
        rows.push_back(p);
    }
    ui::Ble::set_paired(rows);
}

void serial_connect(const std::string& address, bool secure) { serial().connect(address, secure); }

void serial_send(const std::string& text)
{
    if (serial().send_line(text))
        serial_log("> " + text);
    else
        serial_log("-- not connected");
}

void serial_close() { serial().close(); }

} // namespace bridge
} // namespace pulse
