#pragma once

// What pulse.dil's `Ble` global calls: one plain function per action. This
// header is included from inside the generated header (the .dil's
// `native { }` block), so it must not include that header itself -- the
// definitions, which do, are in pulse_bridge.cpp.

#include <string>

namespace pulse {
namespace bridge {

void start();                 // once, from the root's Component.onCompleted
void request_access();
void power_on();
void app_activated();         // the root's onActivated

void scan();
void stop_scan();
void connect(const std::string& address);
void disconnect();
void reconnect();
void forget();
void set_bound(bool on);
void reset_energy();
void read_battery();

void list_paired();
void serial_connect(const std::string& address, bool secure);
void serial_send(const std::string& text);
void serial_close();

} // namespace bridge
} // namespace pulse
