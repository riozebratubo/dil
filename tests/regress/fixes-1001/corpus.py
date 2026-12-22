# Runs one dilc over every .dil the app builds compile, with the flags those
# builds give it, into a directory of its own: the corpus the 2026-10-01 fixes
# are compared over (compare.py). The command lines come from the
# build/arm64-v8a-*/build.ninja files already on disk; the regression cases
# (tests/runtime-platform/cases) and the review's probes (cases-1001) are added, plain.
#
#   python tests/regress/fixes-1001/corpus.py <dilc.exe> <out-dir>
import concurrent.futures
import glob
import os
import re
import subprocess
import sys

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
dilc = os.path.abspath(sys.argv[1])
out = os.path.abspath(sys.argv[2])

jobs = {}   # (app, input) -> flags
for ninja in sorted(glob.glob(os.path.join(root, "build", "arm64-v8a-*", "build.ninja"))):
    app = os.path.basename(os.path.dirname(ninja))[len("arm64-v8a-"):]
    with open(ninja, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.search(r"dilc\.exe (\S+\.dil) -o \S+((?: \S+)*?)\"?\s*$", line)
            if not m or "COMMAND" not in line:
                continue
            src = m.group(1).replace("$:", ":")
            flags = [a.replace("$:", ":").strip('"') for a in m.group(2).split()]
            if os.path.exists(src):
                jobs[(app, os.path.normcase(src))] = (src, flags)

controls = os.path.join(root, "dil", "controls").replace("\\", "/")
for extra, name in ((os.path.join(root, "tests", "runtime-platform", "cases"), "cases-v11"),
                    (os.path.join(root, "tests", "review", "cases-1001"), "cases-1001"),
                    (os.path.join(root, "tests", "review", "cases-0930"), "cases-0930"),
                    (os.path.join(root, "tests", "review", "compiler-cases"), "cases-0925")):
    for src in sorted(glob.glob(os.path.join(extra, "*.dil"))):
        jobs[(name, os.path.normcase(src))] = (src.replace("\\", "/"), ["--controls", controls])


def run(item):
    (app, _), (src, flags) = item
    dest = os.path.join(out, app)
    os.makedirs(dest, exist_ok=True)
    p = subprocess.run([dilc, src, "-o", dest] + flags, capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    stem = os.path.splitext(os.path.basename(src))[0]
    with open(os.path.join(dest, stem + ".dil.log"), "w", encoding="utf-8") as f:
        f.write("exit %d\n" % p.returncode)
        f.write((p.stdout + p.stderr).replace(out.replace("\\", "/"), "<out>"))
    return p.returncode


with concurrent.futures.ThreadPoolExecutor(8) as ex:
    codes = list(ex.map(run, sorted(jobs.items())))
print("%d files through %s: %d ok, %d refused, %d other" % (
    len(codes), os.path.basename(dilc), sum(c == 0 for c in codes),
    sum(c == 1 for c in codes), sum(c not in (0, 1) for c in codes)))
by_app = {}
for ((app, _), _), c in zip(sorted(jobs.items()), codes):
    by_app.setdefault(app, [0, 0, 0])[0 if c == 0 else 1 if c == 1 else 2] += 1
print("  " + "  ".join("%s %d/%d/%d" % (a, v[0], v[1], v[2]) for a, v in sorted(by_app.items())))
