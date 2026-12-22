#!/usr/bin/env python3
"""v9 stage 6 investigation: a flat simpleperf profile of the app while the
"v9 scale" page flings with stress on, reported against the unstripped
libmain.so. Needs the app built profileable (s6_profileable.py on).

    python tests/runtime-models-views/device_scale_profile.py [seconds] [--no-stress] [--still] [--graph]

--graph records call graphs through frame pointers: build with
s6_frame_pointers.py on first.

Writes build/v9s6-perf/perf.data and prints the hottest symbols.
"""
import os
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402
import device_v9 as dv  # noqa: E402
import device_scale as ds  # noqa: E402

NDK = os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk", "ndk", "27.0.12077973")
SP = os.path.join(NDK, "simpleperf")
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "build", "v9s6-perf")


def main(argv):
    secs = int(argv[0]) if argv and argv[0].isdigit() else 12
    graph = "--graph" in argv
    stress = "--no-stress" not in argv
    still = "--still" in argv
    os.makedirs(OUT, exist_ok=True)
    device.adb("push", os.path.join(SP, "bin", "android", "arm64", "simpleperf"), "/data/local/tmp/simpleperf")
    device.adb("shell", "chmod", "755", "/data/local/tmp/simpleperf")

    dv.PAGES["scale"] = ds.SCALE_BUTTON
    if not dv.open_page("scale"):
        return 1
    time.sleep(1.0)
    if stress:
        ds.tap(*ds.STRESS)
        time.sleep(1.0)

    def record():
        r = device.adb("shell", "/data/local/tmp/simpleperf", "record", "--app", device.APP,
                       "--duration", str(secs), "-e", "cpu-clock", "-f", "2000",
                       *(["--call-graph", "fp"] if graph else []),
                       "-o", "/data/local/tmp/perf.data")
        print(r.stdout.decode("utf-8", "replace")[-400:], r.stderr.decode("utf-8", "replace")[-400:])

    t = threading.Thread(target=record)
    t.start()
    time.sleep(1.0)
    end = time.time() + secs - 1.5
    i = 0
    while time.time() < end:
        if still:
            time.sleep(0.5)
            continue
        a, b = (1950, 1050) if i % 2 == 0 else (1050, 1950)
        device.adb("shell", "input", "swipe", ds.LIST_X, a, ds.LIST_X, b, 70)
        time.sleep(0.8)
        i += 1
    t.join()
    if stress:
        ds.tap(*ds.STRESS)

    data = os.path.join(OUT, "perf.data")
    device.adb("pull", "/data/local/tmp/perf.data", data)
    subprocess.run([sys.executable, os.path.join(SP, "binary_cache_builder.py"), "-i", data,
                    "-lib", os.path.join(ROOT, "build", "arm64-v8a")], cwd=OUT, capture_output=True)
    args = [os.path.join(SP, "bin", "windows", "x86_64", "simpleperf.exe"), "report",
            "-i", data, "--symfs", os.path.join(OUT, "binary_cache"),
            "--sort", "dso,symbol", "--percent-limit", "0.6"]
    if graph:
        args += ["-g", "caller", "--children"]
    rep = subprocess.run(args, capture_output=True, cwd=OUT)
    text = rep.stdout.decode("utf-8", "replace")
    with open(os.path.join(OUT, "report.txt"), "w", encoding="utf-8") as f:
        f.write(text)
    print(text[:6000])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
