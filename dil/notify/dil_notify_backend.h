// dil::notify -- what a platform supplies. Not for apps.
//
//   Android   dil_notify_android.cpp   DilNotify.java, in classes.dex
//   Windows   dil_notify_win32.cpp     WinRT toasts
//   other     dil_notify_none.cpp      nothing: available() is false
#pragma once

#include "dil/notify/dil_notify.h"

namespace dil {
namespace notify {
namespace backend {

// False when the platform (or this build of the app) has no notifications:
// the front then logs them and shows a toast instead.
bool available();

void create_channel(const Channel& c);
int  show(const Notification& n);
int  schedule(const Notification& n, int64_t at_unix_ms, int64_t repeat_ms);
void cancel(int id);
void cancel_all();
bool permitted();
void request_permission(std::function<void(bool)> done);
bool can_schedule_exact();
void open_exact_alarm_settings();

// The first set_tap_hook(): start handing taps to deliver_tap() -- the ones
// that arrived before now included.
void start_taps();

} // namespace backend
} // namespace notify
} // namespace dil
