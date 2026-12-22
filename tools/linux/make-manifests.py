"""Writes a LinuxManifest.json beside every WindowsManifest.json that has none, with --mac
a MacManifest.json beside every LinuxManifest.json, and with --ios an IosManifest.json beside every
MacManifest.json:

    python3 tools/linux/make-manifests.py [--mac | --ios] [--force]

The Mac's comes from the Linux one (name, id, description, icon, sizes, file associations), its category from
the .desktop Categories, and what Linux lacks from the app's AndroidManifest.xml: the usage strings TCC needs
(CAMERA, RECORD_AUDIO, BLUETOOTH_*) and cleartext HTTP (usesCleartextTraffic).

name, description, icon, sizes and file associations come from the Windows manifest; the id becomes
reverse-DNS (org.dil.<id>: it is the Wayland app_id, the .desktop file's name and the D-Bus name); the
.desktop Categories default to Utility. An existing file is left alone unless --force. A variant's
WindowsManifest.<v>.json gets a LinuxManifest.<v>.json the same way.
"""
import glob
import json
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CATEGORIES = {"notes": "Office;Utility;", "docpage": "Office;Viewer;"}


MAC_CATEGORY = [("Office", "public.app-category.productivity"), ("Viewer", "public.app-category.books"),
                ("Audio", "public.app-category.music"), ("Game", "public.app-category.games"),
                ("Development", "public.app-category.developer-tools"), ("Graphics", "public.app-category.graphics-design"),
                ("Education", "public.app-category.education"), ("Network", "public.app-category.social-networking")]
UTIS = {".epub": "org.idpf.epub-container", ".pdf": "com.adobe.pdf", ".txt": "public.plain-text",
        ".wav": "com.microsoft.waveform-audio", ".mid": "public.midi-audio", ".json": "public.json",
        ".zip": "public.zip-archive", ".png": "public.png", ".jpg": "public.jpeg", ".md": "net.daringfireball.markdown"}


def android_facts(folder, variant):
    """(usage dict, cleartext) from the AndroidManifest[.<variant>].xml beside it."""
    usage, http = {}, False
    for leaf in (["AndroidManifest.%s.xml" % variant] if variant else []) + ["AndroidManifest.xml"]:
        p = os.path.join(folder, leaf)
        if not os.path.exists(p):
            continue
        x = open(p, encoding="utf-8").read()
        if "android.permission.CAMERA" in x:
            usage["camera"] = "Takes pictures for the app."
        if "android.permission.RECORD_AUDIO" in x:
            usage["microphone"] = "Records sound for the app."
        if re.search(r"android\.permission\.BLUETOOTH", x):
            usage["bluetooth"] = "Connects to Bluetooth devices the app works with."
        http = 'usesCleartextTraffic="true"' in x
        break
    return usage, http


def make_mac(force):
    n = 0
    for l in sorted(glob.glob(os.path.join(ROOT, "**", "LinuxManifest*.json"), recursive=True)):
        rel = os.path.relpath(l, ROOT)
        if rel.startswith(("build", "out", ".claude")) or "backup" in rel:
            continue
        # A project with a Manifest.json takes the shared keys from it (dil/cmake/dil_manifest.cmake):
        # nothing to derive.
        if os.path.exists(os.path.join(os.path.dirname(l), "Manifest.json")):
            continue
        out = os.path.join(os.path.dirname(l), os.path.basename(l).replace("LinuxManifest", "MacManifest"))
        if os.path.exists(out) and not force:
            continue
        j = json.load(open(l, encoding="utf-8"))
        m = re.match(r"LinuxManifest\.(.+)\.json$", os.path.basename(l))
        usage, http = android_facts(os.path.dirname(l), m.group(1) if m else "")
        bundle = re.sub(r"[^A-Za-z0-9.-]", "-", j.get("id", "org.dil.app"))
        d = {"name": j.get("name", "App"), "id": j.get("id", bundle), "bundle_id": bundle,
             "description": j.get("description", j.get("name", "App"))}
        if j.get("icon"):
            d["icon"] = j["icon"]
        cats = j.get("categories", "")
        d["category"] = next((c for k, c in MAC_CATEGORY if k in cats), "public.app-category.utilities")
        d["copyright"] = "\u00a9 " + d["name"]
        for k in ("min_size", "default_size"):
            if k in j:
                d[k] = j[k]
        if j.get("file_associations"):
            fa = []
            for a in j["file_associations"]:
                b = {"extension": a["extension"], "name": a.get("name", a["extension"] + " file")}
                if a.get("mime"):
                    b["mime"] = a["mime"]
                if UTIS.get(a["extension"].lower()):
                    b["uti"] = UTIS[a["extension"].lower()]
                b["role"] = "Viewer"
                fa.append(b)
            d["file_associations"] = fa
        if usage:
            d["usage"] = usage
        if http:
            d["allow_http"] = True
        with open(out, "w", encoding="utf-8", newline="\n") as f:
            json.dump(d, f, indent=2, ensure_ascii=False)
            f.write("\n")
        n += 1
        print("wrote", os.path.relpath(out, ROOT))
    print(n, "Mac manifest(s) written")


