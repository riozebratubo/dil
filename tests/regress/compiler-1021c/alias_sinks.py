"""1021c review: every built-in element property whose sink is not a plain
Field, reached through a `property alias` of a component and then read (a
binding in the holder) or written (a handler in the holder). The 1021b round
made direct reads/writes of enum and Accepted props refuse or compile
(enum_reads.py); this asks the same of the alias path, which e03/e03b showed
emitting `const std::string& elide() { return n_t_.elide; }`.

Reuses compiler-1021b/enum_reads.py's table parsing (PropSpec tables +
find_spec()'s kind lines). For each (kind, property, mode in read/write) one
probe goes to build/alias-sinks-1021c/, dilc compiles it, and if dilc says ok
the NDK clang syntax-checks the C++.

    python -I tests/regress/compiler-1021c/alias_sinks.py [--dilc <exe>] [--tag <name>]
Prints one line per probe: REFUSED, OK, or CXXFAIL (the bug), and a summary.
Results go to alias_sinks[_<tag>].txt next to this script.
"""
import importlib.util
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
spec = importlib.util.spec_from_file_location(
    "enum_reads", os.path.join(HERE, "..", "compiler-1021b", "enum_reads.py"))
er = importlib.util.module_from_spec(spec)
spec.loader.exec_module(er)

DILC = er.DILC
TAG = ""
args = sys.argv[1:]
if "--dilc" in args:
    DILC = os.path.abspath(args[args.index("--dilc") + 1])
if "--tag" in args:
    TAG = args[args.index("--tag") + 1]
OUT = os.path.join(ROOT, "build", "alias-sinks-1021c" + ("-" + TAG if TAG else ""))

# Kinds that cannot stand as a plain child (refused for placement, not for
# the alias): noise here.
SKIP_KINDS = {"Gradient", "ShapePath", "DoubleValidator", "IntValidator", "RegularExpressionValidator",
              "GradientStop", "Shape", "LayerMultiEffect", "ShapeLinearGradient",
              "ShapeRadialGradient", "ShapeConicalGradient"}

READ = {"Real": "w.a + 1 > 0", "Int": "w.a + 1 > 0", "Bool": "w.a", "Color": "w.a == \"#ff0000\""}
WRITE = {"Real": "1", "Int": "1", "Bool": "true", "Color": "\"#ff0000\""}


def run(cl, comp, src):
    path = os.path.join(OUT, comp + ".dil")
    open(path, "w").write(src)
    p = subprocess.run([DILC, path, "-o", OUT], capture_output=True, text=True)
    if p.returncode != 0:
        why = [l for l in (p.stdout + p.stderr).strip().splitlines() if "error:" in l]
        return "REFUSED " + (why[0].split("error:")[-1].strip() if why else "")
    cpp = os.path.join(OUT, comp + ".dil.cpp")
    c = subprocess.run([cl, "--target=aarch64-linux-android24", "-fsyntax-only", "-std=c++17",
                        "-fno-exceptions", "-fno-rtti", "-I" + ROOT, "-I" + OUT, cpp],
                       capture_output=True, text=True)
    if c.returncode != 0:
        err = [l for l in c.stderr.splitlines() if "error:" in l]
        return "CXXFAIL " + (err[0].split("error:")[-1].strip() if err else "")
    return "OK"


def main():
    os.makedirs(OUT, exist_ok=True)
    cl = er.clang()
    tabs = er.tables()
    lines, counts, seen = [], {}, set()
    for kind, tab in er.kinds():
        if kind in SKIP_KINDS:
            continue
        for name, ty, sink in tabs.get(tab, []):
            if sink == "Field" or (kind, name) in seen:
                continue
            seen.add((kind, name))
            base = "AS%s%s" % (kind, re.sub(r"\W", "", name.title()))
            for mode in ("read", "write"):
                comp = base + mode.title()
                if mode == "read":
                    use = "    Text { text: %s ? \"a\" : \"b\" }\n" % READ.get(ty, "w.a == \"x\"")
                else:
                    use = ("    MouseArea { anchors.fill: parent; onClicked: w.a = %s }\n"
                           % WRITE.get(ty, "\"x\""))
                src = ("%sInner : Item {\n    width: 50; height: 50\n    property alias a: e.%s\n"
                       "    %s { id: e }\n}\n\n%s : Item {\n    width: 100; height: 100\n"
                       "    %sInner { id: w }\n%s}\n") % (comp, name, kind, comp, comp, use)
                verdict = run(cl, comp, src)
                tag = verdict.split()[0]
                counts[tag] = counts.get(tag, 0) + 1
                line = "%-8s %-5s %-20s %-24s %-14s %s" % (tag, mode, kind, name, sink,
                                                          verdict[len(tag):].strip()[:100])
                print(line, flush=True)
                lines.append(line)
    summary = str(counts)
    print(summary)
    name = "alias_sinks%s.txt" % ("_" + TAG if TAG else "")
    open(os.path.join(HERE, name), "w").write("\n".join(lines + [summary]) + "\n")


if __name__ == "__main__":
    main()
