# The strongest thing that can be said of a change to what dilc writes without
# running every app: the C++ of two corpora (corpus.py), from two dilc builds,
# compiled by the NDK clang to assembly (-O1 -S), file against file. Renamed
# locals, dropped brackets and `else if` written in a row leave no trace in the
# assembly, so every file that differs is one a fix really changed -- a short
# list a person can read.
#
#   python tests/regress/fixes-1001/asm_compare.py <old-corpus> <new-corpus> [--all] [--keep]
#
# Only the app directories are compared (the case directories hold files that
# are meant to differ); --all takes those too. Results are cached in
# <new-corpus>/asm-compare.json by content, so a run that is cut short picks up
# where it stopped. --keep leaves the two .s files of each differing file in
# <new-corpus>/asm-diff/ to be diffed by hand.
import concurrent.futures
import glob
import hashlib
import json
import os
import re
import subprocess
import sys

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
old, new = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
everything = "--all" in sys.argv
keep = "--keep" in sys.argv

sdk = os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME") or \
    os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk")
ndks = sorted(glob.glob(os.path.join(sdk, "ndk", "*")),
              key=lambda p: [int(x) for x in re.findall(r"\d+", os.path.basename(p))])
clang = os.path.join(ndks[-1], "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin", "clang++.exe")


def digest(path, corpus):
    # A file and the headers beside it that it includes: a renamed member in a
    # header changes nothing in the .cpp's text and everything in its code.
    h = hashlib.sha1()
    here = os.path.dirname(path)
    todo, seen = [path], set()
    while todo:
        p = todo.pop()
        if p in seen or not os.path.exists(p):
            continue
        seen.add(p)
        with open(p, "rb") as f:
            data = f.read().replace(corpus.replace("\\", "/").encode(), b"")
        h.update(data)
        for m in re.finditer(rb'#include "([^"/]+\.h)"', data):
            todo.append(os.path.join(here, m.group(1).decode()))
    return h.hexdigest()


def asm(path, corpus):
    app = os.path.basename(os.path.dirname(path))
    src = os.path.join(root, "converted", app)
    if not os.path.isdir(src):
        src = os.path.join(root, "converted", app.split("-")[0])
    cmd = [clang, "--target=aarch64-linux-android24", "-S", "-O1", "-o", "-", "-std=c++17", "-fno-exceptions",
           "-fno-rtti", "-w", "-DDIL_TEST_HOOKS", "-I" + root, "-I" + os.path.dirname(path), "-I" + src,
           "-I" + os.path.join(src, "src"), "-I" + os.path.join(src, "app"), "-I" + os.path.join(root, "samples", app),
           "-I" + os.path.join(corpus, "demo"), path]
    p = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if p.returncode != 0:
        return None
    return "\n".join(l for l in p.stdout.splitlines()
                     if not l.startswith("\t.file") and not l.startswith("\t.ident"))


cache_path = os.path.join(new, "asm-compare.json")
cache = {}
if os.path.exists(cache_path):
    with open(cache_path, encoding="utf-8") as f:
        cache = json.load(f)

pairs = {}   # (old digest, new digest) -> [rel, ...]
only = []
for path in sorted(glob.glob(os.path.join(new, "*", "*.dil.cpp"))):
    rel = os.path.relpath(path, new)
    if not everything and rel.startswith("cases-"):
        continue
    other = os.path.join(old, rel)
    if not os.path.exists(other):
        only.append(rel)
        continue
    pairs.setdefault((digest(other, old), digest(path, new)), []).append(rel)


def one(item):
    (a, b), rels = item
    key = a + ":" + b
    if key in cache:
        return key, cache[key]
    if a == b:
        return key, "same text"
    x, y = asm(os.path.join(old, rels[0]), old), asm(os.path.join(new, rels[0]), new)
    if x is None or y is None:
        return key, "not compiled" if x is None and y is None else ("old not compiled" if x is None else "new not compiled")
    if x == y:
        return key, "same code"
    if keep:
        d = os.path.join(new, "asm-diff")
        os.makedirs(d, exist_ok=True)
        name = rels[0].replace("\\", "_").replace("/", "_")
        with open(os.path.join(d, name + ".old.s"), "w", encoding="utf-8") as f:
            f.write(x)
        with open(os.path.join(d, name + ".new.s"), "w", encoding="utf-8") as f:
            f.write(y)
    return key, "DIFFERENT"


done = 0
with concurrent.futures.ThreadPoolExecutor(14) as ex:
    for key, what in ex.map(one, pairs.items()):
        cache[key] = what
        done += 1
        if done % 100 == 0:
            with open(cache_path, "w", encoding="utf-8") as f:
                json.dump(cache, f)
with open(cache_path, "w", encoding="utf-8") as f:
    json.dump(cache, f)

count = {}
for (a, b), rels in pairs.items():
    what = cache[a + ":" + b]
    count[what] = count.get(what, 0) + 1
print("%d distinct files of %d: %s" % (len(pairs), sum(len(r) for r in pairs.values()),
                                       ", ".join("%d %s" % (n, w) for w, n in sorted(count.items()))))
if only:
    print("%d only in the new corpus" % len(only))
for (a, b), rels in sorted(pairs.items(), key=lambda kv: kv[1][0]):
    what = cache[a + ":" + b]
    if what not in ("same text", "same code"):
        print("  %-18s %s%s" % (what, rels[0].replace("\\", "/"), "  (+%d like it)" % (len(rels) - 1) if len(rels) > 1 else ""))
