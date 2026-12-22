# 14. Bluetooth: dil::bt

**Module:** `dil/bt` — Bluetooth Low Energy (scan, connect, read, write,
notifications) and classic serial links. **Switch it on:** `BLUETOOTH` in
`dil_app()`.

Heart-rate straps, thermometers, toys, scales: most small gadgets speak
**Bluetooth Low Energy** (BLE). A gadget advertises itself; your app **scans**
to find it, **connects**, and then reads and writes small values called
**characteristics**, grouped into **services**. Each has a UUID; the standard
ones have short numbers, like `180d` for "heart rate".

## Before you start

```cmake
dil_app(... BLUETOOTH)
```

The permissions go in `AndroidManifest.xml`, and differ by Android version;
copy them from `samples/btprobe/AndroidManifest.xml`. On Windows, Linux and
macOS, BLE works without any of that. The desktop preview has no Bluetooth: it
answers "unsupported", so a screen still runs there.

## Step 1 — Ask, then scan

```cpp checked
#include "dil/bt/dil_bt.h"

std::shared_ptr<dil::bt::Scan> g_scan;   // keeping it keeps the scan running

void start_scanning()
{
    dil::bt::request_access([](bool granted) {
        if (!granted)
        {
            screen.set_outcome("Bluetooth permission refused");
            return;
        }
        dil::bt::ScanOptions so;
        so.services = { "180d" };                 // only heart-rate devices
        g_scan = dil::bt::Scan::start(so,
            [](const dil::bt::Advert& a) {        // once per device heard
                printf("%s %s %d dBm\n", a.address.c_str(), a.name.c_str(), a.rssi);
            },
            [](const std::string& why) {          // the scan ended
                screen.set_outcome(why.empty() ? "scan done" : why);
            });
    });
}
```

**Keep what `start` returns.** The scan (and later the connection) lives
exactly as long as you hold that pointer. Setting `g_scan = nullptr` stops it.

## Step 2 — Connect and listen

```cpp checked
#include "dil/bt/dil_bt.h"

std::shared_ptr<dil::bt::Gatt> g_strap;

void connect_to(const std::string& address)
{
    dil::bt::GattEvents ev;
    ev.on_ready = [] {                             // connected, services known
        g_strap->subscribe("180d", "2a37", true, [](const dil::bt::Result& r) {
            if (!r.ok)
                screen.set_outcome("subscribe failed: " + r.error);
        });
    };
    ev.on_notify = [](const std::string& service, const std::string& chr, const std::string& value) {
        (void)service; (void)chr;
        if (value.size() >= 2)
            screen.set_count((uint8_t)value[1]);   // heart rate, beats per minute
    };
    ev.on_closed = [](const std::string& why) {
        screen.set_outcome(why.empty() ? "disconnected" : why);
    };
    g_strap = dil::bt::Gatt::connect(address, dil::bt::GattOptions(), ev);
}
```

- `subscribe(service, characteristic, true, done)` asks the gadget to send
  every new value; each arrives in `on_notify`.
- `read(service, characteristic, done)` asks once; `write(...)` sends bytes.
- Values are raw bytes in a `std::string`. What they mean is the gadget's
  specification (for heart rate: byte 1 is the beats per minute).

## Rules that save hours

- **Every callback runs on the frame thread**, never inside the call that
  started it, so you may change the screen from any of them.
- **Each operation answers exactly once**: with the value, `timed out`, or
  `disconnected`. You never wait forever.
- Operations **queue** by themselves. Android can only do one at a time and
  silently drops the rest; DIL lines them up for you.
- Bluetooth has to be **on**: `dil::bt::request_power_on()` shows the system's
  "turn on Bluetooth?" prompt.

## Serial gadgets (Android)

Older modules like the HC-05 speak "classic" Bluetooth serial:
`dil::bt::Rfcomm::connect(address, {}, events)`, then `link->send("AT\r\n")`,
and what comes back arrives in `on_data`. Android only.

## Testing without a gadget

`dil/bt/dil_bt_fake.h` is a pretend Bluetooth stack for tests: you describe a
device and its characteristics, and your code scans and connects to it as if
it were real.

## Going further

- [Bluetooth guide](../BLUETOOTH.md) — the complete walkthrough: remembering a
  device, binding it to a screen, serial, the fake backend
- `samples/btprobe` — scan, connect, read, write and subscribe from a screen
- [Bluetooth reference](../../dil/README.md#bluetooth)

## Next

[15. Audio](15-audio.md)
