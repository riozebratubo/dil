// dil::keepalive where there is nothing to keep alive (a desktop, iOS): see
// dil_keepalive.h.

#include "dil/keepalive/dil_keepalive.h"

namespace dil {
namespace keepalive {

bool available() { return false; }
bool start(const Options&) { return false; }
void stop() {}
bool running() { return false; }
void set_text(const std::string&, const std::string&) {}
bool battery_exempt() { return true; }
bool request_battery_exemption() { return false; }
std::string vendor_screen() { return std::string(); }
bool open_vendor_screen() { return false; }

} // namespace keepalive
} // namespace dil
