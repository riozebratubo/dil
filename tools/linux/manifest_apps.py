#!/usr/bin/env python3
"""The app manifests, as the build-all scripts see them (tools/windows/dil-manifest.ps1 for PowerShell).

An app's central Manifest.json (beside its CMakeLists.txt) holds what every platform says the same way --
version, name, id, description, icon, sizes -- and "platforms", the list of platforms it builds for. Each
platform's own manifest (WindowsManifest.json, LinuxManifest.json, MacManifest.json, IosManifest.json) is
read over it: a key it has replaces the central one. dil/cmake/dil_manifest.cmake does the same merge for
dil_app().

    manifest_apps.py list <root> <platform> [group...]      # "path[:variant]" per build, relative to <root>
    manifest_apps.py merged <project> <platform> [variant]  # the merged manifest, as JSON

`list` walks <root>/<group> (default samples; any depth, build trees left out) for
projects whose Manifest.json lists <platform> (or has no "platforms"), one line per build: the plain one,
then one per <Stem>.<variant>.json (AndroidManifest.<variant>.xml on Android).
"""
import json
import os
import re
import sys

STEMS = {"android": "AndroidManifest", "windows": "WindowsManifest", "linux": "LinuxManifest",
         "macos": "MacManifest", "ios": "IosManifest"}
SKIP = {"build", "out", "node_modules", ".git"}


def read(path):
    # utf-8-sig: a byte order mark (Windows PowerShell 5.1 writes one) is not an error.
    with open(path, encoding="utf-8-sig") as f:
        return json.load(f)


def merged(project, platform, variant=""):
    """Manifest.json with the platform file's keys over it; None when there is neither."""
    result, found = {}, False
    central = os.path.join(project, "Manifest.json")
    if os.path.exists(central):
        result, found = read(central), True
    if platform != "android":
        stem = STEMS[platform]
        own = os.path.join(project, stem + ".json")
        if variant and os.path.exists(os.path.join(project, "%s.%s.json" % (stem, variant))):
            own = os.path.join(project, "%s.%s.json" % (stem, variant))
        if os.path.exists(own):
            result.update(read(own))
            found = True
    return result if found else None


def variants(project, platform):
    stem, ext = STEMS[platform], ("xml" if platform == "android" else "json")
    found = [""]
    for leaf in sorted(os.listdir(project)):
        m = re.match(r"^%s\.(.+)\.%s$" % (re.escape(stem), ext), leaf)
        if m:
            found.append(m.group(1))
    return found


def apps(root, platform, groups):
    out = []
    for g in groups:
        base = os.path.join(root, g)
        hits = []
        for d, subdirs, files in os.walk(base):
            subdirs[:] = sorted(s for s in subdirs if s not in SKIP)
            if "Manifest.json" in files and "CMakeLists.txt" in files:
                hits.append(d)
        for d in sorted(hits):
            platforms = read(os.path.join(d, "Manifest.json")).get("platforms")
            if platforms is not None and platform not in platforms:
                continue
            rel = os.path.relpath(d, root).replace(os.sep, "/")
            for v in variants(d, platform):
                out.append(rel + (":" + v if v else ""))
    return out


def main(argv):
    # UTF-8 whatever the console's code page (a name or a copyright may be any text).
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    if len(argv) >= 4 and argv[1] == "list":
        groups = argv[4:] or ["samples"]
        for line in apps(argv[2], argv[3], groups):
            print(line)
        return 0
    if len(argv) >= 4 and argv[1] == "merged":
        m = merged(argv[2], argv[3], argv[4] if len(argv) > 4 else "")
        if m is None:
            print("no Manifest.json or %s.json in %s" % (STEMS[argv[3]], argv[2]), file=sys.stderr)
            return 1
        print(json.dumps(m, indent=2, ensure_ascii=False))
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
