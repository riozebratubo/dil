# The rule the 2026-10-01 fix sets, checked over generated code: a local or a
# parameter the emitter declares where members are read bare -- a non-static
# member function, a lambda inside one, or any function of a class whose
# storage is static (a global) -- is named dil_*, so it can never hide the
# storage of a property (x_ for a property x) or a copy's own members (i_).
#
# Reads every .dil.cpp under a corpus directory (corpus.py), each once per
# distinct content, through the NDK clang's JSON AST, and prints the
# declarations that break the rule, grouped by name.
#
#   python tests/regress/fixes-1001/check_locals.py <corpus-dir> [--list]
import concurrent.futures
import glob
import hashlib
import json
import os
import re
import subprocess
import sys

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
corpus = os.path.abspath(sys.argv[1])
listing = "--list" in sys.argv

sdk = os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME") or \
    os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk")
ndks = sorted(glob.glob(os.path.join(sdk, "ndk", "*")),
              key=lambda p: [int(x) for x in re.findall(r"\d+", os.path.basename(p))])
clang = os.path.join(ndks[-1], "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin", "clang++.exe")

user_local = re.compile(r"^(l\d+_|p_)")


def objects(text):
    """The JSON objects clang writes one after another."""
    dec = json.JSONDecoder()
    i, n = 0, len(text)
    while i < n:
        while i < n and text[i] != "{":
            i += 1
        if i >= n:
            return
        try:
            obj, i = dec.raw_decode(text, i)
        except json.JSONDecodeError:
            return
        yield obj


def analyse(path):
    app = os.path.basename(os.path.dirname(path))
    src = os.path.join(root, "converted", app)
    if not os.path.isdir(src):                       # an app is an app
        src = os.path.join(root, "converted", app.split("-")[0])
    ns = "ui"
    with open(path, encoding="utf-8", errors="replace") as f:
        head = f.read()
    m = re.search(r"^namespace (\w+)\s*\{", head, re.M)
    if m:
        ns = m.group(1)
    cmd = [clang, "--target=aarch64-linux-android24", "-fsyntax-only", "-std=c++17", "-fno-exceptions",
           "-fno-rtti", "-Wno-everything", "-ferror-limit=0", "-DDIL_TEST_HOOKS", "-I" + root,
           "-I" + os.path.dirname(path), "-I" + src, "-I" + os.path.join(src, "src"),
           "-I" + os.path.join(src, "app"), "-I" + os.path.join(root, "samples", app), "-I" + os.path.join(src, "native"),
           # the controls' headers, for the directories of cases that have none
           "-I" + os.path.join(corpus, "demo"),
           "-I" + os.path.join(root, "tests", "review", "cases-1001"),
           "-I" + os.path.join(root, "tests", "review", "compiler-cases"),
           "-I" + os.path.join(root, "tests", "review", "cases-0930"),
           "-Xclang", "-ast-dump=json", "-Xclang", "-ast-dump-filter=" + ns + "::", path]
    p = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")

    static_of = {}     # method id -> declared static
    statics_in = {}    # class id -> has static storage named *_
    found = []
    seen_defs = set()

    def scan_class(node):
        has = False
        for ch in node.get("inner", []):
            k = ch.get("kind")
            if k == "CXXMethodDecl":
                static_of[ch["id"]] = ch.get("storageClass") == "static"
            if k == "VarDecl" and ch.get("storageClass") == "static" and ch.get("name", "").endswith("_"):
                has = True
            if k == "CXXRecordDecl":
                scan_class(ch)
        statics_in[node["id"]] = has

    # clang writes a location's file only when it changes, so the file a node
    # is in is the last one said, in the order the dump is read.
    where = {"file": ""}

    def note(loc):
        if not isinstance(loc, dict):
            return
        for part in ("spellingLoc", "expansionLoc"):
            if part in loc:
                note(loc[part])
        if "presumedFile" in loc:
            where["file"] = loc["presumedFile"]
        elif "file" in loc:
            where["file"] = loc["file"]

    methods = ("CXXMethodDecl", "CXXConstructorDecl", "CXXDestructorDecl")

    def visit(node, hazard, fn, cls_static, in_lambda, line):
        k = node.get("kind")
        loc = node.get("loc", {})
        note(loc)
        here = where["file"]
        line = loc.get("presumedLine", loc.get("line", loc.get("expansionLoc", {}).get("line", line)))
        rng = node.get("range", {})
        note(rng.get("begin"))
        note(rng.get("end"))

        if k == "CXXRecordDecl":
            if node.get("definitionData", {}).get("isLambda"):
                in_lambda = True     # its operator() is whatever the function around it is
            else:
                cls_static = statics_in.get(node["id"], False)
                hazard = False
        elif k in methods and not in_lambda:
            has_body = any(c.get("kind") == "CompoundStmt" for c in node.get("inner", []))
            static = node.get("storageClass") == "static" or static_of.get(node.get("previousDecl"), False)
            # A static member reaches members through a pointer -- unless the
            # class's storage is static too, as a global's is.
            hazard = has_body and (not static or cls_static)
            fn = node.get("name", "?")
        elif k == "FunctionDecl" and not in_lambda:
            hazard = False

        if hazard and k in ("VarDecl", "ParmVarDecl", "BindingDecl"):
            name = node.get("name", "")
            # A native body is the app's own C++, between #line directives
            # that name the .dil it was written in.
            if name.endswith("_") and not name.startswith("dil_") and not user_local.match(name)                     and node.get("storageClass") != "static" and not here.endswith(".dil"):
                found.append((name, fn, line))
        for ch in node.get("inner", []):
            visit(ch, hazard, fn, cls_static, in_lambda, line)

    objs = list(objects(p.stdout))
    for o in objs:           # declarations first: static-ness is on the in-class one
        if o.get("kind") == "CXXRecordDecl":
            scan_class(o)
    global_classes = {cid for cid, has in statics_in.items() if has}
    for o in objs:
        visit(o, False, "?", o.get("parentDeclContextId") in global_classes, False, 0)
    return path, found, p.returncode


files, seen = [], set()
for path in sorted(glob.glob(os.path.join(corpus, "*", "*.dil.cpp"))):
    with open(path, "rb") as f:
        h = hashlib.sha1(f.read()).hexdigest()
    if h not in seen:
        seen.add(h)
        files.append(path)

by_name = {}
with concurrent.futures.ThreadPoolExecutor(8) as ex:
    for path, found, rc in ex.map(analyse, files):
        for name, fn, line in found:
            key = re.sub(r"\d+", "N", name)
            by_name.setdefault(key, []).append((os.path.relpath(path, corpus), fn, line))

total = sum(len(v) for v in by_name.values())
print("%d distinct files, %d declarations break the rule, %d names" % (len(files), total, len(by_name)))
for name, where in sorted(by_name.items(), key=lambda kv: (-len(kv[1]), kv[0])):
    fns = sorted({re.sub(r"\d+", "N", fn) for _, fn, _ in where})
    print("  %-14s %6d   in %s" % (name, len(where), ", ".join(fns[:8]) + (" ..." if len(fns) > 8 else "")))
    if listing:
        for path, fn, line in where[:3]:
            print("      %s:%d (%s)" % (path, line, fn))
