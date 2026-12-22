# 17. Background work and downloads: dil::work

**Module:** `dil/work` — code the system runs later, even with the app
closed, and downloads that keep going. **Switch it on:** `BACKGROUND_WORK`
(and `DOWNLOADS` for the system's downloader) in `dil_app()`.

"Check for new messages every hour." "Upload this when there is Wi-Fi."
"Download this big file even if I close the app." A phone does not let apps
run whenever they like; it runs them when it suits the battery. `dil::work`
asks the system (Android's JobScheduler, Windows' Task Scheduler) to run a
piece of your C++ when the conditions you give are met.

## Before you start

```cmake
dil_app(
    SOURCES main.cpp tasks.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/main.dil
    BACKGROUND_WORK)
```

## Step 1 — Write a task

A **task** is a C++ function with a name, written in any `.cpp` of the app:

```cpp
// tasks.cpp
#include "dil/work/dil_work.h"
#include "dil/net/dil_net.h"

DIL_TASK("sync", [](dil::work::Task& t) {
    (void)t;
    dil::net::Request q(dil::net::Method::Get, "https://example.com/feed");
    const dil::net::Response r = dil::net::send(q);   // waiting is fine: a task has its own thread
    if (!r.ok())
        return dil::work::Result::Retry;               // the system tries again later
    save_feed(r.body);
    return dil::work::Result::Success;
});
```

A task may run while the app is open, in the background, or **long after it
was closed** — then in a process started just for it, with no screen. So a
task never touches a screen. It may use files, the network, the database and
notifications.

It answers one of:

| | |
| --- | --- |
| `Success` | done |
| `Retry` | could not now (offline, server busy): try again later |
| `Failure` | give up |

## Step 2 — Schedule it

From a screen:

```dil
SyncButtons : Column {
    Button { text: "Sync soon"; onClicked: { Work.schedule("sync", "", 30000) } }           // in about 30 s
    Button { text: "Sync every hour"; onClicked: { Work.schedulePeriodic("sync", "", 3600000) } }
    Button { text: "Stop syncing"; onClicked: { Work.cancel("sync") } }
}
```

or from C++, with conditions:

```cpp
dil::work::Request q;
q.task      = "sync";
q.period_ms = 3600000;     // every hour (Android will not go below 15 minutes)
q.network   = true;        // only with a network
dil::work::schedule(q);
```

Scheduling the same task again **replaces** the earlier request, so it is
safe to call every time the app starts.

## Trying a task

The desktop preview schedules nothing. To run a task right away — in the
preview or from a test — call it by name:

```cpp
dil::work::run("sync", "");
```

## Downloads

Two kinds:

- **The system's downloader** (`DOWNLOADS`): Android's DownloadManager,
  Windows' BITS. It keeps going with the app closed and shows its own
  progress. Best for big public files.
- **`dil::net` inside a task** (`BACKGROUND_WORK`): sends your own headers
  (a sign-in token), and resumes where it stopped.

From a screen:

```dil
Downloader : Column {
    property int job: 0
    Button {
        text: "Download the map"
        onClicked: { job = Work.systemDownload("https://example.com/map.zip", "Download/map.zip", "City map") }
    }
    Button { text: "Cancel"; enabled: job != 0; onClicked: { Work.cancelDownload(job); job = 0 } }
}
```

Keep the id in an `int` property, as here.

## Going further

- [16. Notifications](16-notifications.md) — tell the person the work is done
- [20. Keeping an app alive](20-keep-alive.md) — when "some time later" is
  not soon enough
- [Background work reference](../../dil/README.md#background-work)

## Next

[18. Alarms](18-alarms.md)
