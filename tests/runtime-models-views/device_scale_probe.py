#!/usr/bin/env python3
"""v9 stage 6 probe: where the scale page misses frames. Measures SurfaceFlinger
pacing over the same eight flings with stress off, over the same time with
stress on and the list still, and over eight flings with stress on.

    python tests/runtime-models-views/device_scale_probe.py [open]

`open` starts the app and opens the page first; otherwise the page is assumed
to be showing with stress off.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402
import device_v9 as dv  # noqa: E402
import device_notes as dn  # noqa: E402
import device_scale as ds  # noqa: E402


def flings(n, still=False):
    for i in range(n):
        device.require_front()
        a, b = (1950, 1050) if i % 2 == 0 else (1050, 1950)
        if not still:
            device.adb("shell", "input", "swipe", ds.LIST_X, a, ds.LIST_X, b, 70)
        time.sleep(0.8 if not still else 1.0)


def measure(name, n, still=False):
    layer = dn.latency_layer()
    device.adb("shell", "dumpsys", "SurfaceFlinger", "--latency-clear", "'%s'" % layer)
    t0 = time.time()
    flings(n, still)
    p = dn.pacing(layer, time.time() - t0)
    print("%-28s %s" % (name, p))
    return p


def main(argv):
    if argv and argv[0] == "open":
        dv.PAGES["scale"] = ds.SCALE_BUTTON
        if not dv.open_page("scale"):
            return 1
        time.sleep(1.0)
    measure("flings, stress off", 8)
    ds.tap(*ds.STRESS)
    time.sleep(1.0)
    measure("still, stress on", 8, still=True)
    measure("flings, stress on", 8)
    ds.tap(*ds.STRESS)
    time.sleep(1.0)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
