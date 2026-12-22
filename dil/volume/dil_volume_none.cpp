// dil::volume where there is no system volume to reach (Android, iOS): every
// call says so.

#include "dil/volume/dil_volume_backend.h"

namespace dil {
namespace volume {
namespace detail {

bool available() { return false; }
int  level() { return -1; }
bool set_level(int) { return false; }
int  muted() { return -1; }
bool set_muted(bool) { return false; }

} // namespace detail
} // namespace volume
} // namespace dil
