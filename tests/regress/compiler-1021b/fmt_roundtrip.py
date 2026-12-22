"""1021b review: `dilc --format` over every .dil/.req/.qry in the repo.

For each file: format it (stdout), format that again (stdin), and report
  - FAIL  dilc --format exited non-zero or printed an error,
  - IDEM  the second pass changed the first pass's output (not idempotent),
  - TEXT  something other than whitespace changed (the self-check should stop that),
  - EOL   the line count or line endings changed.
Files are only read; nothing is written.

    python tests/regress/compiler-1021b/fmt_roundtrip.py [dilc]
"""
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
DILC = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build", "dilc", "bin", "dilc.exe")
SKIP = ("build", ".git", "node_modules", "original", "third_party", "chats")


def files():
    for top in ("dil", "apps", "samples", "tools"):
        for d, dirs, fs in os.walk(os.path.join(ROOT, top)):
            dirs[:] = [x for x in dirs if x not in SKIP]
            for f in fs:
                if f.endswith((".dil", ".req", ".qry")):
                    yield os.path.join(d, f)


def fmt(data, path=None):
    args = [DILC, "--format"] + ([path] if path else [])
    p = subprocess.run(args, input=None if path else data, capture_output=True)
    return p.returncode, p.stdout, p.stderr.decode("utf-8", "replace")


def main():
    counts = {"ok": 0}
    for path in files():
        rel = os.path.relpath(path, ROOT)
        src = open(path, "rb").read()
        code, once, err = fmt(None, path)
        if code != 0 or err.strip():
            counts["FAIL"] = counts.get("FAIL", 0) + 1
            print("FAIL ", rel, "|", err.strip().splitlines()[0] if err.strip() else "exit %d" % code)
            continue
        code2, twice, err2 = fmt(once)
        bad = []
        if code2 != 0 or err2.strip():
            bad.append("FAIL2 " + (err2.strip().splitlines()[0] if err2.strip() else "exit %d" % code2))
        elif twice != once:
            bad.append("IDEM")
        if re.sub(rb"\s+", b"", src) != re.sub(rb"\s+", b"", once):
            bad.append("TEXT")
        if src.count(b"\n") != once.count(b"\n") or src.count(b"\r\n") != once.count(b"\r\n"):
            bad.append("EOL")
        if bad:
            for b in bad:
                counts[b.split()[0]] = counts.get(b.split()[0], 0) + 1
            print(" ".join(bad), rel)
        else:
            counts["ok"] += 1
    print(counts)


if __name__ == "__main__":
    main()