# The iPhone and iPad's own facts, from the app's Android manifest: the supported orientations
# (screenOrientation), the photo library, and which apps talk to a LAN peer (iOS asks the person once).
LAN_APPS = {"fetch"}
FILES_APPS = {"notes", "docpage"}


def android_orientation(folder, variant):
    """"portrait", "landscape" or "" (any), from screenOrientation in the AndroidManifest[.<variant>].xml."""
    for leaf in (["AndroidManifest.%s.xml" % variant] if variant else []) + ["AndroidManifest.xml"]:
        p = os.path.join(folder, leaf)
        if not os.path.exists(p):
            continue
        m = re.search(r'screenOrientation="([a-zA-Z]+)"', open(p, encoding="utf-8").read())
        if m:
            o = m.group(1).lower()
            if o in ("portrait", "sensorportrait", "reverseportrait", "userportrait", "fullsensorportrait"):
                return "portrait"
            if o in ("landscape", "sensorlandscape", "reverselandscape", "userlandscape"):
                return "landscape"
        return ""
    return ""


def uses_photos(folder, variant):
    for leaf in (["AndroidManifest.%s.xml" % variant] if variant else []) + ["AndroidManifest.xml"]:
        p = os.path.join(folder, leaf)
        if os.path.exists(p):
            x = open(p, encoding="utf-8").read()
            return "READ_MEDIA_IMAGES" in x or "READ_EXTERNAL_STORAGE" in x
    return False


def make_ios(force):
    n = 0
    for m in sorted(glob.glob(os.path.join(ROOT, "**", "MacManifest*.json"), recursive=True)):
        rel = os.path.relpath(m, ROOT)
        if rel.startswith(("build", "out", ".claude")) or "backup" in rel:
            continue
        # A project with a Manifest.json takes the shared keys from it (dil/cmake/dil_manifest.cmake):
        # nothing to derive.
        if os.path.exists(os.path.join(os.path.dirname(m), "Manifest.json")):
            continue
        out = os.path.join(os.path.dirname(m), os.path.basename(m).replace("MacManifest", "IosManifest"))
        if os.path.exists(out) and not force:
            continue
        j = json.load(open(m, encoding="utf-8"))
        v = re.match(r"MacManifest\.(.+)\.json$", os.path.basename(m))
        variant = v.group(1) if v else ""
        folder = os.path.dirname(m)
        ident = re.sub(r"[^a-z0-9]", "", os.path.basename(folder).lower())
        d = {k: j[k] for k in ("name", "id", "bundle_id", "description", "icon", "category", "copyright") if k in j}
        d["devices"] = "both"
        o = android_orientation(folder, variant)
        if o:
            d["orientations"] = {"iphone": o, "ipad": o}
        usage = dict(j.get("usage", {}))
        if uses_photos(folder, variant):
            usage["photos"] = "Chooses pictures from your library for the app."
        if ident in LAN_APPS or j.get("allow_http"):
            usage["local_network"] = "Finds and talks to devices and servers on your local network."
        if usage:
            d["usage"] = usage
        if j.get("allow_http"):
            d["allow_http"] = True
        if ident in FILES_APPS:
            d["files_visible"] = True
        if j.get("file_associations"):
            d["file_associations"] = j["file_associations"]
        with open(out, "w", encoding="utf-8", newline="\n") as f:
            json.dump(d, f, indent=2, ensure_ascii=False)
            f.write("\n")
        n += 1
        print("wrote", os.path.relpath(out, ROOT))
    print(n, "iOS manifest(s) written")


def main():
    force = "--force" in sys.argv
    if "--mac" in sys.argv:
        make_mac(force)
        return
    if "--ios" in sys.argv:
        make_ios(force)
        return
    n = 0
    for w in sorted(glob.glob(os.path.join(ROOT, "**", "WindowsManifest*.json"), recursive=True)):
        rel = os.path.relpath(w, ROOT)
        if rel.startswith(("build", "out", ".claude", "tools" + os.sep + "windows")) or "backup" in rel:
            continue
        # A project with a Manifest.json takes the shared keys from it (dil/cmake/dil_manifest.cmake):
        # nothing to derive.
        if os.path.exists(os.path.join(os.path.dirname(w), "Manifest.json")):
            continue
        out = os.path.join(os.path.dirname(w), os.path.basename(w).replace("WindowsManifest", "LinuxManifest"))
        if os.path.exists(out) and not force:
            continue
        j = json.load(open(w, encoding="utf-8"))
        ident = re.sub(r"[^A-Za-z0-9_-]", "", j.get("id", "app")) or "app"
        d = {"name": j.get("name", ident), "id": "org.dil." + ident, "description": j.get("description", j.get("name", ident))}
        if j.get("icon"):
            d["icon"] = j["icon"]
        d["categories"] = CATEGORIES.get(ident, "Utility;")
        for k in ("min_size", "default_size", "single_instance", "file_associations"):
            if k in j:
                d[k] = j[k]
        with open(out, "w", encoding="utf-8", newline="\n") as f:
            json.dump(d, f, indent=2, ensure_ascii=False)
            f.write("\n")
        n += 1
        print("wrote", os.path.relpath(out, ROOT))
    print(n, "manifest(s) written")


main()
