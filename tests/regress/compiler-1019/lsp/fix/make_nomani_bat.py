# make_nomani_bat.py -- fix round 2026-10-20, area lsp: writes
# build\fix1019-lsp\nomani\build.bat, the area's build without dilc.manifest
# (the ANSI code page, as build\dilc-host has it), to show L-1 (path::string()
# throwing on a non-ACP name) is fixed in the code, not only by the manifest.
import os

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", ".."))
src = os.path.join(ROOT, "build", "fix1019-lsp", "build.bat")
dst_dir = os.path.join(ROOT, "build", "fix1019-lsp", "nomani")
os.makedirs(dst_dir, exist_ok=True)
s = open(src, encoding="utf-8").read()
s = s.replace("build\\fix1019-lsp\\", "build\\fix1019-lsp\\nomani\\")
s = s.replace(" /MANIFEST:EMBED /MANIFESTINPUT:dil/compiler/dilc.manifest", "")
open(os.path.join(dst_dir, "build.bat"), "w", encoding="utf-8").write(s)
print(s[-300:])
