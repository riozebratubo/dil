#!/usr/bin/env bash
# The size table: each app's APK beside its Windows exe, its Linux binary and
# AppImage per architecture, and its Mac executable (universal) and zipped .app, from what is in out/. A column this
# machine has no build for keeps the value docs/SIZES.md already has (each platform's sizes come from its own box).
#   tools/linux/size-table.sh > docs/SIZES.md.new && mv docs/SIZES.md.new docs/SIZES.md
set -uo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
exec python3 - "$root" <<'PY'
import glob, os, re, sys
root = sys.argv[1]
out = os.path.join(root, "out")
cols = ["APK", "Windows exe", "Linux x86_64 binary", "x86_64 AppImage", "Linux aarch64 binary", "aarch64 AppImage",
        "macOS executable (universal)", "macOS .app zip",
        "iOS simulator executable (x86_64 + arm64)", "iOS device executable (arm64)", "iOS device .app zip (arm64)"]
old = {}
doc = os.path.join(root, "docs", "SIZES.md")
if os.path.exists(doc):
    head = None
    for line in open(doc, encoding="utf-8"):
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if line.startswith("| app |"):
            head = cells
        elif head and line.startswith("|") and not line.startswith("|---"):
            old[cells[0]] = dict(zip(head[1:], cells[1:]))
def kb(p):
    return "%.0f KB" % (os.path.getsize(p) / 1024.0) if p and os.path.isfile(p) else None
def first(pattern):
    hits = sorted(glob.glob(pattern))
    return hits[0] if hits else None
def linux_bin(app, arch):
    for f in sorted(glob.glob(os.path.join(out, "%s-linux-%s" % (app, arch), "org.*"))):
        if os.path.isfile(f) and not f.endswith((".desktop", ".png")):
            return f
def mac_exe(app):
    b = first(os.path.join(out, app + "-macos", "*.app"))
    if not b:
        return None
    return first(os.path.join(b, "Contents", "MacOS", "*"))
def ios_exe(app, tag):
    b = first(os.path.join(out, "%s-ios-%s" % (app, tag), "*.app"))
    if not b:
        return None
    with open(os.path.join(b, "Info.plist"), "rb") as f:
        m = re.search(rb"<key>CFBundleExecutable</key>\s*<string>([^<]*)</string>", f.read())
    return os.path.join(b, m.group(1).decode()) if m else None
def ios_zip(app):
    # What the App Store would thin to: the one device slice, zipped as an .ipa is (Payload/<App>.app).
    import subprocess, tempfile
    b = first(os.path.join(out, "%s-ios-device" % app, "*.app"))
    if not b:
        return None
    z = os.path.join(tempfile.mkdtemp(), "x.zip")
    subprocess.run(["ditto", "-c", "-k", "--keepParent", b, z], check=True)
    return z
apps = set(old)
for d in glob.glob(os.path.join(out, "*")):
    m = re.match(r"(.+?)(-linux-(x86_64|aarch64)|-macos|-win64|-ios-sim|-ios-device)$", os.path.basename(d))
    if m and os.path.isdir(d):
        apps.add(m.group(1))
rows = []
for app in sorted(apps):
    o = old.get(app, {})
    linux_name = None
    h = os.path.join(root, "build", "linux-x86_64-" + app, "gen", "dil_linux_app.h")
    if os.path.exists(h):
        m = re.search(r'DIL_LINUX_APP_NAME "(.*)"', open(h).read())
        linux_name = re.sub(r"-+", "-", re.sub(r"[^A-Za-z0-9._-]", "-", m.group(1))).strip("-") if m else None
    now = {
        "APK": kb(os.path.join(out, app + ".apk")),
        "Windows exe": kb(first(os.path.join(out, app + "-win64", "*.exe"))),
        "Linux x86_64 binary": kb(linux_bin(app, "x86_64")),
        "x86_64 AppImage": kb(os.path.join(out, "%s-x86_64.AppImage" % (linux_name or app))),
        "Linux aarch64 binary": kb(linux_bin(app, "aarch64")),
        "aarch64 AppImage": kb(os.path.join(out, "%s-aarch64.AppImage" % (linux_name or app))),
        "macOS executable (universal)": kb(mac_exe(app)),
        "macOS .app zip": kb(os.path.join(out, app + "-macos.zip")),
        "iOS simulator executable (x86_64 + arm64)": kb(ios_exe(app, "sim")),
        "iOS device executable (arm64)": kb(ios_exe(app, "device")),
        "iOS device .app zip (arm64)": kb(ios_zip(app)),
    }
    rows.append([app] + [now[c] or o.get(c, "-") or "-" for c in cols])
print("# Sizes: APK, Windows exe, Linux binary and AppImage, Mac executable and .app, iOS executable and .app\n")
print("Stripped binaries: `-Oz`, full LTO. The Linux ones are built by `tools/linux/build-all-linux.sh --arch both` (static")
print("libstdc++; the AppImage holds the binary, `dil.assets`, the .desktop file and the icons under the ~900 KB runtime); the")
print("Mac ones by `tools/macos/build-all-macos.sh` (arm64 + x86_64 in one file; the zip is the signed `.app` as `ditto` packs")
print("it, with `dil.assets`, the icon and, for an app that shows PDFs, `libpdfium.dylib`). Each platform's columns are filled on its own")
print("machine; `tools/linux/size-table.sh` keeps the others' values. The iOS ones are `tools/ios/build-all-ios.sh` (the")
print("simulator's fat build, and `--sdk device`'s single arm64 slice, which is what the App Store would thin an app to; the zip")
print("is that unsigned device `.app` as `ditto` packs it, `dil.assets`, the icons and the privacy manifest in it).\n")
print("| app | " + " | ".join(cols) + " |")
print("|" + "---|" * (len(cols) + 1))
for r in rows:
    print("| " + " | ".join(r) + " |")
PY
