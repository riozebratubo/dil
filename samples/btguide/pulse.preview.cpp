// What pulse.dil needs from the app, supplied for the desktop preview.
//
// The preview does not build the app's SOURCES, so the C++ the screen's
// `native` blocks call is compiled in here instead.
//
// And a strap to talk to: the preview's own dil::bt is the "unsupported"
// stub, so this harness compiles dil::bt::fake in beside the app's code --
// a definition here wins over the runtime DLL's for the code in this
// harness -- and makes one fake Heart Rate strap that beats once a second.
// Scan on the Straps page, tap it, and the Heart page fills in.
// docs/BLUETOOTH.md, "The desktop preview".

#include "src/hr_protocol.cpp"
#include "src/pulse_link.cpp"
#include "src/device_store.cpp"
#include "src/serial_link.cpp"
#include "src/pulse_bridge.cpp"

#include "dil/bt/dil_bt_fake.cpp"

namespace {

struct PreviewStrap
{
    dil::bt::fake::Peripheral peer{ "C0:FF:EE:00:00:01", "Fake HR (preview)" };
    dil::TimerHandle          tick;
    int                       t = 0;

    PreviewStrap()
    {
        using namespace dil::bt;
        using namespace pulse;
        peer.add_characteristic(kHeartRateService, kMeasurement, kNotify);
        peer.add_characteristic(kHeartRateService, kBodyLocation, kRead, std::string("\x01", 1));
        peer.add_characteristic(kHeartRateService, kControlPoint, kWrite);
        peer.add_characteristic(kBatteryService, kBatteryLevel, kRead | kNotify, std::string("\x4e", 1));
        peer.add_characteristic(kDeviceInfoService, kManufacturerName, kRead, "Acme");
        peer.add_characteristic(kGapService, kGapDeviceName, kRead, peer.name);
        peer.rssi = -58;
        // A gentle 62..78 bpm wave; a notify reaches only a subscribed central.
        tick = dil::every(1000, [this] {
            ++t;
            const int bpm = 70 + ((t % 16) < 8 ? (t % 8) : 8 - (t % 8)) - 4;
            peer.notify(kHeartRateService, kMeasurement, encode_heart_rate(bpm, true, { 60000 / bpm }));
        });
    }
};

PreviewStrap g_strap;

} // namespace
