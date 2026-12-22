# tool_lsp_import.py -- pass 2 LSP probe: overlay consistency across imports,
# goto-definition against unsaved buffers, didClose clearing diagnostics.
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tool_lsp_lib import Lsp, path_to_uri

HERE = os.path.dirname(os.path.abspath(__file__))
CASES = os.path.join(HERE, "cases")
OUT = os.path.join(HERE, "out-tool")
os.makedirs(OUT, exist_ok=True)

results = []


def check(name, cond, detail=""):
    results.append(("PASS" if cond else "FAIL", name, detail))
    print(("PASS " if cond else "FAIL ") + name + ("  -- " + detail if detail else ""))


def wait_diags_after(lsp, uri_tail, idx, timeout=30, want=None):
    """Diagnostics for uri_tail arriving at message index >= idx.
    want: None = any; True = nonempty list; False = empty list."""
    end = time.time() + timeout
    seen = idx
    while time.time() < end:
        with lsp.lock:
            msgs = lsp.msgs[seen:]
        for k, m in enumerate(msgs):
            if m.get("method") != "textDocument/publishDiagnostics":
                continue
            if not m["params"]["uri"].lower().endswith(uri_tail.lower()):
                continue
            ds = m["params"]["diagnostics"]
            if want is None or (want and ds) or (want is False and not ds):
                return seen + k + 1, m["params"]
        seen += len(msgs)
        time.sleep(0.05)
    raise TimeoutError("no diagnostics for %s (want=%r)" % (uri_tail, want))


B_TEXT_OK = 'BWidget : Rectangle {\n    property int w2: 0\n}\n'
B_TEXT_BROKEN = 'BWidget : Rectangle {\n    property int w3: 0\n}\n'
B_TEXT_SHIFTED = '\n\n\n' + B_TEXT_OK
A_TEXT = 'import "b_import.dil"\n\nAScreen : Item {\n    BWidget { w2: 3 }\n}\n'


def main():
    log = open(os.path.join(OUT, "lsp_import.log"), "w", encoding="utf-8")
    a_path = os.path.join(CASES, "a_screen.dil")
    b_path = os.path.join(CASES, "b_import.dil")
    open(a_path, "w", encoding="utf-8", newline="\n").write(A_TEXT)
    open(b_path, "w", encoding="utf-8", newline="\n").write(B_TEXT_OK)

    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=HERE)
        lsp.did_open(a_path, A_TEXT)
        lsp.did_open(b_path, B_TEXT_OK)
        idx, da = wait_diags_after(lsp, "a_screen.dil", 0)
        check("A starts clean", not da["diagnostics"], repr(da["diagnostics"])[:300])

        # --- break B in the buffer only (disk still fine) --------------------
        mark = len(lsp.msgs)
        lsp.did_change_full(b_path, B_TEXT_BROKEN, 2)
        try:
            idx2, da2 = wait_diags_after(lsp, "a_screen.dil", mark, timeout=30, want=True)
            msg = da2["diagnostics"][0]["message"]
            check("A re-checked against B's unsaved buffer (w2 now unknown)",
                  "w2" in msg or "unknown" in msg.lower(), msg[:160])
        except TimeoutError as e:
            check("A re-checked against B's unsaved buffer (w2 now unknown)", False, str(e))

        # --- goto definition of BWidget from A: maps into B's buffer ---------
        # restore + shift B by three blank lines, unsaved
        mark = len(lsp.msgs)
        lsp.did_change_full(b_path, B_TEXT_SHIFTED, 3)
        d = lsp.request("textDocument/definition", {
            "textDocument": {"uri": path_to_uri(a_path)},
            "position": {"line": 3, "character": 6}})   # on 'BWidget'
        loc = d.get("result")
        ok = isinstance(loc, dict) and loc.get("uri", "").lower().endswith("b_import.dil")
        check("definition of BWidget lands in b_import.dil", ok, repr(loc)[:200])
        if ok:
            check("definition line follows the unsaved buffer (line 3, not 0)",
                  loc["range"]["start"]["line"] == 3, repr(loc["range"])[:160])

        # hover still answers while B is shifted
        h = lsp.request("textDocument/hover", {
            "textDocument": {"uri": path_to_uri(a_path)},
            "position": {"line": 3, "character": 6}})
        check("hover on BWidget answers", h.get("result") is not None, repr(h)[:160])

        # --- A must settle clean again (B's buffer is valid once more) -------
        try:
            idx3, da3 = wait_diags_after(lsp, "a_screen.dil", mark, timeout=30, want=False)
            check("A settles clean after B's buffer is fixed", True)
        except TimeoutError as e:
            check("A settles clean after B's buffer is fixed", False, str(e))

        # --- didClose B: B's diagnostics are withdrawn ------------------------
        # first break B so it HAS diagnostics
        mark = len(lsp.msgs)
        lsp.did_change_full(b_path, "BWidget : Rectangle {\n    property int : broken\n}\n", 4)
        try:
            idxb, db = wait_diags_after(lsp, "b_import.dil", mark, timeout=30, want=True)
            check("broken B gets its own diagnostics", True, repr(db["diagnostics"][0])[:160])
        except TimeoutError as e:
            check("broken B gets its own diagnostics", False, str(e))
        mark = len(lsp.msgs)
        lsp.notify("textDocument/didClose", {"textDocument": {"uri": path_to_uri(b_path)}})
        try:
            idxc, dc = wait_diags_after(lsp, "b_import.dil", mark, timeout=15, want=False)
            check("didClose withdraws B's diagnostics (empty publish)", True)
        except TimeoutError as e:
            check("didClose withdraws B's diagnostics (empty publish)", False, str(e))

        code = lsp.shutdown_exit()
        check("clean exit", code == 0, "code=%r" % code)
    finally:
        lsp.kill()
        log.close()

    fails = [r for r in results if r[0] == "FAIL"]
    print("\n%d checks, %d FAIL" % (len(results), len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
