# v13 stage 1: point the live tool scripts at the demo's new build directory.
#
# Until v13 the demo was the repository root and built in build\<abi>\. It is an
# app project now (samples\demo), so every app builds in build\<abi>-<app>\ and
# the demo's is build\<abi>-demo\. The scripts below reach into that directory
# for dilc or for dil-preview.exe.
#
# Kept rather than deleted: it records exactly which paths moved, and re-running
# it is harmless.
#
#     python tests\net-core\retarget_tools.py

import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

FILES = [
    "tools/size-report.ps1",
    "tests/runtime-platform/cases.ps1",
    "tests/runtime-platform/controls-test.ps1",
    "tests/runtime-platform/doc-examples.ps1",
    "tests/runtime-platform/paint-cache-test.ps1",
    "tests/runtime-platform/sample-stacks.ps1",
    "tests/runtime-platform/sample-test.ps1",
    "tests/runtime-platform/screen-test.ps1",
    "tests/runtime-platform/memory-audit.ps1",
    "tests/runtime-platform/device-stage3.ps1",
]

SUBS = [
    ("build\\arm64-v8a\\", "build\\arm64-v8a-demo\\"),
    ("build/arm64-v8a/", "build/arm64-v8a-demo/"),
    ("out\\dilmin.apk", "out\\demo.apk"),
    ("out/dilmin.apk", "out/demo.apk"),
]


def main():
    changed = 0
    for rel in FILES:
        path = os.path.join(ROOT, rel)
        if not os.path.exists(path):
            print("missing, skipped:", rel)
            continue
        text = open(path, encoding="utf-8").read()
        out = text
        for old, new in SUBS:
            # Do not double-apply: "-demo-demo" would be the giveaway.
            out = out.replace(old, new)
        out = out.replace("-demo-demo", "-demo")
        if out != text:
            open(path, "w", encoding="utf-8", newline="\r\n").write(out)
            changed += 1
            print("updated:", rel)
    print(changed, "file(s) changed")


if __name__ == "__main__":
    main()
