"""1021b review: every built-in element property whose sink is an enum, read
back in a binding and compared with a string. dilc must either refuse the read
or write C++ that compiles; `enum == "word"` (w11/w12) is what this hunts.

Parses dil/compiler/dil_sema.cpp: the PropSpec tables (`const PropSpec kX[] =`)
and find_spec()'s `if (kind == "K") return look(kX, name);` lines. For each
(kind, property) one probe goes to build/enum-reads-1021b/, dilc compiles it,
and if dilc says ok the NDK clang syntax-checks the C++.

    python -I tests/regress/compiler-1021b/enum_reads.py
Prints one line per (kind, property): REFUSED, OK, or CXXFAIL (the bug), and a
summary. Results also go to enum_reads.txt next to this script.
"""
import glob
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
DILC = os.path.join(ROOT, "build", "dilc", "bin", "dilc.exe")
OUT = os.path.join(ROOT, "build", "enum-reads-1021b")
SEMA = open(os.path.join(ROOT, "dil", "compiler", "dil_sema.cpp"), encoding="utf-8").read()


def clang():
    sdk = os.environ.get("ANDROID_SDK_ROOT") or os.environ.get("ANDROID_HOME") or \
        os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk")
    ndks = sorted(glob.glob(os.path.join(sdk, "ndk", "*")),
                  key=lambda p: [int(x) for x in re.findall(r"\d+", os.path.basename(p))])
    return os.path.join(ndks[-1], "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin", "clang++.exe")


def tables():
    out = {}
    for m in re.finditer(r"const PropSpec (k\w+)\[\] = \{(.*?)\n\};", SEMA, re.S):
        rows = re.findall(r'\{\s*"([\w.]+)",\s*TypeKind::(\w+),\s*\w+,\s*\w+,\s*Sink::(\w+)', m.group(2))
        out[m.group(1)] = rows
    return out


def kinds():
    pairs = re.findall(r'if \(kind == "(\w+)"\)\s*return look\((k\w+), name\);', SEMA)
    pairs.append(("Rectangle", "kPanel"))
    pairs.append(("Item", "kFree"))
    return pairs


# What sema refuses to read already (the list near "cannot be read; it only takes a literal").
def refused_sinks():
    # Copied from dil_sema.cpp (~29518) at ea20c223; a regex over the source
    # caught too much.
    # After the 1021b fix every enum sink is swept (refused or read as its
    # word); only the never-readable non-enums are left out.
    return {"Anchor", "ItemRef", "Sequence", "ImhFlags", "Regex"}


def main():
    os.makedirs(OUT, exist_ok=True)
    cl = clang()
    tabs = tables()
    known_refused = refused_sinks()
    lines = []
    counts = {}
    seen = set()
    # `--other`: instead of the enums, every sink that is not a plain Field or
    # Poll (Accepted, Accessor, ImageSrc, StateNames, FxColor ...), read with
    # a comparison that fits its type.
    other = "--other" in sys.argv
    for kind, tab in kinds():
        for name, ty, sink in tabs.get(tab, []):
            if other:
                if sink in ("Field", "Poll") or sink.endswith("Enum") or sink in known_refused:
                    continue
            elif not (sink.endswith("Enum") and ty == "String") or sink in known_refused:
                continue
            if (kind, name) in seen:
                continue
            seen.add((kind, name))
            comp = "ER%s%s" % (kind, re.sub(r"\W", "", name.title()))
            test = {"Real": "e.%s + 1 > 0", "Int": "e.%s + 1 > 0", "Bool": "e.%s",
                    "Color": "e.%s == \"#ff0000\""}.get(ty, "e.%s == \"x\"") % name
            src = ("%s : Item {\n    width: 100; height: 100\n    %s { id: e }\n"
                   "    Text { text: %s ? \"a\" : \"b\" }\n}\n") % (comp, kind, test)
            path = os.path.join(OUT, comp + ".dil")
            open(path, "w").write(src)
            p = subprocess.run([DILC, path, "-o", OUT], capture_output=True, text=True)
            if p.returncode != 0:
                why = (p.stdout + p.stderr).strip().splitlines()
                verdict = "REFUSED " + (why[0].split("error:")[-1].strip() if why else "")
            else:
                cpp = os.path.join(OUT, comp + ".dil.cpp")
                c = subprocess.run([cl, "--target=aarch64-linux-android24", "-fsyntax-only", "-std=c++17",
                                    "-fno-exceptions", "-fno-rtti", "-I" + ROOT, "-I" + OUT, cpp],
                                   capture_output=True, text=True)
                if c.returncode != 0:
                    err = [l for l in c.stderr.splitlines() if "error:" in l]
                    verdict = "CXXFAIL " + (err[0].split("error:")[-1].strip() if err else "")
                else:
                    verdict = "OK"
            tag = verdict.split()[0]
            counts[tag] = counts.get(tag, 0) + 1
            line = "%-8s %-22s %-24s %-14s %s" % (tag, kind, name, sink, verdict[len(tag):].strip()[:110])
            print(line, flush=True)
            lines.append(line)
    summary = "%s   (sinks refused by name: %s)" % (counts, ", ".join(sorted(known_refused)))
    print(summary)
    out_name = "other_reads.txt" if other else "enum_reads.txt"
    open(os.path.join(HERE, out_name), "w").write("\n".join(lines + [summary]) + "\n")


if __name__ == "__main__":
    main()
