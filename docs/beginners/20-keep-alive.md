# 20. Keeping an app alive: dil::keepalive

**Module:** `dil/keepalive` — an Android foreground service that keeps your
app's process running behind a quiet notification, and runs a task the moment
watched content changes. **Switch it on:** `KEEP_ALIVE` in `dil_app()`.
Android only (elsewhere `available()` is false and nothing happens).

[Background work](17-background-work.md) runs *when the system sees fit* —
minutes, sometimes hours later. Some apps must react **at once**: a photo
backup that uploads a picture seconds after it is taken. Android allows that
only to an app that shows a permanent notification ("an app is backing up
photos"): a **foreground service**. `dil::keepalive` is that service, ready
made.

## Before you start

```cmake
dil_app(... BACKGROUND_WORK KEEP_ALIVE)
```

The work itself is a `DIL_TASK`, as in [background work](17-background-work.md).

## Step 1 — Start it

Start it from the app **while it is on screen** (Android 12 and later refuse
otherwise), for example from a "Back up automatically" switch:

```cpp
#include "dil/keepalive/dil_keepalive.h"
#include "dil/media/dil_media.h"

void turn_on_auto_backup()
{
    dil::keepalive::Options o;
    o.task       = "backup.sync";                  // a DIL_TASK, run in this process
    o.title      = "My Backup";
    o.text       = "Backing up new photos";
    o.watch_uris = dil::media::watch_uris();       // run the task when photos change
    o.delay_ms   = 3000;                           // ... 3 s after the last change
    dil::keepalive::start(o);
}
```

From then on:

- the notification stays (quietly, at minimum importance) and tapping it opens
  the app;
- the task runs once at start, and again 3 seconds after any burst of
  changes to what `watch_uris` names (with `watch_network`, also when a
  network comes up);
- if the system kills the process it comes back, and after a reboot the
  service starts again by itself.

`dil::keepalive::set_text("My Backup", "Backed up · 405")` updates the
notification from any thread; `dil::keepalive::stop()` ends it (and it stays
stopped after a reboot).

## Step 2 — Get past battery savers

Two more things decide whether an app may keep running, and no permission
request reaches them. The same header helps with both:

```cpp
if (!dil::keepalive::battery_exempt())
    dil::keepalive::request_battery_exemption();   // "Let this app always run in the background?"

std::string vendor = dil::keepalive::vendor_screen();   // "Autostart" on Xiaomi, "App launch" on Huawei, ...
if (!vendor.empty())
    dil::keepalive::open_vendor_screen();          // opens that maker's settings page
```

Phone makers such as Xiaomi, Huawei, Oppo and Vivo add their own "may this app
start by itself?" switch. The app cannot read it, so tell the person in words
what to switch on, then open the page for them.

Read `battery_exempt()` again each time the app comes back to the front: the
person may have changed it.

## Notifications permission

From Android 13, the service's notification needs `POST_NOTIFICATIONS`. Ask
first (see [Notifications](16-notifications.md#permission)).

## Going further

- [Keep-alive reference](../../dil/README.md#background-work) (the "At once,
  behind a notification" part)
- `dil/keepalive/test/keepalive-device-test.ps1` — checks it all on a phone

## Next

[21. The photo library](21-photo-library.md)
