#!/usr/bin/env python3
"""Every `// expect:` case under tests/, against one dilc, in about half a minute.

The case suites (tests/*/cases.ps1, the *-cases-test.ps1 scripts) each run their
own folder and then compile the C++ dilc wrote; together they take many minutes
and are run from tests/dil-test.ps1. This runs dilc alone over all of them: what
to run after a change to the compiler or to a control, before the suites. It
found a control change that had broken `delegate:` on every component based on
ComboBox, and four expectations nobody had updated (review 2027-01-01).

    python tests/expect-cases.py [--dilc <dilc>] [--controls <dir>] [folder...]

A case's first line says what must happen, as in the suites:

    // expect: ok             dilc succeeds and prints no warning
    // expect: warning: <t>   dilc succeeds and prints a warning containing <t>
    // expect: <text>         dilc fails and <text> is in what it prints

and `// has: <text>` / `// absent: <text>` lines after it add to that (with a
`has:`, an ok case may warn; where a folder means the generated code by `has:`,
that is read too). A case that fails is tried once more with
--accessibility --regex, which some folders' own runners pass. Not run here:
the C++ check, the `emits:`/`omits:`/`order:` lines, and the folders whose
cases are not in this form (shader/, invalid/).

Exit code: the number of cases that failed.
"""
import argparse
import os
import subprocess
import sys
import tempfile

SKIP_DIRS = {"build", "lib", "out", "shader", "invalid"}


def run(cmd):
    try:
        p = subprocess.run(cmd, capture_output=True, stdin=subprocess.DEVNULL, timeout=120)
        return p.returncode, (p.stdout + p.stderr).decode("utf-8", "replace")
    except subprocess.TimeoutExpired:
        return "timeout", ""


def verdict(want, has, absent, rc, msg):
    if want == "ok":
        good = rc == 0 and (bool(has) or "warning:" not in msg)
    elif want.startswith("warning:"):
        good = rc == 0 and "warning:" in msg and want[len("warning:"):].strip() in msg
    else:
        good = rc == 1 and want in msg
    return good and all(t in msg for t in has) and not any(t in msg for t in absent)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.dirname(here)
    exe = "dilc.exe" if os.name == "nt" else "dilc"
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--dilc", default=os.path.join(root, "build", "dilc", "bin", exe))
    ap.add_argument("--controls", default=os.path.join(root, "dil", "controls"))
    ap.add_argument("folders", nargs="*", default=[here])
    a = ap.parse_args()
    if not os.path.isfile(a.dilc):
        print("no dilc at %s; build first" % a.dilc)
        return 2

    total = failed = 0
    with tempfile.TemporaryDirectory() as out:
        for top in a.folders:
            for folder, dirs, files in os.walk(top):
                dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
                for f in sorted(files):
                    if not f.endswith(".dil"):
                        continue
                    path = os.path.join(folder, f)
                    with open(path, encoding="utf-8", errors="replace") as fh:
                        head = [fh.readline().strip() for _ in range(12)]
                    if not head[0].startswith("// expect:"):
                        continue
                    want = head[0][len("// expect:"):].strip()
                    has = [l[len("// has:"):].strip() for l in head if l.startswith("// has:")]
                    absent = [l[len("// absent:"):].strip() for l in head if l.startswith("// absent:")]
                    total += 1
                    cmd = [a.dilc, path, "-o", out, "--controls", a.controls]
                    rc, msg = run(cmd)
                    # (In some folders `has:` is about the code dilc wrote: both are read.)
                    stem = os.path.join(out, f)
                    code = ""
                    for made in (stem + ".cpp", stem + ".h"):
                        if rc == 0 and os.path.isfile(made):
                            with open(made, encoding="utf-8", errors="replace") as fh:
                                code += fh.read()
                    if not verdict(want, has, absent, rc, msg) and not (
                            code and verdict(want, has, [], rc, msg + code) and
                            not any(t in msg for t in absent)):
                        rc2, msg2 = run(cmd + ["--accessibility", "--regex"])
                        if verdict(want, has, absent, rc2, msg2):
                            continue
                        failed += 1
                        print("FAIL %s\n     expect: %s\n     exit %s  %s"
                              % (os.path.relpath(path, root), want, rc, msg.strip().replace("\n", "\n        ")[:700]))
    print("%d cases, %d failed" % (total, failed))
    return failed


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
