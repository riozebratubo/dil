// dil::toast::system_show() where there is no system toast (Windows, the
// preview): DIL's own drawn toast.

#include "dil/notify/dil_notify.h"

#include "dil/runtime/dil.h"

namespace dil {
namespace toast {

void system_show(const std::string& text, int duration) { show(text, duration); }

} // namespace toast
} // namespace dil
