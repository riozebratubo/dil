#include "dil/support/linux/dil_wl.h"

namespace dil {
namespace wl {

const dl::WaylandClient* g_lib = nullptr;

bool load()
{
    const dl::WaylandClient& c = dl::WaylandClient::get();
    if (c.ok)
        g_lib = &c;
    return c.ok;
}

} // namespace wl
} // namespace dil
