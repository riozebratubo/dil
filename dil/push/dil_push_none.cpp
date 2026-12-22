// dil::push with no transport: Windows (no WNS), the
// preview, and an Android app built without PUSH never reaches here -- it
// links dil_push_android.cpp, which finds no DilFcm and says so.

#include "dil/push/dil_push_backend.h"

#include "dil/runtime/dil_log.h"

namespace dil {
namespace push {
namespace backend {

bool available() { return false; }
void start() { ::dil::log_info("dil.push", "no push transport on this platform"); }
void subscribe(const std::string&) {}
void unsubscribe(const std::string&) {}
void delete_token() {}

} // namespace backend
} // namespace push
} // namespace dil
