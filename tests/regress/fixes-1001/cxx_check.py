# Puts every distinct .dil.cpp of a corpus (corpus.py) through the NDK clang,
# -fsyntax-only with -Wall -Wextra, and writes what it said to
# <corpus>/cxx-check.txt, one line per diagnostic with the corpus path taken
# out -- so two corpora, from two dilc builds, can be compared line for line:
# what is in the second and not in the first is what the newer dilc broke.
#
#   python tests/regress/fixes-1001/cxx_check.py <corpus-dir> [<other-corpus-dir>]
#
# With a second corpus, prints the diagnostics only it has.
import concurrent.futures
import glob
import hashlib
import os
import re
import subprocess
import sys

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
sdk = os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME") or \
    os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk")
ndks = sorted(glob.glob(os.path.join(sdk, "ndk", "*")),
              key=lambda p: [int(x) for x in re.findall(r"\d+", os.path.basename(p))])
clang = os.path.join(ndks[-1], "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin", "clang++.exe")


def check(corpus):
    corpus = os.path.abspath(corpus)
    files, seen = [], set()
    for path in sorted(glob.glob(os.path.join(corpus, "*", "*.dil.cpp"))):
        with open(path, "rb") as f:
            h = hashlib.sha1(f.read().replace(corpus.replace("\\", "/").encode(), b"")).hexdigest()
        if h not in seen:
            seen.add(h)
            files.append(path)

    def one(path):
        app = os.path.basename(os.path.dirname(path))
        src = os.path.join(root, "converted", app)
        if not os.path.isdir(src):
            src = os.path.join(root, "converted", app.split("-")[0])
        cmd = [clang, "--target=aarch64-linux-android24", "-fsyntax-only", "-std=c++17", "-fno-exceptions",
               "-fno-rtti", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-unused-function",
               "-Wno-unused-variable", "-Wno-unused-private-field", "-Wno-unused-but-set-variable",
               "-Wno-unused-lambda-capture", "-Wno-missing-field-initializers", "-ferror-limit=0",
               "-DDIL_TEST_HOOKS", "-I" + root, "-I" + os.path.dirname(path), "-I" + src,
               "-I" + os.path.join(src, "src"), "-I" + os.path.join(src, "app"), "-I" + os.path.join(root, "samples", app),
               "-I" + os.path.join(corpus, "demo"),
               "-I" + os.path.join(root, "tests", "review", "cases-1001"),
               "-I" + os.path.join(root, "tests", "review", "compiler-cases"),
               "-I" + os.path.join(root, "tests", "review", "cases-0930"), path]
        p = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
        rel = os.path.relpath(path, corpus).replace("\\", "/")
        out = []
        for line in p.stderr.splitlines():
            m = re.search(r":\d+:\d+: (fatal error|error|warning): (.*)$", line)
            if m:
                where = "own" if rel.split("/")[-1] in line.replace("\\", "/") else "inc"
                out.append("%s [%s] %s: %s" % (rel, where, m.group(1), m.group(2)))
        return out

    lines = []
    with concurrent.futures.ThreadPoolExecutor(8) as ex:
        for out in ex.map(one, files):
            lines.extend(out)
    lines.sort()
    with open(os.path.join(corpus, "cxx-check.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    errors = sum(" error: " in l for l in lines)
    print("%s: %d distinct files, %d errors, %d warnings" % (os.path.basename(corpus), len(files), errors,
                                                           len(lines) - errors))
    return lines


first = check(sys.argv[1])
if len(sys.argv) > 2:
    second = check(sys.argv[2])
    old = set(first)
    new = [l for l in second if l not in old]
    print("%d diagnostics only the second has:" % len(new))
    for l in new[:80]:
        print("  " + l[:230])
