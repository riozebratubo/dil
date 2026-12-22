# Bluetooth in DIL

A guide to `dil::bt`, DIL's Bluetooth module, built around one app that grows
section by section: **Pulse**, a heart-rate monitor. By the end it scans for
straps, connects, reads and writes characteristics, takes a stream of
notifications, remembers its strap between runs, reconnects by itself with a
back-off, can be *bound* to one strap so it never talks to another, and has a
Classic (RFCOMM) serial terminal on the side. Every piece of it is tested
against a fake peripheral, with no radio in the room.

The finished app is `samples/btguide`. Everything quoted below is from it, and
it builds:

```powershell
.\build.ps1 samples\btguide                      # the Android APK -> out\btguide.apk
.\build.ps1 samples\btguide -Install             # ...and onto the phone
.\build.ps1 samples\btguide -Platform windows    # a Windows build (WinRT BLE)
.\tools\preview.ps1 -Project samples\btguide Pulse        # the desktop preview, with a fake strap (§16)
.\tests\dil-test.ps1 -Suites samples\btguide\tests   # the suites, against dil::bt::fake
```

If you have never written a DIL app, read
[Creating an app](CREATING_AN_APP.md) first: this guide uses a
`global`, `native` functions and `dil::Model`-free lists, and explains them only
as far as Bluetooth needs. The API reference is
[`dil/bt/dil_bt.h`](../dil/bt/dil_bt.h) (short, and worth reading whole), and
[`dil/README.md` § Bluetooth](../dil/README.md#bluetooth).

## Contents

1. [The map](#1-the-map)
2. [The project: one word in CMake, and the manifests](#2-the-project-one-word-in-cmake-and-the-manifests)
3. [The shape of a Bluetooth app](#3-the-shape-of-a-bluetooth-app)
4. [Step 1 — the adapter and the permissions](#4-step-1--the-adapter-and-the-permissions)
5. [Step 2 — scanning](#5-step-2--scanning)
6. [Step 3 — connecting](#6-step-3--connecting)
7. [Step 4 — what the device has](#7-step-4--what-the-device-has)
8. [Step 5 — receiving: notifications and reads](#8-step-5--receiving-notifications-and-reads)
9. [Step 6 — sending: writes](#9-step-6--sending-writes)
10. [Step 7 — errors, and reconnecting](#10-step-7--errors-and-reconnecting)
11. [Step 8 — remembering the device](#11-step-8--remembering-the-device)
12. [Step 9 — binding to one device](#12-step-9--binding-to-one-device)
13. [The shortcut: `dil::bt::Link`](#13-the-shortcut-dilbtlink)
14. [Classic Bluetooth: an RFCOMM serial port](#14-classic-bluetooth-an-rfcomm-serial-port)
15. [Testing without a radio: `dil::bt::fake`](#15-testing-without-a-radio-dilbtfake)
16. [The desktop preview](#16-the-desktop-preview)
17. [Platform notes](#17-platform-notes)
18. [Checklist and gotchas](#18-checklist-and-gotchas)
19. [API at a glance](#19-api-at-a-glance)
20. [Where the documentation and the code disagree, and gaps](#20-where-the-documentation-and-the-code-disagree-and-gaps)

---

## 1. The map

`dil::bt` is Bluetooth for an app's **C++**. There is no `.dil` element for it
(by design: a device link is state that outlives screens, and C++ is where
that lives); the screens see Bluetooth through properties the C++ publishes.

| piece | header | what it is |
| --- | --- | --- |
| adapter, permissions | `dil/bt/dil_bt.h` | `power()`, `on_power_changed()`, `request_power_on()`, `has_access()`, `request_access()`, `paired()` |
| `Scan` | `dil/bt/dil_bt.h` | a BLE scan: one `Advert` per advertisement heard |
| `Gatt` | `dil/bt/dil_bt.h` | a BLE connection: services, characteristics, read / write / subscribe, MTU, RSSI |
| `Discovery` | `dil/bt/dil_bt.h` | Classic inquiry: devices that are not paired yet |
| `Rfcomm` | `dil/bt/dil_bt.h` | a Classic serial stream (Serial Port Profile) |
| `Link` | `dil/bt/dil_bt_link.h` | a ready-made "remembered device" loop over `Scan` + `Gatt` |
| `fake::Peripheral` | `dil/bt/dil_bt_fake.h` | a scriptable BLE peripheral, a whole backend for tests |

Three rules hold for all of it, and the whole guide leans on them:

- **The frame thread.** Every call is made on the frame thread (where
  handlers and bindings run), and every callback runs there too, never inside
  the call that caused it. So a callback may set a screen's or a global's
  properties directly, exactly as an `onClicked` would.
- **Lifetimes are `shared_ptr`s.** `Scan::start()`, `Gatt::connect()`,
  `Rfcomm::connect()` return a `shared_ptr`, and it is the only thing keeping
  the scan or the link alive. Drop the last reference and it closes. After
  `close()` / `stop()`, *no callback of it runs again* — not even `on_closed`.
- **UUIDs are strings.** `"180d"`, `"0x180D"` and
  `"0000180d-0000-1000-8000-00805f9b34fb"` are the same service. What `dil::bt`
  hands back is always the full lower-case form; `dil::bt::uuid("2a37")`
  normalises one for comparing.

What runs where:

| | BLE scan + GATT | Classic (`paired`, `Discovery`, `Rfcomm`) | backend |
| --- | --- | --- | --- |
| Android | yes | yes | `dil_bt_android.cpp` + `DilBluetooth.java` (its own dex) |
| Windows (`-Platform windows`) | yes | `paired()` lists paired **LE** devices; Discovery/RFCOMM "unsupported" | `dil_bt_win32.cpp` (raw WinRT) |
| Linux | yes | `paired()` yes; Discovery/RFCOMM "unsupported" | `dil_bt_bluez.cpp` (BlueZ over D-Bus) |
| macOS, iOS | yes | stubs | `dil_bt_apple.mm` (CoreBluetooth) |
| the desktop preview | no — "unsupported" (unless the app's harness compiles the fake in, [§16](#16-the-desktop-preview)) | no | `dil_bt_none.cpp` |
| a test | yes, against `fake::Peripheral` | "unsupported" | `dil_bt_fake.cpp` |

An app that names nothing of `dil::bt` links none of it, its Java included.

## 2. The project: one word in CMake, and the manifests

`samples/btguide/CMakeLists.txt`:

```cmake
dil_app(
    SOURCES  main.cpp
             src/hr_protocol.cpp
             src/pulse_link.cpp
             src/device_store.cpp
             src/serial_link.cpp
             src/pulse_bridge.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/pulse.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    BLUETOOTH)
```

`BLUETOOTH` builds `dil::bt`'s Java for Android. Without it an Android build
that uses `dil::bt` fails to link with *undefined `dil::bt::kBluetoothDex`* —
that is the message to recognise. Other platforms need no word: the right
backend is picked by the platform.

### Android: the permissions, by version

Copy the permission block of `samples/btguide/AndroidManifest.xml` (it is
`samples/btprobe`'s):

```xml
<uses-feature android:name="android.hardware.bluetooth"    android:required="false" />
<uses-feature android:name="android.hardware.bluetooth_le" android:required="false" />

<!-- Android 12 and later. -->
<uses-permission android:name="android.permission.BLUETOOTH_SCAN"
    android:usesPermissionFlags="neverForLocation" />
<uses-permission android:name="android.permission.BLUETOOTH_CONNECT" />

<!-- Android 11 and earlier. -->
<uses-permission android:name="android.permission.BLUETOOTH"       android:maxSdkVersion="30" />
<uses-permission android:name="android.permission.BLUETOOTH_ADMIN" android:maxSdkVersion="30" />
<uses-permission android:name="android.permission.ACCESS_FINE_LOCATION" android:maxSdkVersion="30" />
```

- From Android 12 (API 31) the runtime permissions are `BLUETOOTH_SCAN` and
  `BLUETOOTH_CONNECT`. `neverForLocation` promises you do not use the scan to
  locate the phone, which spares you the location permission; the price is
  that Android filters some beacon adverts out.
- Before 12, `BLUETOOTH` / `BLUETOOTH_ADMIN` are granted at install, and a
  scan needs `ACCESS_FINE_LOCATION` at run time **and location switched on**.
- `required="false"` keeps the store from hiding the app from a phone without
  Bluetooth; `power()` says `Unsupported` there.
- XML comments in the manifest must not contain `--` (`build.ps1` parses it).

### macOS and iOS: the usage string

```json
"usage": {
    "bluetooth": "Connects to your heart-rate strap."
}
```

in `MacManifest.json` / `IosManifest.json` becomes
`NSBluetoothAlwaysUsageDescription`. Without it the system kills an app that
touches CoreBluetooth; DIL's Apple backend refuses to create its central
instead, so `power()` says `Unsupported`, `has_access()` is false, and every
scan and connect fails with an error that names what to add. On iOS,
`"background_modes": ["bluetooth-central"]` is the one DIL knows for
Bluetooth — see [§17](#17-platform-notes) for what background means in DIL.

### Windows and Linux

Nothing to declare. Windows asks no permission of a desktop app; Linux talks
to `bluetoothd` on the system bus, which the distribution's policy governs.

## 3. The shape of a Bluetooth app

Before any code, the shape — because it is the part that decides whether the
app stays pleasant to work on:

```
 ┌───────────────────────────┐   reads properties, calls functions
 │ pulse.dil — the screens   │──────────────────────────────┐
 │ HeartPage, StrapsPage ... │                              ▼
 └───────────────────────────┘                ┌────────────────────────────┐
                                              │ global Ble  (pulse.dil)    │
                                              │ readonly properties        │
                                              │ native functions           │
                                              └──────┬───────────────▲─────┘
                                   Ble.scan() ->     │               │  ui::Ble::set_bpm(...)
                                   bridge::scan()    ▼               │
                                              ┌────────────────────────────┐
                                              │ src/pulse_bridge.cpp       │
                                              │ the only file that knows   │
                                              │ both sides                 │
                                              └──────┬───────────────▲─────┘
                                                     ▼               │ PulseEvents
                                              ┌────────────────────────────┐
                                              │ src/pulse_link.cpp         │  <- tested against
                                              │ the state machine, plain   │     dil::bt::fake
                                              │ C++ over dil::bt           │
                                              └──────┬─────────────────────┘
                                                     ▼
                                              ┌────────────────────────────┐
                                              │ src/hr_protocol.cpp        │  <- tested with bytes
                                              │ bytes <-> meaning           │
                                              └────────────────────────────┘
```

- **`hr_protocol`** knows the device's bytes and nothing else. Pure functions.
- **`PulseLink`** knows `dil::bt` and the protocol, and not the screen. It
  reports through a struct of `std::function`s (`PulseEvents`). This is what
  the tests drive.
- **The bridge** wires `PulseLink`'s events to the `Ble` global's setters, and
  the global's functions to `PulseLink`'s methods. It is the only file that
  includes the generated header.
- **`global Ble`** is what the screens see: read-only properties and
  functions. A screen never holds a `Gatt`; it reads `Ble.bpm`.

Why a global and not a component's properties: the link outlives every
screen, every screen may want `Ble.phase`, and a global's property costs one
version comparison per frame per reader — a 4 Hz heart-rate notification
dirties exactly the bindings that read `Ble.bpm`. (A `global` your C++ feeds.)

One more structural rule, from how `native` blocks work: the header the
`.dil` includes is pasted *inside* the generated header, so it must not
include that header back. That is why `pulse_bridge.h` only declares plain
functions, and `pulse_bridge.cpp` — a translation unit of its own — is where
`#include "pulse.dil.h"` and `ui::Ble::set_...` live.

## 4. Step 1 — the adapter and the permissions

### The global's first lines

```dil
native {
#include "src/pulse_bridge.h"
}

global Ble {
    readonly property string power:       ""
    readonly property bool   access:      false
    readonly property bool   locationOff: false

    function start() native { pulse::bridge::start(); }
    function requestAccess() native { pulse::bridge::request_access(); }
    function powerOn() native { pulse::bridge::power_on(); }
}
```

`readonly` on a global is a singleton's read-only property: no handler may
assign it, and the C++ sets it with `ui::Ble::set_power(...)`. The functions
are `native`: their body is C++, pasted into the generated code, calling the
bridge.

### The bridge's first version

```cpp
// pulse_bridge.cpp
#include "pulse_bridge.h"
#include "pulse.dil.h"          // ui::Ble
#include "dil/bt/dil_bt.h"

namespace pulse::bridge {

static void show_access()
{
    ui::Ble::set_access(dil::bt::has_access());
    ui::Ble::set_locationOff(dil::bt::scan_needs_location_on());
}

void start()
{
    ui::Ble::set_power(dil::bt::power_name(dil::bt::power()));   // "on", "off", "unsupported", ...
    show_access();
    dil::bt::on_power_changed([](dil::bt::Power p) {
        ui::Ble::set_power(dil::bt::power_name(p));
    });
}

void request_access()
{
    dil::bt::request_access([](bool granted) { show_access(); });
}

void power_on()
{
    if (!dil::bt::request_power_on())
        ui::Ble::set_error("could not ask to turn Bluetooth on");
}

}
```

- `power()` is `Unsupported`, `Off`, `TurningOn`, `On` or `TurningOff`;
  `power_name()` spells it.
- `on_power_changed()` has **one** listener: a second call replaces the
  first, an empty function stops listening. Keep it in one place (the bridge).
- `request_access()` asks for exactly what this Android version wants
  (`access_permissions()` lists it: SCAN + CONNECT from 12, FINE_LOCATION
  before) and calls back with whether *all* were granted.
- `request_power_on()` shows Android's "allow this app to turn on
  Bluetooth?" dialog; it needs access first on Android 12+. The answer
  arrives through `on_power_changed`. On a Mac it is always false — a Mac
  app cannot ask.
- `scan_needs_location_on()` is true only before Android 12, with location
  off — the one case where a scan silently finds nothing.

### The screen

```dil
Pulse : Item {
    Component.onCompleted: { Ble.start() }
    onActivated: { Ble.appActivated() }      // back from Settings: re-check
    ...
}

Pane {
    width: fill
    visible: Ble.phase == Phase.Off || Ble.phase == Phase.NoAccess

    VerticalLayout {
        width: fill
        spacing: 8

        Label {
            width: fill
            wrapMode: Text.WordWrap
            text: Ble.phase == Phase.Off ? dTr("Bluetooth is %1.").arg(Ble.power) : dTr("Pulse needs permission to find and connect to your strap.")
        }
        Label {
            width: fill
            visible: Ble.locationOff
            color: Theme.error
            text: dTr("Location is off: before Android 12 a scan finds nothing without it.")
        }
        Button {
            visible: Ble.phase == Phase.Off && Ble.power == "off"
            text: dTr("Turn Bluetooth on")
            onClicked: { Ble.powerOn() }
        }
        Button {
            visible: Ble.phase == Phase.NoAccess
            text: dTr("Allow")
            onClicked: { Ble.requestAccess() }
        }
    }
}
```

(`Ble.phase` arrives in [step 3](#6-step-3--connecting); for now read it as
"what is stopping us".)

A word on the strings, since they recur: text the person reads goes through
`dTr()`, and a value inside it is a `%1` filled by `.arg()` —
`dTr("Bluetooth is %1.").arg(Ble.power)` — not a `{ }` hole. dilc warns on
`dTr("Bluetooth is {Ble.power}.")`: the catalog would need the *formatted*
text, which no translator can provide. A count takes the plural form,
`dTr("%n found", "", Ble.found.length)`. A string that is all data
(`"{s.name}  ({s.rssi} dBm)"`) needs no `dTr` at all.

![Pulse at its first start, with no strap remembered](images/bluetooth/heart-no-strap.png)

`onActivated` matters: the person may leave for Settings, grant the
permission or switch Bluetooth on there, and come back. `app_activated()` in
the bridge re-reads `has_access()` and starts the link if it was waiting for
permission.

### Order: access before power

`PulseLink::start()` checks access *before* the adapter's state:

```cpp
const Power p = power();
if (p == Power::Unsupported)
    set_phase(Phase::Off);
else if (!has_access())
    set_phase(Phase::NoAccess);
else if (p != Power::On)
    set_phase(Phase::Off);
else ...
```

On a Mac the adapter reads `Off` until the person has answered the
permission prompt — and `request_access()` is what shows that prompt — so
"turn Bluetooth on" first would be a dead end there. On Android either order
works.

### The `.dil` alternative for permissions

For a screen that only needs to *show* whether it may scan, there is a
builtin, no C++ involved:

```dil
property bool canScan: Platform.hasPermission("android.permission.BLUETOOTH_SCAN")

Button {
    text: dTr("Allow")
    visible: !canScan
    onClicked: { Platform.requestPermission("android.permission.BLUETOOTH_SCAN", "android.permission.BLUETOOTH_CONNECT") }
}
```

`hasPermission` is reactive: the binding recomputes when a request comes back
and whenever the app returns to the foreground. `requestPermission` has no
answer to wait for; the binding just changes. In the preview (no permission
model) every permission reads as granted. `samples/btprobe` shows both ways
side by side. Pulse uses `dil::bt::request_access()` because it needs the
callback to start connecting, and because it already knows *which*
permissions this Android version wants.

## 5. Step 2 — scanning

### The first, naïve version

```cpp
std::shared_ptr<dil::bt::Scan> scan;

void start_scan()
{
    dil::bt::ScanOptions o;
    o.services    = { "180d" };   // Heart Rate devices only
    o.duration_ms = 20000;
    scan = dil::bt::Scan::start(
        o,
        [](const dil::bt::Advert& a) {
            dil::log_info("pulse", "heard %s %s %d dBm", a.address.c_str(), a.name.c_str(), a.rssi);
        },
        [](const std::string& why) {
            // once: "" when duration_ms ran out, else why it stopped
        });
}
```

Run it near a strap and you hear it once. **A device advertises many times a
second**, but by default a scan hands on the first advert from each address,
and then only one that says something new: a name, services, manufacturer
data, or connectability. That is `deviceDiscovered` rule. Signal strength
alone is not news. Repeats are dropped before they reach the frame thread, so
they cost the app no frames. An app that lists devices still keeps them by
address. To follow the signal, set `every_advert` (below) and the log floods.

What an `Advert` carries:

| field | |
| --- | --- |
| `address` | `"AA:BB:CC:DD:EE:FF"` — on a Mac, a per-host identifier ([§11](#11-step-8--remembering-the-device)) |
| `name` | from the advert, else the system's cache; **may be empty** |
| `rssi` | dBm, e.g. -45 near, -90 far |
| `connectable` | false for a beacon that only broadcasts |
| `services` | advertised service UUIDs, full form |
| `manufacturer_id`, `manufacturer_data` | the first manufacturer-specific block: company id (-1 if none) and its bytes |

What `ScanOptions` says:

- `services` — only devices advertising one of these. **Use it whenever you
  can.** It is cheaper, it is the only kind of scan Android allows while the
  screen is off, and it filters strangers out before your code sees them.
  (An empty list hears everything — fine for a "show me what is around"
  probe.)
- `mode` — `LowPower`, `Balanced` (the default, what a scan uses: the radio
  listens about a quarter of the time), `LowLatency` (listens all the time:
  finds a device sooner, costs the phone the most).
- `duration_ms` — stops by itself after this long (`on_stopped("")`); 0 runs
  until `stop()`. **Android throttles an app that starts more than five scans
  in thirty seconds**: the sixth quietly finds nothing. One 20-second scan
  beats four 5-second ones; never restart a scan on every keystroke.
- `every_advert` — `false` (the default): one advert per device, and again
  only with news, as above. `true`: every advert heard, with its signal
  strength of that moment. Each one is a frame of your app's: about 20 a
  second near a few phones and earbuds.

`on_stopped` comes exactly once, with `""` when time ran out, or the reason
(`"bluetooth is off"`, `"no permission"`, `"scanning too frequently"`, ...).

### The real version: deduplicate, and only say what moved

`PulseLink::scan()`:

```cpp
void PulseLink::scan()
{
    stop_scan();
    found_.clear();
    error_.clear();

    ScanOptions o;
    o.services    = { kHeartRateService };
    o.duration_ms = 20000;
    o.every_advert = true;   // the list shows each strap's signal as it moves
    scan_for_saved_ = false;
    scan_ = Scan::start(
        o,
        [this](const Advert& a) {
            for (Found& f : found_)
                if (same_address(f.address, a.address))
                {
                    // The same strap again, many times a second: only say so
                    // when something the list shows really moved.
                    const bool named = f.name.empty() && !a.name.empty();
                    if (!named && abs(f.rssi - a.rssi) < 4)
                        return;
                    if (named)
                        f.name = a.name;
                    f.rssi = a.rssi;
                    changed();
                    return;
                }
            Found f;
            f.address = a.address;
            f.name    = a.name;
            f.rssi    = a.rssi;
            f.saved   = same_address(a.address, saved_.address);
            found_.push_back(f);
            changed();
        },
        [this](const std::string& why) {
            scan_.reset();
            if (!why.empty())
                error_ = "scan: " + why;
            changed();
        });
    changed();
}

void PulseLink::stop_scan()
{
    if (!scan_)
        return;
    scan_->stop();   // no callback of it runs again
    scan_.reset();
    changed();
}
```

Three habits in there worth keeping:

1. **Throttle at the source.** The list shows signal strength, so it asks for
   `every_advert`. RSSI jitters by a few dB all the time, and a list that
   re-lays itself on every advert costs frames for nothing. Only a new device,
   a newly learnt name or a real RSSI move is a change. An app that only needs
   to find devices leaves `every_advert` off, and dil::bt does this for it.
2. **A name can arrive late.** The first advert of a device may carry no
   name, the scan response a moment later does.
3. **`scan_.reset()` inside `on_stopped`** — the scan is over; dropping the
   handle there is safe (no callback of it runs again), and `scanning()` can
   simply be `scan_ != nullptr`.

### Publishing the list to the screen

The global gets a struct and a list:

```dil
struct Strap {
    address: string
    name:    string
    rssi:    int
    saved:   bool
}

global Ble {
    ...
    readonly property bool        scanning: false
    readonly property list<Strap> found:    []

    function scan() native { pulse::bridge::scan(); }
    function stopScan() native { pulse::bridge::stop_scan(); }
}
```

A `.dil` struct is a C++ struct in the generated header (`ui::Strap`, with
`==`), and `list<Strap>` is `std::vector<ui::Strap>`. The bridge copies:

```cpp
std::vector<ui::Strap> rows;
for (const Found& f : l.found())
{
    ui::Strap s;
    s.address = f.address;
    s.name    = f.name.empty() ? "(no name)" : f.name;
    s.rssi    = f.rssi;
    s.saved   = f.saved;
    rows.push_back(s);
}
ui::Ble::set_found(rows);   // a list is one value: the setter compares it whole
```

A list property is one value to the dependency graph: setting it to an equal
vector changes nothing downstream, so publishing on every `on_changed` is
fine.

And the page:

```dil
StrapsPage : VerticalLayout {
    padding: 16
    spacing: 8

    HorizontalLayout {
        width: fill
        height: content
        spacing: 8

        Button {
            text: Ble.scanning ? dTr("Stop") : dTr("Scan")
            highlighted: !Ble.scanning
            enabled: Ble.phase != Phase.Off && Ble.phase != Phase.NoAccess
            onClicked: { if (Ble.scanning) { Ble.stopScan() } else { Ble.scan() } }
        }
        Label {
            stretch: 1
            text: dTr("%n found", "", Ble.found.length)
            color: Theme.onSurfaceVariant
            fontSize: Theme.smallFontSize
        }
    }

    ScrollView {
        width: fill
        stretch: 1

        VerticalLayout {
            width: fill

            for s in Ble.found {
                ItemDelegate {
                    width: fill
                    text: s.saved ? "{s.name}  ({s.rssi} dBm)  ✓" : "{s.name}  ({s.rssi} dBm)"
                    onClicked: { Ble.connect(s.address) }
                }
            }
        }
    }
}
```

![The Straps page during a scan](images/bluetooth/straps-scanning.png)

For a list of a few dozen rows a `for` over a `list<Strap>` is the simplest
thing that works. For hundreds (a busy office has many BLE devices when you
scan without a filter), publish a `dil::VecModel<Row>` instead and bind it
with `property model<Row> rows bind "..."` — `samples/btprobe` does exactly
that (`btprobe_rows.cpp`).

## 6. Step 3 — connecting

### The phase

A connection has more states than "connected or not", and the screen wants
to show them. `.dil` enum, mirrored in C++:

```dil
enum Phase { Off, NoAccess, Idle, Connecting, Connected, Waiting }

global Ble {
    readonly property Phase  phase:         Phase.Idle
    readonly property string status:        ""      // the phase in words
    readonly property string deviceName:    ""
    readonly property string deviceAddress: ""
    readonly property string error:         ""
    function connect(address: string) native { pulse::bridge::connect(address); }
    function disconnect() native { pulse::bridge::disconnect(); }
    ...
}
```

```cpp
// pulse_link.h
enum class Phase { Off, NoAccess, Idle, Connecting, Connected, Waiting };

// pulse_bridge.cpp -- same values, same order
ui::Ble::set_phase(static_cast<ui::Phase>(static_cast<int>(l.phase())));
```

A `.dil` enum is an `enum class ... : int` in the generated header, so the
cast is exact as long as the two lists agree. (If you would rather not keep
two lists in step, declare the enum once in a header and use a
`native struct`/`native type` — or publish a string.)

### `Gatt::connect`

The first version:

```cpp
void PulseLink::open(const std::string& address)
{
    GattOptions o;
    o.connect_timeout_ms = 15000;

    GattEvents ev;
    ev.on_ready  = [this] { set_phase(Phase::Connected); };
    ev.on_notify = [this](const std::string& svc, const std::string& chr, const std::string& value) { ... };
    ev.on_closed = [this](const std::string& why) { gatt_.reset(); set_phase(Phase::Idle); };

    set_phase(Phase::Connecting);
    gatt_ = Gatt::connect(address, o, std::move(ev));
}
```

- `on_ready` means *connected and services discovered* — not just "the radio
  link is up". Everything about the device is known by then.
- `on_closed(why)` — `""` when the device disconnected cleanly, otherwise
  why: `"timed out"`, `"GATT status 62 (the connection failed to establish)"`,
  `"peripheral gone"`, ... It comes for a connect that never succeeded, too.
- `GattOptions`:

| option | default | |
| --- | --- | --- |
| `connect_timeout_ms` | 20000 | from `connect()` to `on_ready`, discovery included |
| `mtu` | 0 | ask for this MTU before `on_ready` (0 keeps 23: 20 bytes per write/notification); 247 is the usual ask |
| `op_timeout_ms` | 10000 | how long one read/write/subscribe may wait before `"timed out"` |
| `retries` | 2 | Android's status 133 on a connect is retried this many times |
| `auto_connect` | false | Android's autoConnect: wait for the device to come into range, however long |

Note there is **no scan before the connect**. `Gatt::connect()` takes a bare
address; Android, Windows and Linux open a link to an address they have never
scanned (Linux needs BlueZ's experimental `ConnectDevice` for one it has never
seen, else it fails with *unknown device ... (scan for it first)*), and a Mac
looks the identifier up and, if it does not know it, scans for it until the
connect timeout. This is what makes "connect to the remembered strap at
start-up" fast — [§11](#11-step-8--remembering-the-device).

Connecting **stops the scan** first (`PulseLink::connect()` calls
`stop_scan()`): on most radios a scan running beside a connection attempt
slows it down.

### The attempt counter: the most important pattern in this guide

Look at the real `open()`:

```cpp
void PulseLink::open(const std::string& address, bool picked)
{
    close_gatt();
    const int attempt = ++attempt_;
    was_up_  = false;
    picked_  = picked;
    address_ = address;
    name_    = name_of(address);

    GattOptions o;
    o.connect_timeout_ms = 15000;   // a strap out of range fails here, not never

    GattEvents ev;
    ev.on_ready  = [this, attempt] { on_ready(attempt); };
    ev.on_notify = [this, attempt](const std::string& svc, const std::string& chr, const std::string& value) {
        if (attempt != attempt_)
            return;
        ...
    };
    ev.on_closed = [this, attempt](const std::string& why) { on_closed(attempt, why); };

    set_phase(Phase::Connecting);
    gatt_ = Gatt::connect(address, o, std::move(ev));
}

void PulseLink::close_gatt()
{
    if (!gatt_)
        return;
    ++attempt_;      // whatever of the old one is still in flight is now stale
    gatt_->close();  // and no callback of it runs again anyway
    gatt_.reset();
}
```

Every callback captures the attempt number it belongs to and does nothing if
a newer attempt has started. `close()` already guarantees that a closed
link's callbacks never run — but an *operation's* `done` you issued from
inside an old link's handler, a timer you scheduled for it, or a read whose
answer lands after you moved on, are yours to guard. The counter is the cheapest
bug-preventer there is. Every `Done` in `PulseLink` begins with `if (attempt != attempt_) return;`.

### Disconnecting

```cpp
void PulseLink::disconnect()
{
    retry_timer_.cancel();
    if (scan_for_saved_)
        stop_scan();
    close_gatt();
    error_.clear();
    set_phase(Phase::Idle);
}
```

Because `close()` runs no callback, *you* report the new state. And because
`disconnect()` is the person's choice, it cancels the retry timer — a link
that reconnects after the person said "disconnect" is a bug report waiting to
happen ([§10](#10-step-7--errors-and-reconnecting)).

## 7. Step 4 — what the device has

After `on_ready`, `services()` is the device's whole table:

```cpp
for (const dil::bt::Service& sv : gatt->services())
    for (const dil::bt::Characteristic& c : sv.characteristics)
        dil::log_info("pulse", "%s / %s  props 0x%02x", sv.uuid.c_str(), c.uuid.c_str(), c.properties);
```

`Characteristic::properties` is the specification's bitmask: `kRead`,
`kWrite`, `kWriteNoResponse`, `kNotify`, `kIndicate`, ... and
`c.has(dil::bt::kNotify)` tests one. (`samples/btprobe`'s GATT page lists
every characteristic like this and lets you read, write and subscribe each —
the tool to reach for when meeting a new gadget.)

Most code does not walk the table; it asks for what it needs:

```cpp
if (const dil::bt::Characteristic* c = gatt->find("180f", "2a19"))   // Battery Level
    if (c->has(dil::bt::kNotify)) ...
```

`find()` takes short or full UUIDs and returns null when the device does not
have it. That makes `on_ready` **the place to check the device is what you
think it is**:

```cpp
void PulseLink::on_ready(int attempt)
{
    if (attempt != attempt_ || !gatt_)
        return;

    // Is it what we want? A device that connects is not necessarily a strap.
    if (!gatt_->find(kHeartRateService, kMeasurement))
    {
        close_gatt();
        error_ = "that device is not a heart-rate monitor";
        if (picked_)
            set_phase(Phase::Idle);
        else
            schedule_retry();
        return;
    }
    ...
```

The Heart Rate profile, as `src/hr_protocol.h` names it:

```cpp
inline constexpr char kHeartRateService[]   = "180d";
inline constexpr char kMeasurement[]        = "2a37";   // notify: the beats
inline constexpr char kBodyLocation[]       = "2a38";   // read: chest, wrist, ...
inline constexpr char kControlPoint[]       = "2a39";   // write: 0x01 resets energy expended
inline constexpr char kBatteryService[]     = "180f";
inline constexpr char kBatteryLevel[]       = "2a19";   // read (and often notify): 0..100
inline constexpr char kDeviceInfoService[]  = "180a";
inline constexpr char kManufacturerName[]   = "2a29";   // read: UTF-8 text
inline constexpr char kGapService[]         = "1800";   // Generic Access, on every BLE device
inline constexpr char kGapDeviceName[]      = "2a00";   // read: the device's own name
```

A custom gadget has 128-bit UUIDs of its own instead
(`"395f2e00-7c4f-4a48-94e7-dafcf25ef34a"`, say); the code is the same. An
HM-10-style serial module — what an app's roaster is — has one service
`ffe0` with one characteristic `ffe1` that is both written to and notified
from.

## 8. Step 5 — receiving: notifications and reads

### Subscribing

```cpp
gatt_->subscribe(kHeartRateService, kMeasurement, true, [this, attempt](const Result& r) {
    if (attempt != attempt_ || r.ok)
        return;
    // Connected but deaf is worse than disconnected: give it up and retry.
    error_ = "subscribe: " + r.error;
    close_gatt();
    schedule_retry();
});
```

`subscribe(svc, chr, on, done)` writes the characteristic's CCCD — notify, or
indicate when that is all it offers — and from then on every value the device
sends arrives in `GattEvents::on_notify`. `subscribe(..., false, ...)` stops
them.

Do not ignore a failed subscribe. A link that is up but receives nothing
looks, to the person, exactly like a broken strap. An app drops the
device on this very failure, for the same reason.

**Order matters for request/response protocols:** subscribe *before* you
send the first command whose reply comes as a notification. A device that
honours the CCCD will not notify a reply to a central that has not
subscribed yet. Because operations queue in order (below), issuing the
subscribe first in `on_ready` is enough.

### `on_notify`, and comparing UUIDs

```cpp
ev.on_notify = [this, attempt](const std::string& svc, const std::string& chr, const std::string& value) {
    if (attempt != attempt_)
        return;
    // What dil::bt hands back is the full lower-case UUID; uuid() makes
    // the short ones the same shape.
    if (chr == uuid(kMeasurement))
    {
        const HeartRate hr = parse_heart_rate(value);
        if (hr.ok && ev_.on_heart_rate)
            ev_.on_heart_rate(hr);
    }
    else if (chr == uuid(kBatteryLevel) && !value.empty() && ev_.on_battery)
        ev_.on_battery((unsigned char)value[0]);
};
```

`chr == "2a37"` would never match: what arrives is
`"00002a37-0000-1000-8000-00805f9b34fb"`. Normalise your constant with
`dil::bt::uuid()`, once, and compare.

The value is a `std::string` of raw bytes — not text. Read bytes with
`(unsigned char)value[i]`.

### Parsing: keep it out of the link

`src/hr_protocol.cpp` turns a Heart Rate Measurement into a struct:

```cpp
// Flags, then the value, then what the flags say follows:
//   bit 0      the heart rate is a uint16 (else a uint8)
//   bits 1-2   sensor contact: bit 2 "supported", bit 1 "detected"
//   bit 3      energy expended follows, uint16 kJ
//   bit 4      RR intervals follow, uint16 each in 1/1024 s, to the end
HeartRate parse_heart_rate(const std::string& b)
{
    HeartRate hr;
    if (b.size() < 2)
        return hr;
    const int flags = u8(b, 0);
    size_t    i     = 1;
    if (flags & 0x01)
    {
        if (b.size() < 3)
            return hr;
        hr.bpm = u16(b, i);
        i += 2;
    }
    else
        hr.bpm = u8(b, i++);
    hr.contact_supported = (flags & 0x04) != 0;
    hr.contact           = (flags & 0x02) != 0;
    if (flags & 0x08)
    {
        if (i + 2 > b.size())
            return hr;
        hr.energy_kj = u16(b, i);
        i += 2;
    }
    if (flags & 0x10)
        for (; i + 2 <= b.size(); i += 2)
            hr.rr_ms.push_back(u16(b, i) * 1000 / 1024);
    hr.ok = true;
    return hr;
}
```

GATT values are little-endian. **Check every length** — a device that sends
a short packet must not crash your app. And because it is a pure function, it
gets tests of its own with hand-made bytes:

```cpp
DIL_TEST(HeartRateBytes, uint16_energy_and_rr)
{
    // flags 0x19: uint16 value, energy present, RR present
    const HeartRate hr = parse_heart_rate(std::string("\x19\x2c\x01\x10\x00\x00\x04\x00\x02", 9));
    VERIFY(hr.ok);
    COMPARE(hr.bpm, 300);
    COMPARE(hr.energy_kj, 16);
    COMPARE((int)hr.rr_ms.size(), 2);
    COMPARE(hr.rr_ms[0], 1000);
    COMPARE(hr.rr_ms[1], 500);
}
```

(Mind the explicit length in `std::string("...", 9)`: these bytes contain
zeros.)

### Into the screen

The bridge turns the event into properties:

```cpp
ev.on_heart_rate = [](const HeartRate& hr) {
    ui::Ble::set_bpm(hr.bpm);
    ui::Ble::set_contact(!hr.contact_supported || hr.contact);
    if (!hr.rr_ms.empty())
        ui::Ble::set_rrMs(hr.rr_ms.back());
    ui::Ble::set_beats(ui::Ble::beats() + 1);
};
```

and the page reads them:

```dil
Text {
    width: fill
    horizontalAlignment: Text.AlignHCenter
    pixelSize: 96
    color: Ble.phase == Phase.Connected ? Theme.labelColor : Theme.onSurfaceVariant
    text: Ble.phase == Phase.Connected && Ble.bpm > 0 ? "{Ble.bpm}" : "--"
}
Label {
    width: fill
    horizontalAlignment: Text.AlignHCenter
    visible: Ble.phase == Phase.Connected && !Ble.contact
    color: Theme.error
    text: dTr("No skin contact: wet the strap's electrodes")
}
```

That is the whole round trip: radio → `on_notify` → parser → event → global
setter → the bindings that read `Ble.bpm`, in the same frame. Nothing polls.

![Connected: the beats, the body location, the battery and the last RR interval](images/bluetooth/heart-connected.png)

### Reads

```cpp
if (gatt_->find(kHeartRateService, kBodyLocation))
    gatt_->read(kHeartRateService, kBodyLocation, [this, attempt](const Result& r) {
        if (attempt == attempt_ && r.ok && !r.value.empty() && ev_.on_location)
            ev_.on_location(body_location_name((unsigned char)r.value[0]));
    });
```

`Result` is `ok`, `value` (a read's bytes), `number` (an MTU or an RSSI) and
`error`. Each `done` comes **exactly once**: with the answer, with
`"timed out"` (`op_timeout_ms`), or with `"disconnected"` if the link drops
first — except after `close()`, when nothing comes.

### The operation queue

`on_ready` in Pulse issues five operations back to back — subscribe, read
location, read battery, subscribe battery, read manufacturer — without
waiting for any of them. That is safe because **`dil::bt` queues GATT
operations**: Android runs one at a time and *silently drops* anything
issued while one is outstanding, so `dil::bt` holds each until the previous
one answered (or timed out). Operations asked before `on_ready` wait for it.
You never need your own queue for correctness; you only need one if you want
to *coalesce* (send the latest knob position, not every intermediate one —
`dil::Coalescer` does that; see the C++ back-ends chapter).

### When the advertised name is missing: GAP Device Name

Connect straight from a saved address with nothing remembered, or to a device
whose adverts carry no name, and you know only an address. Every BLE device
has Generic Access `1800` / Device Name `2a00`:

```cpp
if (name_.empty() && gatt_->find(kGapService, kGapDeviceName))
    gatt_->read(kGapService, kGapDeviceName, [this, attempt](const Result& r) {
        if (attempt != attempt_ || !r.ok || r.value.empty())
            return;
        name_ = r.value;
        remember(address_, name_);   // heal the stored name too
        changed();
    });
```

(an app does the same, and heals its database row with the name.)

## 9. Step 6 — sending: writes

```cpp
void PulseLink::reset_energy()
{
    if (phase_ != Phase::Connected || !gatt_)
        return;
    if (!gatt_->find(kHeartRateService, kControlPoint))
    {
        error_ = "this strap has no control point";
        changed();
        return;
    }
    const int attempt = attempt_;
    gatt_->write(kHeartRateService, kControlPoint, std::string("\x01", 1), WriteType::WithResponse,
                 [this, attempt](const Result& r) {
                     if (attempt != attempt_)
                         return;
                     error_ = r.ok ? std::string() : "reset: " + r.error;
                     changed();
                 });
}
```

- `WriteType::Default` writes with a response when the characteristic allows
  it; `WithResponse` insists; `NoResponse` is a "write command" — faster, no
  acknowledgement, and the right choice for a stream of small control
  updates (a knob, a slider).
- The value is bytes. `std::string("\x01", 1)` — always give the length when
  a byte may be zero.
- A write with a response that the device refuses comes back as
  `GATT status 3 (write not permitted)` and friends.

### How much fits: the MTU

With the default MTU of 23, one write or notification carries **20 bytes**.
For more, ask for a bigger MTU at connect time:

```cpp
GattOptions o;
o.mtu = 247;   // asked for right after discovery, before on_ready
...
gatt->mtu();   // what was actually negotiated: the device may settle lower
```

`request_mtu(n, done)` asks again later (answer in `r.number`). Windows and
Apple negotiate the MTU themselves; there, both answer what was negotiated
and an app cannot change it.

Anything larger than `mtu() - 3` you split yourself. A sketch:

```cpp
void send_frame(dil::bt::Gatt& g, const std::string& frame)
{
    const size_t chunk = (size_t)g.mtu() - 3;   // the ATT header
    for (size_t at = 0; at < frame.size(); at += chunk)
        g.write(kService, kRx, frame.substr(at, chunk), dil::bt::WriteType::NoResponse, nullptr);
}
```

The writes queue in order, so the chunks arrive in order. (Whether the
device can reassemble them is its protocol's business — many gadgets frame
with a length byte or a terminator.)

### Writing from another thread

`dil::bt` is the frame thread's. A worker thread that produces data (an
upload, a sequencer) hands each write over with `dil::post`, which runs tasks
in the order posted:

```cpp
void BluetoothManager::write(const std::string& s)
{
    // The upload workers write from their own thread, and dil::bt is the
    // frame thread's: hand it over, in order (posts run in the order made).
    dil::post([this, s] {
        if (m_gatt && m_serviceReady)
            m_gatt->write(kService, kCharacteristic, s, dil::bt::WriteType::WithResponse,
                          [](const dil::bt::Result& r) { ... });
    });
}
```

(That one is an app's, verbatim.)

### The screen side

```dil
Button {
    visible: Ble.phase == Phase.Connected
    text: dTr("Reset energy")
    onClicked: { Ble.resetEnergy() }
}
```

One function per *meaning*, not one per characteristic: the screen says
"reset energy", the link knows that is `0x01` to `2a39`.

## 10. Step 7 — errors, and reconnecting

### What errors look like

Everything that fails says why, as text:

| where | typical text |
| --- | --- |
| `Scan` `on_stopped` | `"bluetooth is off"`, `"no permission"`, `"scanning too frequently"`, `"unsupported"` |
| `Gatt` `on_closed` | `""` (clean disconnect), `"timed out"`, `"GATT status 8 (connection timed out)"`, `"GATT status 19 (the device disconnected)"`, `"GATT status 62 (the connection failed to establish)"`, `"GATT status 133 (the connection failed)"`, `"unknown device ..."`, `"peripheral gone"` |
| an operation's `Result::error` | `"timed out"`, `"disconnected"`, `"no such characteristic"`, `"GATT status 5 (insufficient authentication)"`, `"GATT status 15 (insufficient encryption)"`, `"GATT status 3 (write not permitted)"` |

Android's GATT status numbers are kept in the text so you can search for
them. Status **133** on a connect is Android's own unexplained failure;
`dil::bt` retries it `retries` times (2) before `on_closed`.

Show the person a short form, log the whole thing. Pulse keeps one
`last_error()` and shows it under the status line.

### Two kinds of failure

The decision that matters is *who started this attempt*:

```cpp
void PulseLink::on_closed(int attempt, const std::string& why)
{
    if (attempt != attempt_)
        return;
    gatt_.reset();
    if (was_up_)
        error_ = why.empty() ? "the strap disconnected" : "lost: " + why;
    else
        error_ = "could not connect: " + (why.empty() ? std::string("no answer") : why);

    // The person picked a strap and it never came up: tell them, do not insist.
    if (picked_ && !was_up_)
    {
        set_phase(Phase::Idle);
        return;
    }
    schedule_retry();
}
```

- The person tapped a strap in the list and it never connected → say so,
  go idle. They are looking at the screen; they will tap again or pick
  another.
- The remembered strap (at start-up, or a link that was up and dropped) →
  retry by itself, quietly, for as long as the app runs.

### Back-off

```cpp
int PulseLink::backoff_ms(int failures)
{
    static const int kSteps[] = { 1000, 2000, 5000, 10000, 30000 };
    const int        last     = (int)(sizeof kSteps / sizeof kSteps[0]) - 1;
    return kSteps[failures < 0 ? 0 : failures > last ? last : failures];
}

void PulseLink::schedule_retry()
{
    if (!running_ || phase_ == Phase::Off)
        return;
    if (saved_.empty())
    {
        set_phase(Phase::Idle);
        return;
    }
    const int wait = backoff_ms(failures_);
    ++failures_;
    retry_timer_.cancel();
    retry_timer_ = dil::after(wait, [this] { retry(); });
    set_phase(Phase::Waiting);
}
```

A strap that walked out of range comes back in a second; one that is in a
drawer is not worth hammering every second all evening. `failures_` goes back
to 0 on the first successful `on_ready`. `dil::after` returns a
`dil::TimerHandle`; keep it so you can `cancel()` it (`disconnect()`,
`stop()` and `retry_now()` all do).

### What to retry: connect, then scan

```cpp
// Two straight connects to the saved address, then a scan for it every third
// try -- and at once when the platform no longer knows the address at all.
void PulseLink::retry()
{
    if (!running_ || saved_.empty())
        return;
    if (power() != Power::On)
    {
        set_phase(Phase::Off);
        return;
    }
    if (failures_ % 3 == 0 || contains(error_, "unknown device"))
        scan_for_saved();
    else
        open(saved_.address, false);
}
```

A direct connect is the fast path, but a scan that *hears* the device first
is more robust: some peripherals only accept connections while advertising,
and a Mac (or BlueZ without its experimental API) needs to have heard a
device before it can connect to it. `scan_for_saved()` is a filtered scan
that connects the moment the saved address appears:

```cpp
void PulseLink::scan_for_saved()
{
    stop_scan();
    ScanOptions o;
    o.services      = { kHeartRateService };
    o.duration_ms   = 15000;
    scan_for_saved_ = true;
    scan_ = Scan::start(
        o,
        [this](const Advert& a) {
            if (!same_address(a.address, saved_.address))
                return;
            const std::string address = a.address;   // stop() below frees the advert's scan
            stop_scan();
            open(address, false);
        },
        [this](const std::string& why) {
            scan_.reset();
            scan_for_saved_ = false;
            if (!why.empty())
                error_ = "scan: " + why;
            schedule_retry();   // not heard this time either
        });
    changed();
}
```

Stopping a scan from inside its own `on_found` is fine (no callback of it
runs again) — but copy what you need out of the `Advert` first.

`dil::bt::Link` makes the same trade by itself: `remembered_attempts` (3)
failed connects on the saved address, then one scan round
([§13](#13-the-shortcut-dilbtlink)).

### The adapter, and the app coming back

Two outside events should cut a back-off short:

```cpp
void PulseLink::power_changed(Power p)
{
    if (!running_)
        return;
    if (p == Power::On && phase_ == Phase::Off)
        start();   // the adapter is back: carry on where we were
    else if (p == Power::Off || p == Power::Unsupported)
    {
        // Every link and scan ends by itself (on_closed / on_stopped with a
        // reason); closing them here first keeps those from scheduling retries.
        retry_timer_.cancel();
        stop_scan();
        close_gatt();
        set_phase(Phase::Off);
    }
}
```

and, from the root's `onActivated` (the app came to the front), the bridge
calls `retry_now()`, which skips the remaining wait:

```cpp
void PulseLink::retry_now()
{
    if (phase_ != Phase::Waiting)
        return;
    retry_timer_.cancel();
    retry();
}
```

The screen gets a button for the same thing:

```dil
Button {
    visible: Ble.savedAddress != "" && (Ble.phase == Phase.Idle || Ble.phase == Phase.Waiting)
    text: Ble.phase == Phase.Waiting ? dTr("Retry now") : dTr("Connect")
    onClicked: { Ble.reconnect() }
}
```

### Android's `auto_connect`

`GattOptions::auto_connect = true` hands the waiting to Android: the connect
stays pending, however long, and completes when the device comes into range —
cheaper on the battery than a retry loop, slower to connect (Android scans
for it at a low duty cycle), and only for a device the phone has seen before.
Note that `connect_timeout_ms` still applies, so set it high if you use it.
Pulse keeps `auto_connect` off and does its own back-off, because it wants to
show *Waiting* with a retry button, and because the loop is the same on every
platform.

### In the background

All callbacks run on the frame thread, and **the frame thread does not run
while the Android activity has no window** (the app is in the background).
The link stays up at the OS level, and what arrives meanwhile is held and
delivered in order when the app comes back — but nothing of yours runs in
between, retries included. For a heart-rate *display* that is right. An app
that must record in the background needs work of its own outside the
activity (see `dil::work` in the reference), and is beyond what `dil::bt`
does today. If you do not need the stream while hidden, unsubscribe in
`onSuspended` and subscribe again in `onActivated`; that also keeps the held
queue from growing.

## 11. Step 8 — remembering the device

The person picks their strap once; from then on the app should connect to it
at start-up without being asked, without a scan if possible.

### What to store

```cpp
struct SavedDevice
{
    std::string address;      // a MAC address, or a Mac's per-host identifier
    std::string name;
    bool        bound = false;   // "only this strap" -- step 9

    bool empty() const { return address.empty(); }
};
```

The **address** is what connects. The **name** is for the screen — and for a
display before the first connect of a run. Store it when you learn it, heal
it when you learn better (GAP Device Name, above).

### Where to store it: an interface, then `dil::settings`

```cpp
class DeviceStore
{
public:
    virtual ~DeviceStore() {}
    virtual SavedDevice load()                       = 0;
    virtual void        save(const SavedDevice& d)   = 0;
};
```

The link takes a `DeviceStore&`. The app's (`src/device_store.cpp`) uses
`dil::settings`, the same file `persist property` writes:

```cpp
const char kAddress[] = "pulse.device.address";
const char kName[]    = "pulse.device.name";
const char kBound[]   = "pulse.device.bound";

class SettingsStore : public DeviceStore
{
public:
    SavedDevice load() override
    {
        SavedDevice d;
        d.address = dil::settings::get_string(kAddress, "");
        d.name    = dil::settings::get_string(kName, "");
        d.bound   = dil::settings::get_bool(kBound, false);
        return d;
    }

    void save(const SavedDevice& d) override
    {
        // Written through at once (temp file + rename), so a kill right after
        // a connect still remembers the strap.
        dil::settings::set_string(kAddress, d.address);
        dil::settings::set_string(kName, d.name);
        dil::settings::set_bool(kBound, d.bound);
    }
};
```

and the tests use a `MemoryStore` ([§15](#15-testing-without-a-radio-dilbtfake)).
Keys dilc does not generate (`persist` keys are `<Component>.<property>`) are
left alone by everything else sharing the file.

Other homes, for other apps:

- **A `persist property`** on a component, if the screen owns the choice and
  the C++ only needs it when told (pass it into `Ble.start(address)`).
- **A table** when there is history: an app keeps every roaster it has
  connected to (`Database::getLastConnectedDevices()`), seeds its candidate
  queue with them at start-up, and updates the name row when GAP tells it.
  With `.qry` that is a few lines (see [the .qry guide](qry/README.md)).

### When to save

On the first **successful** `on_ready`, not on the tap:

```cpp
    was_up_   = true;
    failures_ = 0;
    error_.clear();
    remember(gatt_->address(), name_);
    set_phase(Phase::Connected);
```

A device the person tapped that turned out not to be a strap (`on_ready`
rejected it) is never remembered.

### Start-up: connect without a scan

```cpp
void PulseLink::start()
{
    running_ = true;
    saved_   = store_.load();
    ...
    else if (!saved_.empty())
        open(saved_.address, false);   // no scan first: a known address connects directly
    else
        set_phase(Phase::Idle);
}
```

The test that pins it down makes the strap *invisible to scans* and connects
anyway:

```cpp
DIL_TEST_F(Drain, saved_strap_connects_without_a_scan)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:00:02", "Acme HR 2");
    wire_strap(strap);
    strap.advertising = false;   // a scan would never hear it: only the address can reach it
    MemoryStore store;
    store.saved.address = strap.address;
    ...
    link.start();
    VERIFY(link.phase() == Phase::Connecting);
    VERIFY(pump_until(2000, [&] { return link.phase() == Phase::Connected; }));
}
```

And in the preview, a second run with the same settings file comes up
connected without a tap:

![After a restart: the remembered strap, connected straight away](images/bluetooth/heart-after-restart.png)

### What an "address" is, per platform

| platform | `Advert::address` / `Gatt::address()` | survives |
| --- | --- | --- |
| Android | the MAC address, `"AA:BB:CC:DD:EE:FF"` | yes — unless the device uses a *random resolvable* address and is not bonded (many phones and some wearables rotate theirs every ~15 min) |
| Windows | the MAC address, upper case | yes |
| Linux | the MAC address | yes |
| macOS, iOS | an identifier UUID **this host** made up, `"6F1A...-..."` | on this host, until its Bluetooth caches reset; another Mac does not share it |

So: a saved address **is per host on Apple** — never sync it between
devices, and expect a saved MAC from another platform to fail with
`unknown device ...` on a Mac (which is why `retry()` falls back to a scan on
that error). Compare addresses case-insensitively (Pulse's `same_address()`).
A gadget that rotates its address cannot be remembered by address at all —
remember it by name prefix, service UUID or manufacturer data and find it by
scanning ([§12](#12-step-9--binding-to-one-device)).

### Forgetting

```cpp
void PulseLink::forget()
{
    disconnect();
    saved_ = SavedDevice();
    store_.save(saved_);
    for (Found& f : found_)
        f.saved = false;
    changed();
}
```

```dil
Pane {
    width: fill
    visible: Ble.savedAddress != ""

    VerticalLayout {
        width: fill
        spacing: 4

        Label { text: dTr("Remembered: %1").arg(Ble.savedName) }
        Label {
            width: fill
            wrapMode: Text.WrapAnywhere
            fontSize: Theme.smallFontSize
            color: Theme.onSurfaceVariant
            text: Ble.savedAddress
        }
        HorizontalLayout {
            width: fill
            height: content
            spacing: 8

            Switch {
                stretch: 1
                text: dTr("Only this strap")
                checked: Ble.bound
                onToggled: { Ble.setBound(checked) }
            }
            Button {
                text: dTr("Forget")
                onClicked: { Ble.forget() }
            }
        }
    }
}
```

![The remembered strap, with its switch and Forget](images/bluetooth/straps-remembered.png)

Note the `Switch`'s `checked: Ble.bound` with `onToggled` writing *through
the link*, not to a local property: the source of truth is the saved device,
and the switch follows it back. (A switch the C++ refuses — no saved strap —
snaps back by itself.)

## 12. Step 9 — binding to one device

"Remember the last strap" and "only ever this strap" are different promises.
The first is a convenience; the second is a rule — a kiosk paired with one
sensor, a controller that must never drive the neighbour's gadget, a clinic
tablet bound to one patient's monitor. Pulse's "Only this strap" switch is the
second.

### Binding by address

A bound `SavedDevice` changes three things:

1. **The list hides everyone else** (in the scan's `on_found`):

   ```cpp
   // Bound to one strap: the others are not even shown.
   if (saved_.bound && !same_address(a.address, saved_.address))
       return;
   ```

2. **Connecting to anyone else is refused**:

   ```cpp
   void PulseLink::connect(const std::string& address)
   {
       if (saved_.bound && !same_address(address, saved_.address))
       {
           error_ = "bound to " + (saved_.name.empty() ? saved_.address : saved_.name) + ": unbind it first";
           changed();
           return;
       }
       ...
   ```

3. **`on_ready` checks identity again** — the list and the button are UI; the
   rule belongs where the connection is made:

   ```cpp
   if (saved_.bound && !same_address(gatt_->address(), saved_.address))
   {
       close_gatt();
       error_ = "not the bound strap";
       set_phase(Phase::Idle);
       return;
   }
   ```

Binding is to one strap: `remember()` clears `bound` whenever a *different*
address is saved, so unbinding and picking another starts unbound.

```dil
Label {
    stretch: 1
    text: Ble.bound ? dTr("bound: other straps are hidden") : dTr("%n found", "", Ble.found.length)
}
```

![Bound: other straps are hidden from the list](images/bluetooth/straps-bound.png)

### Binding by something other than the address

When the address is not stable (rotating random addresses, a Mac's
per-host identifiers synced between machines, a fleet of identical gadgets
where "any of ours" is the rule), bind by what the device *says*:

```cpp
// By advertised service: only our product's custom service.
ScanOptions o;
o.services = { "395f2e00-7c4f-4a48-94e7-dafcf25ef34a" };

// By name prefix, as an app and another app do ("an app", "a third app").
if (!starts_with_ci(a.name, prefix)) return;

// By manufacturer data: company id + a serial number in the bytes.
if (a.manufacturer_id != 0x0059 || a.manufacturer_data.compare(0, 4, serial) != 0) return;
```

and **confirm after connecting**: read a serial-number characteristic
(Device Information `180a` / `2a25`, or your own) in `on_ready` and reject a
mismatch with `close()`. An advert can be imitated by anything; a value
behind an encrypted characteristic cannot (below).

`dil::bt::Link` ([§13](#13-the-shortcut-dilbtlink)) binds by name prefix and by
whatever its `on_ready` accepts.

### Pairing and bonding

`dil::bt` has **no `pair()` call**. Bonding happens the way the platform does
it:

- **BLE, Android:** when you touch a characteristic that needs encryption,
  the operation fails with `GATT status 5 (insufficient authentication)` or
  `15 (insufficient encryption)` and Android starts pairing (its own dialog,
  with the PIN or passkey the device asks for). Retry the operation once the
  person has finished. A device can also be paired beforehand in the phone's
  Bluetooth settings.
- **Classic (RFCOMM), Android:** `RfcommOptions::secure = true` (the default)
  asks for an encrypted, authenticated link, which **pairs first** when the
  device is not paired yet — the system asks for the PIN (an HC-05's is 1234
  or 0000). `secure = false` is for a device that cannot pair.
- **Windows, Linux, Apple:** pair in the system's Bluetooth settings first;
  CoreBluetooth pairs by itself when an encrypted characteristic is touched.

`dil::bt::paired()` lists the bonded devices (Android: Classic and LE;
Windows: paired LE devices; Linux: BlueZ's `Paired` devices; Apple: empty).
Two uses for it:

- **"Prefer a bonded device":** before scanning, look through `paired()` for
  one of your kind (by name prefix) and connect to it directly.
- **An RFCOMM device list**, since an HC-05 has to be paired to be talked to
  ([§14](#14-classic-bluetooth-an-rfcomm-serial-port)).

Bonding is also what makes a rotating-address device rememberable: once
bonded, Android resolves its random address to a stable identity.

## 13. The shortcut: `dil::bt::Link`

Everything in steps 3, 7, 8 and part of 9 is a common shape — "find a device
of my kind, connect, keep it connected, let the person pick another" — and
`dil::bt::Link` (`dil/bt/dil_bt_link.h`) is that shape, ready-made. An app's
`BleLink` is built on it.

```cpp
#include "dil/bt/dil_bt_link.h"

dil::bt::LinkConfig cfg;
cfg.name_prefix         = "Acme HR";   // case-insensitive; "" takes any name
cfg.services            = { "180d" };  // scan only for Heart Rate advertisers (empty: everything)
cfg.scan_duration_ms    = 15000;
cfg.retry_delay_ms      = 5000;        // between failed attempts
cfg.remembered_attempts = 3;           // failures on the saved address before one round scans instead
cfg.gatt.mtu            = 0;           // handed to every Gatt::connect

dil::bt::LinkEvents ev;
ev.on_ready = [](std::shared_ptr<dil::bt::Gatt> g) {
    if (!g->find("180d", "2a37"))
        return false;                // not one of ours: Link moves on
    g->subscribe("180d", "2a37", true, [](const dil::bt::Result&) {});
    return true;                     // keep it
};
ev.on_notify = [](const std::string&, const std::string& chr, const std::string& v) {
    if (chr == dil::bt::uuid("2a37"))
        show(pulse::parse_heart_rate(v));
};
ev.on_disconnected     = [](const std::string& why) { ... };   // an accepted link dropped
ev.on_connect_failed   = [](const std::string& address, const std::string& why) { ... };   // an attempt failed
ev.on_scanning_changed = [] { ... };
ev.on_discovered_changed = [] { ... };                         // selector mode's list moved

auto link = dil::bt::Link::create(cfg, ev);
link->set_remembered(saved_address);   // "" = none yet; persistence is yours
link->start();
```

The loop, at `start()` and after every disconnect or rejection:

- A remembered address connects directly — no scan needed.
- After `remembered_attempts` failures in a row on it (3 by default: the
  connect failed or timed out, or `on_ready` said no), one round **scans
  instead**: the device may have changed how it advertises, or the system may
  not know the address yet. That scan takes the remembered address whatever
  name it advertises (unless its last try connected and `on_ready` said no —
  then the address works, and the scan treats it like any other device), and
  any other name-prefix match too — so an app bound to
  one device says no to strangers in `on_ready`
  ([§12](#12-step-9--binding-to-one-device)). The round after it tries the
  address again. `remembered_attempts = 0` never scans while something is
  remembered.
- With nothing remembered, a name-prefix scan connects to the first match.
- Every scan the loop makes carries `cfg.services` as its filter. Give it the
  service your gadget advertises: Android refuses an **unfiltered** scan
  while the screen is off, and a filtered one also skips the kettle next
  door. (A device that advertises its name but not the service is then not
  found — check what yours puts in its advert.)
- `on_ready` decides whether to keep a connected candidate.
- A failed attempt fires `on_connect_failed(address, why)` and waits
  `retry_delay_ms`.
- A **lost** connection (`on_disconnected`) reconnects at once — on the next
  frame — and only a failure of that first attempt waits `retry_delay_ms`.

**Selector mode** is the device-picker screen:

```cpp
link->open_selector();            // drop any connection; continuous scan, no name filter; never auto-connects
// ... list link->discovered() (a std::vector<dil::bt::Device>, deduped, first-seen order)
link->connect_now(address);       // the "Select" button: leaves selector mode and connects
saved = address;                  // remembering it is the caller's job
link->set_remembered(address);
link->close_selector();           // or this, to go back to the normal loop without picking
```

The selector's scan has no name filter, and no service filter either unless
you set `cfg.selector_uses_services = true` — a picker usually wants to show
everything nearby.

Use `Link` when its loop is the behaviour you want. Write your own (as Pulse
does) when you want what it does not do — and know these, read from
`dil/bt/dil_bt_link.cpp` (each is pinned by a case in
`samples/btguide/tests/tst_pulse_link.cpp` or `dil/bt/test/fake/`):

- Remembering is yours: `Link` never changes `remembered()`, even when the
  fallback scan connected it to a different device. Save the new address in
  `on_ready` if that is what you want, or reject the stranger there.
- Selector mode lists every device it hears (`discovered()`), and
  `connect_now()` does not remember anything — both pinned by
  `link_selector_lists_and_connects_now`.
- `on_ready` runs **before** `connected()` turns true and before
  `device_name()` / `device_address()` are set; read the `Gatt` you are given.
- `on_connect_failed` is for attempts that never got as far as `on_ready`. A
  candidate `on_ready` rejected is not reported (you said no yourself).
- The retry delay is one fixed `retry_delay_ms`, not a growing back-off like
  Pulse's ([§10](#10-step-7--errors-and-reconnecting)); only the first
  attempt after a lost connection skips it.
- `set_name_prefix()`, `set_services()` and `set_scan_duration_ms()` take
  effect on the **next** scan.

## 14. Classic Bluetooth: an RFCOMM serial port

BLE is for gadgets designed this decade; a lot of hardware still speaks
Classic Bluetooth's Serial Port Profile — the HC-05/HC-06 modules on hobby
boards, OBD-II dongles, label printers, older GPS receivers. `dil::bt::Rfcomm`
is a byte stream to one, with **`dil::net::tcp`'s event shape**, so protocol
code written for a TCP socket runs over it unchanged. **Android only**: on
every other platform it fails at once with `"unsupported"`.

### Finding it

```cpp
// The paired devices: an HC-05 must be paired before you can talk to it.
std::vector<dil::bt::Device> devices = dil::bt::paired();

// Or discover the ones that are not paired yet: the system's ~12 s inquiry.
auto discovery = dil::bt::Discovery::start(
    [](const dil::bt::Device& d) { /* the same one may come twice */ },
    [](const std::string& why) { /* once; "" when it finished */ });
```

Discovery slows every Bluetooth link the phone has while it runs, and
`Rfcomm::connect()` cancels it — stop it yourself as soon as the person picks.

Pulse's Serial page lists `paired()`:

```cpp
void list_paired()
{
    std::vector<ui::PairedDevice> rows;
    for (const dil::bt::Device& d : SerialLink::paired_devices())
    {
        ui::PairedDevice p;
        p.address = d.address;
        p.name    = d.name.empty() ? d.address : d.name;
        rows.push_back(p);
    }
    ui::Ble::set_paired(rows);
}
```

### A line terminal: `SerialLink`

```cpp
void SerialLink::connect(const std::string& address, bool secure)
{
    close();
    dil::bt::RfcommOptions o;   // the Serial Port Profile's UUID by default
    o.secure = secure;          // secure pairs first when it has to; an adapter that cannot pair needs false

    dil::bt::StreamEvents ev;   // dil::net::tcp's shape: the same protocol code runs over either
    ev.on_connected = [this] { state("connected"); };
    ev.on_data      = [this](const std::string& bytes) {
        // A chunk is however much arrived, not a message: split it ourselves.
        pending_ += bytes;
        size_t nl;
        while ((nl = pending_.find('\n')) != std::string::npos)
        {
            std::string line = pending_.substr(0, nl);
            pending_.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (ev_.on_line)
                ev_.on_line(line);
        }
    };
    ev.on_closed = [this](const std::string& why) {
        link_.reset();
        state(why.empty() ? "closed by the device" : "closed: " + why);
    };
    pending_.clear();
    link_ = dil::bt::Rfcomm::connect(address, o, std::move(ev));
    state("connecting");
}

bool SerialLink::send_line(const std::string& text) { return link_ && link_->send(text + "\r\n"); }
```

The one thing to internalise: **`on_data` is a chunk, not a message.** A
stream has no packet boundaries; "OK\r\n" may arrive as "O" and "K\r\n", or
glued to the next reply. Frame it yourself — by line, by length prefix, by
terminator.

- `RfcommOptions::uuid` defaults to `dil::bt::kSerialPortUuid`
  (`00001101-...`); a device with a custom RFCOMM service gives its own.
- `send()` queues bytes in order and is false when not connected.
- `close()` runs no callback, so `SerialLink::close()` reports `"closed"`
  itself.

### The page

```dil
SerialPage : VerticalLayout {
    property bool secure: true

    padding: 16
    spacing: 8

    HorizontalLayout {
        width: fill
        height: content
        spacing: 8

        Button {
            text: dTr("Paired devices")
            onClicked: { Ble.listPaired() }
        }
        CheckBox {
            text: dTr("secure")
            checked: secure
            onToggled: { secure = checked }
        }
        Label {
            stretch: 1
            text: Ble.serialState
        }
    }

    for d in Ble.paired {
        ItemDelegate {
            width: fill
            text: d.name
            onClicked: { Ble.serialConnect(d.address, secure) }
        }
    }

    HorizontalLayout {
        width: fill
        height: content
        spacing: 8

        TextField {
            id: line
            stretch: 1
            placeholderText: dTr("AT")
        }
        Button {
            text: dTr("Send")
            enabled: Ble.serialState == "connected"
            onClicked: { Ble.serialSend(line.text); line.text = "" }
        }
    }

    ScrollView {
        width: fill
        stretch: 1

        Text {
            width: fill
            wrapMode: Text.WrapAnywhere
            text: Ble.serialLog
        }
    }
}
```

## 15. Testing without a radio: `dil::bt::fake`

`dil/bt/dil_bt_fake.cpp` is a **whole `dil::bt` backend** over in-process,
scriptable peripherals. A desktop test links it *instead of*
`dil_bt_none.cpp` / `dil_bt_android.cpp`, and the code under test —
`PulseLink`, `dil::bt::Link`, anything written against `dil_bt.h` — runs
unchanged. This is why the link was kept free of screen types in
[§3](#3-the-shape-of-a-bluetooth-app).

### The project

`samples/btguide/tests/CMakeLists.txt`:

```cmake
include("${REPO}/dil/test/dil_test.cmake")

add_library(btguide_ble STATIC
    "${REPO}/dil/bt/dil_bt.cpp"          # uuid(), power_name()
    "${REPO}/dil/bt/dil_bt_fake.cpp"     # the backend: Scan, Gatt, power() ... over fake::Peripheral
    "${REPO}/dil/bt/dil_bt_link.cpp"     # dil::bt::Link, for the Link cases
    "${REPO}/dil/runtime/dil_after.cpp"  # dil::after / dil::post, which every callback goes through
    "${APP}/src/hr_protocol.cpp"
    "${APP}/src/pulse_link.cpp")
target_include_directories(btguide_ble PUBLIC "${REPO}" "${APP}/src")

dil_add_test(btguide_pulse_test
    SOURCES tst_pulse_link.cpp
    LIBS    btguide_ble)
```

Run it with `.\tests\dil-test.ps1 -Suites samples\btguide\tests` (or the
cmake / ctest lines at the file's top).

### A fake strap

```cpp
void wire_strap(dil::bt::fake::Peripheral& p)
{
    using namespace dil::bt;
    p.add_characteristic(kHeartRateService, kMeasurement, kNotify);
    p.add_characteristic(kHeartRateService, kBodyLocation, kRead, std::string("\x01", 1));   // chest
    p.add_characteristic(kHeartRateService, kControlPoint, kWrite);
    p.add_characteristic(kBatteryService, kBatteryLevel, kRead | kNotify, std::string("\x55", 1));   // 85 %
    p.add_characteristic(kDeviceInfoService, kManufacturerName, kRead, "Acme");
    p.add_characteristic(kGapService, kGapDeviceName, kRead, p.name);
}
```

A `Peripheral` advertises and accepts connections for as long as it exists;
its destructor withdraws it (a connected `Gatt` closes with
`"peripheral gone"`). Several can exist at once. The knobs:

| | |
| --- | --- |
| `notify(svc, chr, bytes)` | as if the device sent it (only to a subscribed central, like a real CCCD) |
| `set_value(svc, chr, bytes)` | what a read returns from now on |
| `write_log()` / `clear_write_log()` | every write received: service, characteristic, value, with or without response |
| `is_subscribed(svc, chr)` | |
| `disconnect_now(why)` | out of range: `on_closed(why)` |
| `advertising = false` | scans never report it (a direct connect still works) |
| `connectable = false` | every connect fails |
| `fail_next_connect = true` | the next connect fails, once |
| `advertised_services = { "180f" }` | what its advert carries — what a scan's `services` filter matches, and `Advert::services`. Empty (the default): every service it declared |
| `connect_delay_ms`, `rssi`, `mtu` | |

### The radio: power and permission

The adapter itself is scripted too — free functions in `dil::bt::fake`:

| | |
| --- | --- |
| `set_power(Power::Off)` | the person switched Bluetooth off: running scans end with `on_stopped("bluetooth is off")`, live connections close with `"bluetooth is off"`, new ones fail on the next frame with the same words, and `on_power_changed` hears it |
| `set_power(Power::On)` | back on (heard by `on_power_changed` too) |
| `set_power_on_answer(false)` | `request_power_on()` while off is the person tapping *Deny*; `true` (the default) is *Allow*: `TurningOn`, then `On` |
| `set_access(false)` | permission refused: `has_access()` false, scans and connects fail with `"no permission"` |
| `set_access_answer(true)` | what the permission dialog answers when `request_access()` asks; `true` grants from then on |
| `reset_radio()` | everything back to on and allowed — call it in a fixture's `cleanup()` |

The error strings are the ones the real backends use, so the code that turns
them into words on the screen is tested too. Pulse's adapter step
([§4](#4-step-1--the-adapter-and-the-permissions)) as a case:

```cpp
DIL_TEST_F(Drain, refused_permission_until_the_dialog_grants_it)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:01:0B", "Acme HR 1B");
    wire_strap(strap);
    dil::bt::fake::set_access(false);
    dil::bt::fake::set_access_answer(true);
    VERIFY(!dil::bt::has_access());

    std::string          why = "-";
    dil::bt::ScanOptions opts;
    opts.duration_ms = 100;
    auto scan        = dil::bt::Scan::start(opts, [](const dil::bt::Advert&) {},
                                            [&](const std::string& w) { why = w; });
    VERIFY(pump_until(300, [&] { return why != "-"; }));
    COMPARE(why, std::string("no permission"));

    int granted = -1;
    dil::bt::request_access([&](bool g) { granted = g ? 1 : 0; });
    VERIFY(pump_until(300, [&] { return granted != -1; }));
    COMPARE(granted, 1);
    VERIFY(dil::bt::has_access());
}
```

and a link riding out Bluetooth switched off and on again:

```cpp
    dil::bt::fake::set_power(dil::bt::Power::Off);
    VERIFY(pump_until(500, [&] { return !lost.empty(); }));
    COMPARE(lost, std::string("bluetooth is off"));

    dil::bt::fake::set_power(dil::bt::Power::On);
    VERIFY(pump_until(2000, [&] { return link->connected(); }));
```

Only one `on_power_changed` listener exists, and the one a case set still
holds references to that case's locals: clear it (`on_power_changed({})`)
before `reset_radio()` in `cleanup()`, or the "back on" announcement runs a
dead lambda.

### Driving time

Every callback goes through `dil::after()` / `dil::post()`, so a case runs
the frame thread's queue itself:

```cpp
bool pump_until(int timeout_ms, const std::function<bool()>& pred)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < until)
    {
        dil::run_posted();
        dil::run_due_timers();
        if (pred())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}
```

### Cases

The whole story of steps 2–9, as tests:

```cpp
DIL_TEST_F(Drain, scan_pick_connect_remember)
{
    dil::bt::fake::Peripheral strap("C0:FF:EE:00:00:01", "Acme HR 1");
    wire_strap(strap);
    MemoryStore store;
    Seen        seen;
    PulseLink   link(store, watch(seen));
    link.start();

    link.scan();
    VERIFY(link.scanning());
    VERIFY(pump_until(1000, [&] { return link.found().size() == 1; }));

    link.connect(link.found()[0].address);
    VERIFY(!link.scanning());   // connecting stops the scan
    VERIFY(pump_until(2000, [&] { return link.phase() == Phase::Connected; }));
    VERIFY(strap.is_subscribed(kHeartRateService, kMeasurement));
    COMPARE(store.saved.address, std::string("C0:FF:EE:00:00:01"));

    strap.notify(kHeartRateService, kMeasurement, encode_heart_rate(71, true));
    VERIFY(pump_until(1000, [&] { return seen.bpm == 71; }));
}

DIL_TEST_F(Drain, reconnects_after_a_loss)
{
    ...
    strap.disconnect_now("out of range");
    VERIFY(pump_until(500, [&] { return link.phase() == Phase::Waiting; }));
    COMPARE(link.last_error(), std::string("lost: out of range"));
    VERIFY(pump_until(3000, [&] { return link.phase() == Phase::Connected; }));
    VERIFY(strap.is_subscribed(kHeartRateService, kMeasurement));   // subscribed again: a new link starts clean
}

DIL_TEST_F(Drain, reset_energy_writes_the_control_point)
{
    ...
    strap.clear_write_log();
    link.reset_energy();
    VERIFY(pump_until(1000, [&] { return !strap.write_log().empty(); }));
    const auto log = strap.write_log();
    COMPARE(log[0].characteristic, dil::bt::uuid(kControlPoint));
    COMPARE(log[0].value, std::string("\x01", 1));
    VERIFY(log[0].with_response);
}
```

and, in the file: nothing saved is idle; a strap that only the address can
reach; one that appears after a few failures; a device that is not a strap;
a picked strap that fails (no retry); the person disconnecting (stays
disconnected); binding (hides, refuses, unbinding allows); forgetting; the
back-off steps; refused permission; and seven `dil::bt::Link` cases — the
prefix scan, the remembered address's scan fallback (and
`remembered_attempts = 0`), the immediate reconnect, the service filter,
Bluetooth switched off and on, and the selector. 24 cases, about ten seconds.
`dil/bt/test/fake/` has 15 more on `Link` and the fake's radio alone.

Two habits:

- **A fixture that drains and resets.** A `Peripheral` that goes out of
  scope at a case's end posts an `on_closed`; run it in `cleanup()` so it
  does not land in the next case, and put the radio back for it:

  ```cpp
  struct Drain : dil::test::Fixture
  {
      void cleanup() override
      {
          dil::bt::fake::reset_radio();
          pump_for(50);
      }
  };
  ```

- **Declare the peripheral before the link**, so the link (and its
  callbacks) die first.

What the fake does **not** model, so test these on hardware: manufacturer
data and service data in adverts; Android's location switch
(`scan_needs_location_on()` is always false); failures in the middle of an
operation and `"timed out"`; the MTU dance beyond a number; Classic
(`Discovery` and `Rfcomm` say `"unsupported"`); and a scan sees only
peripherals that existed when it started.

## 16. The desktop preview

On its own, the preview links `dil_bt_none.cpp`: `power()` says `Unsupported`
and every scan and connect fails on the next frame with `"unsupported"`. A
screen that uses Bluetooth still **runs** there — Pulse would show "Bluetooth
is unsupported." — and you lay it out, theme it and hot-reload it as any
other.

Pulse goes one better: its preview has a strap. The preview compiles the
app's C++ through a *harness* beside the `.dil` — `pulse.preview.cpp`, picked
up by name — since it does not build the app's `SOURCES`. The harness also
compiles `dil::bt::fake` in, and makes one fake strap that beats once a
second:

```cpp
// pulse.preview.cpp
#include "src/hr_protocol.cpp"
#include "src/pulse_link.cpp"
#include "src/device_store.cpp"
#include "src/serial_link.cpp"
#include "src/pulse_bridge.cpp"

#include "dil/bt/dil_bt_fake.cpp"

namespace {

struct PreviewStrap
{
    dil::bt::fake::Peripheral peer{ "C0:FF:EE:00:00:01", "Fake HR (preview)" };
    dil::TimerHandle          tick;
    int                       t = 0;

    PreviewStrap()
    {
        using namespace dil::bt;
        using namespace pulse;
        peer.add_characteristic(kHeartRateService, kMeasurement, kNotify);
        peer.add_characteristic(kHeartRateService, kBodyLocation, kRead, std::string("\x01", 1));
        peer.add_characteristic(kHeartRateService, kControlPoint, kWrite);
        peer.add_characteristic(kBatteryService, kBatteryLevel, kRead | kNotify, std::string("\x4e", 1));
        peer.add_characteristic(kDeviceInfoService, kManufacturerName, kRead, "Acme");
        peer.add_characteristic(kGapService, kGapDeviceName, kRead, peer.name);
        peer.rssi = -58;
        // A gentle 62..78 bpm wave; a notify reaches only a subscribed central.
        tick = dil::every(1000, [this] {
            ++t;
            const int bpm = 70 + ((t % 16) < 8 ? (t % 8) : 8 - (t % 8)) - 4;
            peer.notify(kHeartRateService, kMeasurement, encode_heart_rate(bpm, true, { 60000 / bpm }));
        });
    }
};

PreviewStrap g_strap;

} // namespace
```

`dil_bt_fake.cpp` defines the same functions as the runtime DLL's stub
(`Scan::start`, `Gatt::connect`, `power()`, ...); the definitions in the
harness win for the code compiled with it — which is all of Pulse's C++ —
so the app runs its real code against the fake strap: scan on the Straps
page, tap the strap, and the Heart page fills in. Every screenshot in this
guide was taken that way, by `tools/docs-guides/bluetooth/shots.ps1`:

```powershell
.\tools\preview.ps1 -Project samples\btguide Pulse --settings shots\d.settings `
    --set tab=1 --tap '155,519' --wait 1500 --tap '367,669' --wait 2000 --tap '199,349' `
    --shot-delay 9 --shot heart-connected.bmp
```

- `Pulse` names the component to show: the preview shows the *first*
  component of the file by default, and in `pulse.dil` the root comes last,
  because a component can only hold components declared before it.
- `--settings <file>` keeps `dil::settings` (and so the remembered strap)
  in a file of its own; start the next run with the same file and Pulse
  connects at once, as on the phone after a restart.
- `--tap x,y` is in device pixels; `--shot-delay` (seconds) rather than
  `--frames`, because the taps and the fake's timers run on the clock.

The fake in the preview starts on and allowed. To lay out the "Bluetooth is
off" and "Allow" screens there, have the harness call
`dil::bt::fake::set_power(dil::bt::Power::Off)` or
`dil::bt::fake::set_access(false)` (for instance from a `dil::after()` a few
seconds in, so you see the change arrive). For the real thing, build the
Windows target (`.\build.ps1 samples\btguide -Platform windows`), which links
the real WinRT backend — switch Bluetooth off in Windows Settings and watch
the Heart page follow — or use the phone.

## 17. Platform notes

### Android

- Backend: `DilBluetooth.java` over JNI, loaded from memory (the app keeps
  `android:hasCode="false"`). Needs `BLUETOOTH` in `dil_app()`.
- Permissions as in [§2](#2-the-project-one-word-in-cmake-and-the-manifests);
  before 12, location on as well (`scan_needs_location_on()`).
- An unfiltered scan is refused while the screen is off; five scans in 30 s
  is the limit.
- One GATT operation at a time, extras silently dropped — `dil::bt` queues.
  Status 133 is retried (`retries`).
- `auto_connect` works here only.
- Pairing is triggered by touching an encrypted characteristic, or by a
  `secure` RFCOMM connect.
- RFCOMM (SPP) and Classic discovery: Android only.
- In the background (no window) nothing of the app runs; callbacks are held
  until it returns.
- Verified on a phone (Android 14, with `samples/btprobe`): permissions both
  ways, power-on prompt, scan, GATT connect, MTU, read, notify, RSSI, paired
  list, discovery, the RFCOMM failure path. Not yet verified on hardware: a
  successful RFCOMM link, a GATT write, the Android < 12 location path.
  Pulse itself builds for Android and Windows and runs in the preview and
  the tests against the fake; it has not been run against a real strap yet.

### Windows

- `.\build.ps1 -Platform windows` → `dil_bt_win32.cpp`, raw WinRT
  (`BluetoothLEAdvertisementWatcher`, `BluetoothLEDevice`). Each connection
  has a worker thread; callbacks still come on the frame thread.
- No permissions (`has_access()` is true, `access_permissions()` empty).
- `request_power_on()` uses the Radio API; `on_power_changed` polls every two
  seconds (a plain process has no radio event).
- `paired()` lists paired **LE** devices; Classic discovery and RFCOMM are
  `"unsupported"`.
- The MTU is Windows' to negotiate: `request_mtu()` answers what it is.
- `read_rssi()` fails: *the signal strength of a connection is not available
  on Windows*. Use the scan's RSSI.
- Addresses are MACs, upper case.

### Linux

- `dil_bt_bluez.cpp`: BlueZ over DIL's own D-Bus client, on a worker thread.
  `bluetoothd` must be running; the system bus policy decides who may use it.
  `DIL_BT_BUS_ADDRESS` points it at another bus (tests).
- A scan is BlueZ discovery with an LE filter, shared between scans.
- `Gatt::connect` to a device BlueZ has never seen needs
  `Adapter1.ConnectDevice`, which BlueZ offers only when run with
  `--experimental`; otherwise *unknown device ... (scan for it first)* —
  Pulse's retry scans on that text.
- `paired()` works; Discovery and RFCOMM are stubs.
- Not yet compiled on a Linux host in this repo's notes ("bluez compiles
  owed"); `dil/bt/test/bluez_test.cpp` tests the backend against a fake bus.

### macOS and iOS

- `dil_bt_apple.mm`: CoreBluetooth on a private dispatch queue.
- The usage string in the manifest is mandatory ([§2](#2-the-project-one-word-in-cmake-and-the-manifests)).
- `has_access()` is CoreBluetooth's authorization; `request_access()` shows
  the system prompt (by creating the central). `power()` reads `Off` until
  that is answered. `request_power_on()` is always false.
- **Addresses are per-host identifiers**, not MACs ([§11](#11-step-8--remembering-the-device)).
- The MTU is negotiated by the system; `mtu()` answers it.
- A `NoResponse` write longer than the system allows fails instead of being
  cut short; one sent while the system's buffer is full waits for it.
- Service data in adverts is dropped (no field in `Advert`).
- Classic is a stub.
- Not yet built on a Mac in this repo (Apple compiles are owed);
  `dil/bt/test/apple/` tests the logic against a fake central under ASan/TSan.

### The preview and tests

The preview: `"unsupported"`, always ([§16](#16-the-desktop-preview)). Tests:
the fake ([§15](#15-testing-without-a-radio-dilbtfake)).

## 18. Checklist and gotchas

Before shipping a Bluetooth feature:

- [ ] `BLUETOOTH` in `dil_app()`; the manifest's permission block; the Apple
      usage string.
- [ ] Access asked before anything else; the "Allow" and "Turn on" paths both
      reachable from the screen; `onActivated` re-checks.
- [ ] Scans filtered by service wherever possible, long rather than many.
- [ ] Every callback guarded by an attempt counter.
- [ ] `on_ready` verifies the device (service present; identity if bound).
- [ ] A failed subscribe drops the link.
- [ ] Person-started failures reported; remembered-device failures retried
      with a back-off; the person's "disconnect" sticks.
- [ ] The remembered device saved on success, not on tap; name healed from
      GAP; addresses compared case-insensitively; Apple identifiers never
      shared between hosts.
- [ ] Byte parsing in pure functions, with length checks, under tests.
- [ ] The link tested against `dil::bt::fake`.

Gotchas, collected:

- `chr == "2a37"` never matches; compare with `dil::bt::uuid("2a37")`.
- `std::string("\x01\x00\x02")` is one byte long; give the length.
- `on_power_changed` has one listener.
- `close()` / `stop()` run no callback — report the state yourself.
- A `Done` you issued may arrive after you moved on — guard it.
- Six scans in thirty seconds and the sixth finds nothing, silently.
- The first advert of a device may have no name.
- 20 bytes per write/notification until you raise the MTU.
- `on_data` is a chunk, not a message.
- Nothing runs while the Android app has no window.

## 19. API at a glance

```cpp
#include "dil/bt/dil_bt.h"          // namespace dil::bt

// adapter & permissions
Power power();  const char* power_name(Power);  void on_power_changed(fn(Power));
bool request_power_on();
std::vector<std::string> access_permissions();  bool has_access();  void request_access(fn(bool));
bool scan_needs_location_on();
std::string uuid(const std::string&);           // "180d" -> full lower-case form
std::vector<Device> paired();                   // Device{address, name, kind, rssi}

// BLE scan
ScanOptions{ services, mode, duration_ms, every_advert };
auto scan = Scan::start(opts, fn(const Advert&), fn(const std::string& why));
scan->running();  scan->stop();
// Advert{address, name, rssi, connectable, services, manufacturer_id, manufacturer_data}

// GATT
GattOptions{ auto_connect, connect_timeout_ms, mtu, op_timeout_ms, retries };
GattEvents{ on_ready, on_notify(svc, chr, value), on_closed(why) };
auto g = Gatt::connect(address, opts, events);
g->state();  g->address();  g->services();  g->mtu();  g->find(svc, chr);
g->read(svc, chr, done);  g->write(svc, chr, bytes, WriteType, done);
g->subscribe(svc, chr, on, done);  g->request_mtu(n, done);  g->read_rssi(done);  g->close();
// Result{ok, value, number, error};  Characteristic{uuid, properties, has(kNotify)}

// Classic
auto d = Discovery::start(fn(const Device&), fn(const std::string& why));
RfcommOptions{ uuid = kSerialPortUuid, secure = true, connect_timeout_ms };
StreamEvents{ on_connected, on_data(bytes), on_closed(why) };
auto r = Rfcomm::connect(address, opts, events);  r->send(bytes);  r->state();  r->close();

#include "dil/bt/dil_bt_link.h"     // §13
LinkConfig{ name_prefix, scan_duration_ms, retry_delay_ms, remembered_attempts, services,
            selector_uses_services, gatt };
LinkEvents{ on_ready(gatt) -> bool, on_disconnected(why), on_connect_failed(address, why), on_notify,
            on_scanning_changed, on_discovered_changed };
auto link = Link::create(cfg, ev);  link->start();  link->stop();
link->set_remembered(a);  link->set_name_prefix(p);  link->set_services(v);  link->set_scan_duration_ms(ms);
link->open_selector();  link->close_selector();  link->connect_now(a);  link->discovered();
link->connected();  link->scanning();  link->device_name();  link->device_address();  link->gatt();

#include "dil/bt/dil_bt_fake.h"     // §15
fake::Peripheral p(address, name);  // add_characteristic, notify, set_value, disconnect_now,
                                    // advertising, connectable, fail_next_connect, advertised_services ...
fake::set_power(Power);  fake::set_power_on_answer(bool);  fake::set_access(bool);
fake::set_access_answer(bool);  fake::reset_radio();
```

## 20. Where the documentation and the code disagree, and gaps

Found while writing this guide. The first six were fixed on 2026-10-19; the
guide above describes the fixed code.

1. ~~**`Link` and a failing remembered address.**~~ *Fixed.* The header said
   a remembered address falls back to a name-prefix scan when it fails; the
   code retried it forever. Now after `remembered_attempts` failures (3) one
   round scans ([§13](#13-the-shortcut-dilbtlink)); `0` keeps the old
   address-only loop. Pinned by `link_remembered_address_falls_back_to_a_scan`.
2. ~~**`Link` reconnecting "immediately".**~~ *Fixed.* A lost connection now
   reconnects on the next frame; only a failure of that attempt waits
   `retry_delay_ms`. Pinned by `link_reconnects_at_once_after_a_loss`.
3. ~~**"Android only".**~~ *Fixed in the docs.* `dil/README.md` now lists the BLE backends
   for Windows (WinRT), Linux (BlueZ) and macOS/iOS (CoreBluetooth); only
   the *preview* is a stub.
4. ~~**`Link` has no service filter.**~~ *Fixed.* `LinkConfig::services`
   (and `set_services()`) filter every scan the loop makes;
   `selector_uses_services` extends it to the selector.
5. ~~**The fake's scan filter, power and permission.**~~ *Fixed.* The fake
   honours `ScanOptions::services` (against `advertised_services`, or every
   declared service), fills `Advert::services`, and `fake::set_power()` /
   `set_access()` script the adapter switching off and a refused permission
   ([§15](#15-testing-without-a-radio-dilbtfake)).
6. ~~**`Link` says nothing about a failed attempt.**~~ *Fixed.*
   `LinkEvents::on_connect_failed(address, why)`.
7. **No pairing call.** There is no `pair()` / `bond()`; bonding happens
   implicitly (an encrypted characteristic, a `secure` RFCOMM connect) or in
   the system's settings.
8. **No background Bluetooth.** Callbacks run on the frame thread, which
   does not run while an Android app has no window; nothing in `dil::bt`
   keeps a link serviced in the background.
