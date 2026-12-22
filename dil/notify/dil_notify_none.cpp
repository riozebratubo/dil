// dil::notify where there is no notification system of DIL's: the preview, a
// desktop other than Windows. The front (dil_notify.cpp) logs and toasts.

#include "dil/notify/dil_notify_backend.h"

namespace dil {
namespace notify {
namespace backend {

bool available() { return false; }
void create_channel(const Channel&) {}
int  show(const Notification&) { return 0; }
int  schedule(const Notification&, int64_t, int64_t) { return 0; }
void cancel(int) {}
void cancel_all() {}
bool permitted() { return false; }
void request_permission(std::function<void(bool)> done)
{
    if (done)
        done(false);
}
bool can_schedule_exact() { return true; }
void open_exact_alarm_settings() {}
void start_taps() {}

} // namespace backend
} // namespace notify
} // namespace dil
