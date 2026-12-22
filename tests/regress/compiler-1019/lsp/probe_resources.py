# probe_resources.py -- a long session's resource use: workspace/symbol over
# the whole repository root (scan_dil_files + parsed_ cache, dil_lsp.cpp
# ~3640-3760), memory after repeated requests, open/close churn, a burst of
# didChange notifications (debounce), and a few hostile sizes (very deep JSON
# on the 256 MB main stack, a very long header line).
import json
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import (DILC, OUT, ROOT, Lsp, check, mem_mb, note, path_to_uri, quiet, read, summary, write)

RS = os.path.join(OUT, "resources")
os.makedirs(RS, exist_ok=True)


def wsym_session(env, label, n):
    log = open(os.path.join(OUT, "resources_wsym_%s.log" % label), "w", encoding="utf-8")
    lsp = Lsp(log=log, env=env)
    try:
        lsp.initialize(root=ROOT)
        m0 = mem_mb(lsp.p.pid)
        times = []
        counts = []
        for k in range(n):
            t0 = time.time()
            r = lsp.request("workspace/symbol", {"query": "zz"}, timeout=120)
            times.append(time.time() - t0)
            counts.append(len(r.get("result") or []))
        m1 = mem_mb(lsp.p.pid)
        print("  wsym over repo root (%s): times %s, results %s, mem %.0f -> %.0f MB private" % (
            label, " ".join("%.2f" % t for t in times), counts, m0[1], m1[1]))
        code = lsp.shutdown_exit(timeout=30)
        return times, m0, m1, code
    finally:
        lsp.kill()
        log.close()


