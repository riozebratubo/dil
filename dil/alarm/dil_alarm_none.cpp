// dil::alarm where there is no alarm clock of DIL's: the desktops and the
// preview. The front (dil_alarm.cpp) says so and answers false.

#include "dil/alarm/dil_alarm_backend.h"

namespace dil {
namespace alarm {
namespace backend {

bool available() { return false; }
bool set(const Alarm&) { return false; }
void cancel(int) {}
void cancel_all() {}
bool can_use_full_screen() { return true; }
void open_full_screen_settings() {}
void show_over_lock_screen(bool) {}
void dismiss_notification(int) {}

} // namespace backend
} // namespace alarm
} // namespace dil
