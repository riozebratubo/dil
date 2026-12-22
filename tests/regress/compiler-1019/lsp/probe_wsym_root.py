# probe_wsym_root.py -- workspace/symbol with the workspace root at the
# repository root and at each top-level directory. scan_dil_files()
# (dil_lsp.cpp:3747) names entries with path::filename().string(), which on
# Windows throws for a name with a character outside the ANSI code page; the
# exception leaves on_workspace_symbol() before any file is read and every
# request answers -32603. Also lists the names under the root that have such
# characters (same skip rules as the scan).
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import (OUT, ROOT, Lsp, check, note, summary)

SKIP = {"build", "out", ".git", "node_modules", "third_party", "target"}


def non_ascii_names(root, depth=0, out=None):
    out = [] if out is None else out
    if depth > 8:
        return out
    try:
        ents = list(os.scandir(root))
    except Exception:
        return out
    for e in ents:
        if e.is_dir(follow_symlinks=False):
            if e.name in SKIP or e.name.startswith("."):
                continue
            if any(ord(c) > 127 for c in e.name):
                out.append(e.path)
            non_ascii_names(e.path, depth + 1, out)
        elif any(ord(c) > 127 for c in e.name):
            out.append(e.path)
    return out


def main():
    names = non_ascii_names(ROOT)
    note("non-ASCII names the scan visits under the repo root: %d, e.g. %r" % (len(names), [os.path.relpath(n, ROOT) for n in names[:4]]))
    log = open(os.path.join(OUT, "wsym_root.log"), "w", encoding="utf-8")
    results = {}
    for sub in ("", "converted", "dil", "tools", "apps", "samples"):
        root = os.path.join(ROOT, sub) if sub else ROOT
        lsp = Lsp(log=log)
        try:
            lsp.initialize(root=root)
            t0 = time.time()
            r = lsp.request("workspace/symbol", {"query": "Button"}, timeout=120)
            dt = time.time() - t0
            if "error" in r:
                results[sub or "<repo>"] = ("error", r["error"].get("message", "")[:120], dt)
            else:
                results[sub or "<repo>"] = ("ok", len(r.get("result") or []), dt)
            print("  root %-10s -> %r" % (sub or "<repo>", results[sub or "<repo>"]))
            lsp.shutdown_exit()
        finally:
            lsp.kill()
    log.close()
    check("wsym: the repository root answers (it errors: -32603 'No mapping for the Unicode character...')",
          results["<repo>"][0] == "ok", results["<repo>"])
    check("wsym: a root without non-ASCII names (converted/) answers with results",
          results["converted"][0] == "ok" and results["converted"][1] > 0, results["converted"])
    # Fix round 2026-10-20 (L-1): tools/ holds the non-ASCII names and must answer too.
    check("wsym: tools/ (holds the non-ASCII names) answers as well",
          results["tools"][0] == "ok", results["tools"])
    for sub in ("dil", "apps", "samples"):
        check("wsym: %s/ answers" % sub, results[sub][0] == "ok", results[sub])
    return summary("wsym_root")


if __name__ == "__main__":
    sys.exit(main())
