#!/usr/bin/env python3
"""Keeps the layout page moving for a while -- Across and Add, one after the
other every 0.7 s -- so frame pacing can be sampled during its transitions.

    python tests/runtime-anim-states/device_keep_moving.py [seconds]
"""
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402

BUTTONS = [(472, 1384), (100, 1384)]   # Across, Add (<serial>)


def main():
    seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 10.0
    device.require_front()
    end = time.time() + seconds
    i = 0
    while time.time() < end:
        x, y = BUTTONS[i % 2]
        device.adb("shell", "input", "swipe", x, y, x, y, 60)
        i += 1
        time.sleep(0.35)
    print(f"{i} presses")
    return 0


if __name__ == "__main__":
    sys.exit(main())
