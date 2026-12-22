# 18. Alarms: dil::alarm

**Module:** `dil/alarm` — an alarm clock's alarm: exact, wakes the device,
opens the app over the lock screen, rings with the app closed, and offers
Snooze. **Switch it on:** `ALARMS` in `dil_app()` (it brings
`NOTIFICATIONS` along).

A scheduled notification ([16](16-notifications.md)) appears *about* when you
asked and makes the usual notification sound. An **alarm** must do much more:
fire at the exact minute while the phone sleeps, show over the lock screen,
ring at the alarm volume, and take a Snooze button. That is `dil::alarm`.

## Before you start

```cmake
dil_app(... ALARMS)
```

and in `AndroidManifest.xml`, the activity must be **`dil.DilActivity`**
(DIL's own activity, which can show over the lock screen) with
`android:launchMode="singleTask"`.

## Step 1 — Set an alarm

```cpp
#include "dil/alarm/dil_alarm.h"

void set_wake_up(int64_t when_unix_ms)
{
    dil::alarm::Alarm a;
    a.id         = 1;                          // setting id 1 again replaces it
    a.at_unix_ms = when_unix_ms;
    a.title      = "Alarm";
    a.body       = "07:00 · Work";
    a.payload    = "ring/1";                   // handed back to your code
    a.task       = "ring";                     // the task that rings (step 2)
    a.actions    = { { "snooze", "Snooze" }, { "dismiss", "Dismiss" } };
    if (!dil::alarm::set(a))
        fall_back_to_notification();           // no alarm clock here (the preview, ...)
}
```

`dil::alarm::cancel(1)` removes it.

## Step 2 — The ring is a task

When the alarm goes off, DIL starts the **task** you named — a `DIL_TASK`, as
in [background work](17-background-work.md) — with no screen needed. The task
starts the sound and answers `Pending`; it ends when the ringing ends:

```cpp
dil::work::Task* g_ring = nullptr;

DIL_TASK("ring", [](dil::work::Task& t) {
    start_ringing();                // dil::audio with Usage::Alarm, a vibration pattern
    g_ring = &t;
    return dil::work::Result::Pending;      // not finished yet
});

void stop_ringing_and_finish()
{
    stop_ringing();
    if (g_ring) { g_ring->finish(dil::work::Result::Success); g_ring = nullptr; }
}
```

## Step 3 — Snooze and Dismiss

```cpp
dil::alarm::set_action_hook([](const dil::alarm::Acted& a) {
    if (a.action == "snooze") snooze_ten_minutes();
    else                      stop_ringing_and_finish();
});
```

## Ringing like an alarm

- Play through the alarm stream so the alarm volume (and Do Not Disturb's
  alarm rule) applies: `dil::audio::StreamOptions::usage = Usage::Alarm`.
- `dil::platform::vibrate_pattern(...)` vibrates in a repeating pattern;
  `stop_vibration()` stops it.
- When the ring is over, call `dil::alarm::show_over_lock_screen(false)` so
  the phone goes back behind its lock screen.

## On Windows

The alarm is a scheduled task that wakes the computer and shows an alarm
toast with your buttons; your task rings in a hidden instance of the app. Make
the app `single_instance` in `WindowsManifest.json`.

## Going further

- [Alarms reference](../../dil/README.md#alarms) — permissions, Android 14's
  full-screen rule, reboots and time-zone changes

## Next

[19. Push messages](19-push.md)
