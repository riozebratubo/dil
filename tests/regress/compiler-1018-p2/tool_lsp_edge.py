# tool_lsp_edge.py -- pass 2 LSP probe: lifecycle, malformed input, edge
# positions, completion in unterminated constructs.
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tool_lsp_lib import Lsp, path_to_uri

HERE = os.path.dirname(os.path.abspath(__file__))
CASES = os.path.join(HERE, "cases")
OUT = os.path.join(HERE, "out-tool")
os.makedirs(OUT, exist_ok=True)
os.makedirs(CASES, exist_ok=True)

results = []


def check(name, cond, detail=""):
    results.append(("PASS" if cond else "FAIL", name, detail))
    print(("PASS " if cond else "FAIL ") + name + ("  -- " + detail if detail else ""))


def main():
    log = open(os.path.join(OUT, "lsp_edge.log"), "w", encoding="utf-8")

    # --- 1. exit without shutdown -> code 1 --------------------------------
    lsp = Lsp(log=log)
    lsp.initialize(root=HERE)
    lsp.notify("exit")
    code = lsp.finish(timeout=10)
    check("exit without shutdown exits with code 1", code == 1, "code=%r" % code)
    lsp.kill()

    # --- 2. EOF on stdin without exit -> clean stop, no hang ---------------
    lsp = Lsp(log=log)
    lsp.initialize(root=HERE)
    code = lsp.finish(timeout=10)  # closes stdin
    check("EOF without exit stops the server (code 1)", code == 1, "code=%r" % code)
    lsp.kill()

    # --- 3. malformed JSON, unknown methods, then still answers ------------
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=HERE)
        lsp.send_raw(b'{"jsonrpc":"2.0", this is not json')         # malformed body
        lsp.send_raw(b'')                                            # empty body
        lsp.notify("some/unknownNotification", {"a": 1})             # must be ignored
        r = lsp.request("some/unknownRequest", {"a": 1})
        err = r.get("error", {})
        check("unknown request answered with -32601", err.get("code") == -32601, repr(r)[:200])

        # the server must still be alive and answering
        path = os.path.join(CASES, "edge.dil")
        text = "EdgeProbe : Item {\n    property int a: 1\n}\n"
        open(path, "w", encoding="utf-8", newline="\n").write(text)
        lsp.did_open(path, text)
        h = lsp.request("textDocument/hover", {
            "textDocument": {"uri": path_to_uri(path)},
            "position": {"line": 1, "character": 17}})
        check("server alive after malformed JSON (hover answers)", "result" in h, repr(h)[:200])

        # --- 4. out-of-range positions --------------------------------------
        for (ln, ch, what) in [(999, 0, "line past end"), (1, 9999, "character past line end"),
                               (-5, -5, "negative position"), (2, 0, "last line"),
                               (3, 0, "line == line count"),
                               # Past int's range: a cast of these to int was
                               # undefined (review 2026-11-03c); now clamped.
                               (1e20, 1e20, "a position past int"), (-1e20, -1e20, "a position below int")]:
            r = lsp.request("textDocument/completion", {
                "textDocument": {"uri": path_to_uri(path)},
                "position": {"line": ln, "character": ch}})
            check("completion at %s answers" % what, "result" in r or "error" in r, repr(r)[:120])

        # hover at very end of file
        r = lsp.request("textDocument/hover", {
            "textDocument": {"uri": path_to_uri(path)},
            "position": {"line": 2, "character": 1}})
        check("hover at closing brace answers", "result" in r, repr(r)[:120])

        # --- 5. completion inside unterminated constructs --------------------
        p2 = os.path.join(CASES, "unterminated.dil")
        t2 = ('UnterminatedProbe : Item {\n'
              '    property string a: "no end here\n'        # unterminated string
              '    /* block comment with no end\n'
              '    property string b: `template {hole\n')    # unterminated template + hole
        open(p2, "w", encoding="utf-8", newline="\n").write(t2)
        lsp.did_open(p2, t2)
        for (ln, ch, what) in [(1, 30, "unterminated string"),
                               (2, 20, "unterminated block comment"),
                               (3, 38, "unterminated template hole"),
                               (3, 25, "unterminated template body")]:
            r = lsp.request("textDocument/completion", {
                "textDocument": {"uri": path_to_uri(p2)},
                "position": {"line": ln, "character": ch}})
            check("completion in %s answers" % what, "result" in r or "error" in r, repr(r)[:120])
        r = lsp.request("textDocument/documentSymbol", {
            "textDocument": {"uri": path_to_uri(p2)}})
        check("documentSymbol on unterminated file answers", "result" in r or "error" in r,
              repr(r)[:120])

        # --- 6. didChange for a never-opened doc; didClose twice -------------
        ghost = os.path.join(CASES, "ghost.dil")
        lsp.notify("textDocument/didChange", {
            "textDocument": {"uri": path_to_uri(ghost), "version": 2},
            "contentChanges": [{"text": "x"}]})
        lsp.notify("textDocument/didClose", {"textDocument": {"uri": path_to_uri(ghost)}})
        lsp.notify("textDocument/didClose", {"textDocument": {"uri": path_to_uri(ghost)}})

        # --- 7. request after shutdown ---------------------------------------
        lsp.request("shutdown")
        r = lsp.request("textDocument/hover", {
            "textDocument": {"uri": path_to_uri(path)},
            "position": {"line": 0, "character": 2}})
        check("request after shutdown still answered (no crash)",
              "result" in r or "error" in r, repr(r)[:120])
        lsp.notify("exit")
        code = lsp.finish(timeout=10)
        check("shutdown+exit after all that exits 0", code == 0, "code=%r" % code)
    finally:
        lsp.kill()

    # --- 8. incremental-style didChange (range given) ------------------------
    # The server advertises full sync; a client that sends a range+text change
    # anyway must not corrupt the buffer silently in a way that crashes.
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=HERE)
        path = os.path.join(CASES, "edge.dil")
        text = open(path, "r", encoding="utf-8").read()
        lsp.did_open(path, text)
        lsp.notify("textDocument/didChange", {
            "textDocument": {"uri": path_to_uri(path), "version": 2},
            "contentChanges": [{"range": {"start": {"line": 0, "character": 0},
                                          "end": {"line": 0, "character": 1}},
                                "text": "Z"}]})
        h = lsp.request("textDocument/hover", {
            "textDocument": {"uri": path_to_uri(path)},
            "position": {"line": 0, "character": 2}})
        check("server survives a range-shaped didChange", "result" in h, repr(h)[:160])
        code = lsp.shutdown_exit()
        check("clean exit after range-shaped change", code == 0, "code=%r" % code)
    finally:
        lsp.kill()

    # --- 9. type names after a function's `->` (review 2026-11-07) ----------
    # The check compared four characters with "->", so it never matched and a
    # return type got the statement keywords instead.
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=HERE)
        p9 = os.path.join(CASES, "ret_type.dil")
        t9 = "RetTypeProbe : Item {\n    function f(a: int) -> \n}\n"
        open(p9, "w", encoding="utf-8", newline="\n").write(t9)
        lsp.did_open(p9, t9)
        r = lsp.request("textDocument/completion", {
            "textDocument": {"uri": path_to_uri(p9)},
            "position": {"line": 1, "character": 26}})
        labels = {i["label"]: i["kind"] for i in r.get("result", {}).get("items", [])}
        check("completion after `->` offers the type names", labels.get("real") == 25 and labels.get("int") == 25,
              repr(sorted(labels))[:160])
        lsp.shutdown_exit()
    finally:
        lsp.kill()

    log.close()
    fails = [r for r in results if r[0] == "FAIL"]
    print("\n%d checks, %d FAIL" % (len(results), len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
