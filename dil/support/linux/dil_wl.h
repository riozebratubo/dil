// Wayland client calls without linking libwayland: the generated
// protocol bindings (dil/tools/linux/wl_scan.py) call these, and these call the table dlopen()
// filled (dil_dl_libs.h). Only the array forms of wl_proxy_marshal, which every libwayland
// from 1.10 has.
#pragma once

#include <wayland-client-core.h>
#include <wayland-util.h>

#include "dil/support/linux/dil_dl_libs.h"

namespace dil {
namespace wl {

// Opens libwayland-client; false (and logged) when the machine has none. Before any other call here.
bool load();

extern const dl::WaylandClient* g_lib;
inline const dl::WaylandClient& lib() { return *g_lib; }

inline int proxy_add_listener(wl_proxy* p, void (**impl)(void), void* data)
{
    return lib().wl_proxy_add_listener(p, impl, data);
}
inline void     proxy_destroy(wl_proxy* p) { lib().wl_proxy_destroy(p); }
inline void     proxy_set_user_data(wl_proxy* p, void* d) { lib().wl_proxy_set_user_data(p, d); }
inline void*    proxy_get_user_data(wl_proxy* p) { return lib().wl_proxy_get_user_data(p); }
inline uint32_t proxy_get_version(wl_proxy* p) { return lib().wl_proxy_get_version(p); }
inline void     marshal(wl_proxy* p, uint32_t opcode, wl_argument* args)
{
    lib().wl_proxy_marshal_array(p, opcode, args);
}
inline wl_proxy* marshal_constructor(wl_proxy* p, uint32_t opcode, wl_argument* args,
                                     const wl_interface* iface, uint32_t version)
{
    return lib().wl_proxy_marshal_array_constructor_versioned(p, opcode, args, iface, version);
}

} // namespace wl
} // namespace dil
