"""Writes a WindowsManifest.json beside every AndroidManifest.xml that has none:
Name from the Android label, id from the directory, the
launcher icon from res/mipmap-*/ic_launcher.png (the largest), sizes by app.

    python tools/windows/make-manifests.py [--force]

An existing file is left alone unless --force. A variant's AndroidManifest.<v>.xml
gets a WindowsManifest.<v>.json the same way.
"""
import glob
import json
import os
import re
import sys
import xml.etree.ElementTree as ET

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
ANDROID_NS = "{http://schemas.android.com/apk/res/android}"

# Apps with a size of their own (dp), by name: "<app>": ([min w, min h], [default w, default h]).
SIZES = {
}


def label_of(path, default):
    try:
        app = ET.parse(path).getroot().find("application")
        label = app.get(ANDROID_NS + "label") if app is not None else None
        if label and not label.startswith("@"):
            return label
    except Exception:
        pass
    return default


def icon_of(project_dir):
    best = None
    for f in glob.glob(os.path.join(project_dir, "res", "mipmap-*", "ic_launcher.png")):
        if best is None or os.path.getsize(f) > os.path.getsize(best):
            best = f
    return os.path.relpath(best, project_dir).replace("\\", "/") if best else ""


def main():
    force = "--force" in sys.argv
    dirs = set()
    for pat in ("samples/*", "tools/**"):
        for d in glob.glob(os.path.join(ROOT, pat), recursive=True):
            if os.path.isdir(d) and os.path.exists(os.path.join(d, "CMakeLists.txt")):
                dirs.add(d)
    for d in sorted(dirs):
        # A project with a Manifest.json takes the shared keys from it (dil/cmake/dil_manifest.cmake).
        if os.path.exists(os.path.join(d, "Manifest.json")):
            continue
        for manifest in glob.glob(os.path.join(d, "AndroidManifest*.xml")):
            leaf = os.path.basename(manifest)
            m = re.match(r"AndroidManifest(?:\.(.+))?\.xml$", leaf)
            variant = m.group(1) if m else None
            out = os.path.join(d, "WindowsManifest%s.json" % ("." + variant if variant else ""))
            if os.path.exists(out) and not force:
                continue
            base = os.path.basename(d)
            ident = base.lower() + ("-" + variant if variant else "")
            ident = re.sub(r"[^A-Za-z0-9._-]", "-", ident)
            name = label_of(manifest, base)
            mn, df = SIZES.get(base, ([320, 400], [800, 600]))
            doc = {"name": name, "id": ident, "publisher": "", "description": name}
            icon = icon_of(d)
            if icon:
                doc["icon"] = icon
            doc["min_size"] = mn
            doc["default_size"] = df
            with open(out, "w", encoding="utf-8", newline="\n") as f:
                json.dump(doc, f, indent=2)
                f.write("\n")
            print("wrote", os.path.relpath(out, ROOT))


if __name__ == "__main__":
    main()
