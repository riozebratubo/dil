// dil::bt on Linux: a BlueZ GATT central over DIL's own D-Bus client.
// dil_bt_bluez.cpp implements dil_bt.h; what is here is only what a test or a host may want
// beyond it.
#pragma once

namespace dil {
namespace bt {
namespace bluez {

// The bus BlueZ is reached on: a bus address ("unix:path=..."), or null/empty for the system bus. The
// DIL_BT_BUS_ADDRESS environment variable is the same thing from outside, and the default of this.
// Takes effect for the next worker start; call reset() after changing it.
void set_bus_address(const char* address);

// Stops the worker, drops every scan, link and cached object and forgets the connection, so
// the next call starts afresh. For tests; an app never needs it. Frame thread.
void reset();

} // namespace bluez
} // namespace bt
} // namespace dil
