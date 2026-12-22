// dil::alarm -- what a platform supplies. Not for apps.
//
//   Android   dil_alarm_android.cpp   DilAlarm.java and DilAlarmService, in classes.dex
//   other     dil_alarm_none.cpp      nothing: available() is false
#pragma once

#include "dil/alarm/dil_alarm.h"

namespace dil {
namespace alarm {
namespace backend {

// False when the platform (or this build of the app) has no alarm clock
// machinery: set() then says so in the log and answers false.
bool available();

bool set(const Alarm& a);
void cancel(int id);
void cancel_all();
bool can_use_full_screen();
void open_full_screen_settings();
void show_over_lock_screen(bool on);
void dismiss_notification(int id);

} // namespace backend
} // namespace alarm
} // namespace dil
