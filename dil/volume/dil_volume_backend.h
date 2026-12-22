// What each dil::volume backend implements (dil_volume_win32.cpp,
// dil_volume_linux.cpp, dil_volume_macos.mm, dil_volume_none.cpp).
#pragma once

namespace dil {
namespace volume {
namespace detail {

bool available();
int  level();               // 0..100, -1 unknown
bool set_level(int percent);   // already clamped
int  muted();               // 1, 0, -1 unknown
bool set_muted(bool muted);

} // namespace detail
} // namespace volume
} // namespace dil