def main():
    # 1. The directory scan alone: a 1 ms parse budget leaves the scan's own cost.
    times, m0, m1, code = wsym_session({"DILC_LSP_WSYM_BUDGET_MS": "1"}, "scan_only", 4)
    note("scan-only wsym (1 ms budget): %.2fs per request over the repo root" % (sum(times) / len(times)))
    check("wsym: the directory scan of the repo root alone stays under 1 s per request", max(times) < 1.0,
          "%.2fs max" % max(times))
    # 2. The default budget, repeated: memory held by parsed_ after the whole tree is parsed.
    times, m0, m1, code = wsym_session(None, "default", 12)
    check("wsym: each request answers within the 2 s budget (+ scan)", max(times) < 3.5, "%.2fs max" % max(times))
    note("wsym default budget x12: private bytes %.0f MB -> %.0f MB (parsed_ holds every AST + text it saw)" % (m0[1], m1[1]))
    check("wsym: twelve requests over ~2900 files keep the server under 600 MB", m1[1] < 600, "%.0f MB" % m1[1])
    check("wsym: clean exit after the scans", code == 0, code)

    # 3. Open/close churn and many distinct files.
    log = open(os.path.join(OUT, "resources_churn.log"), "w", encoding="utf-8")
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=RS)
        base = mem_mb(lsp.p.pid)
        small = os.path.join(RS, "small.dil")
        t = "Small : Item {\n    property int a: 1\n    Text { text: \"{a}\" }\n}\n"
        write(small, t)
        t0 = time.time()
        for k in range(60):
            m = lsp.mark()
            lsp.did_open(small, t, version=k + 1)
            lsp.diags_for("small.dil", timeout=60, since=m)
            lsp.notify("textDocument/didClose", {"textDocument": {"uri": path_to_uri(small)}})
            lsp.diags_for("small.dil", timeout=60, since=m + 1)
        dt = time.time() - t0
        after = mem_mb(lsp.p.pid)
        print("  60 open/check/close cycles: %.1fs (%.2fs each), private %.0f -> %.0f MB" % (dt, dt / 60, base[1], after[1]))
        note("open/close churn: %.2fs per cycle (one --check child each)" % (dt / 60))
        check("churn: 60 open/close cycles grow private bytes by less than 20 MB", after[1] - base[1] < 20,
              "%.0f -> %.0f MB" % (base[1], after[1]))

        # Many distinct files open at once (an editor restoring tabs): symbols + checks.
        paths = []
        for k in range(40):
            pth = os.path.join(RS, "many", "f%02d.dil" % k)
            tx = "F%02d : Item {\n    property int v: %d\n    Text { text: \"{v}\" }\n}\n" % (k, k)
            write(pth, tx)
            paths.append((pth, tx))
        t0 = time.time()
        m = lsp.mark()
        for pth, tx in paths:
            lsp.did_open(pth, tx)
        for pth, tx in paths:
            lsp.diags_for(os.path.basename(pth), timeout=300, since=m)
        dt = time.time() - t0
        print("  40 files opened at once: all diagnostics after %.1fs (%.2fs per file)" % (dt, dt / 40))
        note("40 tabs restored: %.1fs until the last file has diagnostics" % dt)
        # A burst of 200 didChange on one of them: how many checks actually run?
        m = lsp.mark()
        pth, tx = paths[0]
        for k in range(200):
            lsp.did_change_full(pth, tx + "\n" * (k % 3), 100 + k)
        n, dt = quiet(lsp, 6.0, 600)
        with lsp.lock:
            pubs = [x for x in lsp.msgs[m:] if x.get("method") == "textDocument/publishDiagnostics"]
        per_file = {}
        for x in pubs:
            u = x["params"]["uri"].rsplit("/", 1)[-1]
            per_file[u] = per_file.get(u, 0) + 1
        print("  200 rapid didChange on f00.dil with 40 open: %d publishes over %.1fs; f00 published %d times; files touched %d" % (
            len(pubs), dt - 6.0, per_file.get("f00.dil", 0), len(per_file)))
        note("burst of 200 edits: worker busy %.1fs, %d publishes, %d files re-checked (schedule_others)" % (
            dt - 6.0, len(pubs), len(per_file)))
        # Every check republishes every file, so "times f00 was published" is the
        # number of checks that ran: one per open tab means the 200 edits collapsed
        # into one check of f00 (plus schedule_others' one per other tab).
        check("burst: the debounce collapses 200 edits into one check per open tab (%d), not one per edit" % len(paths),
              per_file.get("f00.dil", 0) <= len(paths) + 2, per_file.get("f00.dil", 0))
        check("burst: one file's edits do not keep the worker busy for more than 30 s with 40 tabs open",
              dt - 6.0 < 30, "%.1fs" % (dt - 6.0))
        after2 = mem_mb(lsp.p.pid)
        note("after 40 tabs + burst: private %.0f MB" % after2[1])
        code = lsp.shutdown_exit(timeout=60)
        check("churn: clean exit", code == 0, code)
    finally:
        lsp.kill()
        log.close()

    # 4. Hostile sizes on a raw pipe: 3,000,000-deep JSON (256 MB stack) and a 50 MB header line.
    for depth in (1000000, 3000000):
        p = subprocess.Popen([DILC, "--lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        body = b'{"jsonrpc":"2.0","id":1,"method":"x","params":' + b"[" * depth + b"]" * depth + b"}"
        p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        p.stdin.flush()
        t0 = time.time()
        # A stack overflow may take WER a few seconds to finish off; wait, then
        # see whether the server still answers anything.
        while time.time() - t0 < 20 and p.poll() is None:
            time.sleep(0.2)
        code = p.poll()
        answered = False
        if code is None:
            try:
                sd = b'{"jsonrpc":"2.0","id":2,"method":"shutdown"}'
                p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(sd) + sd)
                p.stdin.flush()
                import threading
                got = {}

                def rd():
                    got["h"] = p.stdout.read(20)
                th = threading.Thread(target=rd, daemon=True)
                th.start()
                th.join(5)
                answered = bool(got.get("h"))
            except Exception:
                pass
        note("JSON nesting %d deep: exit %r (0x%08x) after %.1fs, answered=%r" % (
            depth, code, (code or 0) & 0xffffffff, time.time() - t0, answered))
        check("hostile: %d-deep JSON does not crash the server (stack)" % depth, code is None and answered,
              "exit %r answered=%r" % (code, answered))
        p.kill()
    return summary("resources")


if __name__ == "__main__":
    sys.exit(main())
