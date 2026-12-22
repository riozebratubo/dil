#pragma once

// The Bluetooth SIG's Heart Rate profile: the UUIDs and the bytes, nothing
// else. Pure functions, no dil::bt and no screen, so a test feeds them bytes
// and checks what comes out (docs/BLUETOOTH.md, "Receiving data").

#include <string>
#include <vector>

namespace pulse {

// Short UUIDs: dil::bt reads "180d" as the base UUID's 0000180d-0000-1000-8000-00805f9b34fb.
inline constexpr char kHeartRateService[]   = "180d";
inline constexpr char kMeasurement[]        = "2a37";   // notify: the beats
inline constexpr char kBodyLocation[]       = "2a38";   // read: chest, wrist, ...
inline constexpr char kControlPoint[]       = "2a39";   // write: 0x01 resets energy expended
inline constexpr char kBatteryService[]     = "180f";
inline constexpr char kBatteryLevel[]       = "2a19";   // read (and often notify): 0..100
inline constexpr char kDeviceInfoService[]  = "180a";
inline constexpr char kManufacturerName[]   = "2a29";   // read: UTF-8 text
inline constexpr char kGapService[]         = "1800";   // Generic Access, on every BLE device
inline constexpr char kGapDeviceName[]      = "2a00";   // read: the device's own name

// One Heart Rate Measurement notification, decoded.
struct HeartRate
{
    bool             ok = false;            // false: too short to be one
    int              bpm = 0;
    bool             contact_supported = false;
    bool             contact = false;       // meaningful only when contact_supported
    int              energy_kj = -1;        // -1: not in this notification
    std::vector<int> rr_ms;                 // beat-to-beat intervals, in milliseconds
};

HeartRate parse_heart_rate(const std::string& bytes);

// 0x2A38's one byte: "chest", "wrist", ... ("" for a value the spec does not name).
const char* body_location_name(int code);

// The bytes a test (or the preview's fake strap) sends: the inverse of parse_heart_rate().
std::string encode_heart_rate(int bpm, bool contact, const std::vector<int>& rr_ms = {});

} // namespace pulse
