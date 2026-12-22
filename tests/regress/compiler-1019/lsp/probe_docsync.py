# probe_docsync.py -- document synchronisation in `dilc --lsp` (dil_lsp.cpp
# open_doc ~3760, didChange ~3900, parsed() ~2015): several range changes in
# one notification, a re-open without a close, version-less changes and the
# parse cache keyed on the version, CRLF texts, no final newline, a change
# beyond the end, and a change for a file that was never opened.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import (OUT, Lsp, check, find_pos, note, path_to_uri, summary, write)

DS = os.path.join(OUT, "docsync")
os.makedirs(DS, exist_ok=True)


def fmt_text(lsp, path):
    """The buffer as the formatter sees it (the text is written unformatted so
    the whole-document edit always comes back)."""
    f = lsp.request("textDocument/formatting", {"textDocument": {"uri": path_to_uri(path)},
                                                "options": {"tabSize": 4, "insertSpaces": True}})
    e = f.get("result") or []
    return e[0]["newText"] if e else None


def symbols(lsp, path):
    r = lsp.request("textDocument/documentSymbol", {"textDocument": {"uri": path_to_uri(path)}})
    out = []
    for s in r.get("result") or []:
        out.append(s.get("name"))
        for c in s.get("children") or []:
            out.append(s.get("name") + "." + c.get("name"))
    return out


def main():
    log = open(os.path.join(OUT, "docsync.log"), "w", encoding="utf-8")
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=DS)

        # --- several range changes in ONE notification, each against the text
        #     the previous one produced (LSP semantics) --------------------------
        p = os.path.join(DS, "multi.dil")
        t = "Multi : Item {\nproperty int a:1\nproperty int b:2\n}\n"
        write(p, t)
        lsp.did_open(p, t)
        # change 1: "a:1" -> "alpha:10" ; change 2 (positions in the NEW text): "b:2" -> "beta:20"
        l1, c1 = find_pos(t, "a:1")
        t_after1 = t.replace("a:1", "alpha:10")
        l2, c2 = find_pos(t_after1, "b:2")
        lsp.notify("textDocument/didChange", {
            "textDocument": {"uri": path_to_uri(p), "version": 2},
            "contentChanges": [
                {"range": {"start": {"line": l1, "character": c1}, "end": {"line": l1, "character": c1 + 3}},
                 "text": "alpha:10"},
                {"range": {"start": {"line": l2, "character": c2}, "end": {"line": l2, "character": c2 + 3}},
                 "text": "beta:20"}]})
        got = fmt_text(lsp, p) or ""
        check("docsync: two range changes in one notification apply in order",
              "alpha: 10" in got and "beta: 20" in got, repr(got)[:120])

        # --- a range change past the end of the document (clamped, no crash) ---
        lsp.notify("textDocument/didChange", {
            "textDocument": {"uri": path_to_uri(p), "version": 3},
            "contentChanges": [{"range": {"start": {"line": 99, "character": 5}, "end": {"line": 120, "character": 0}},
                                "text": "// tail\n"}]})
        got = fmt_text(lsp, p) or ""
        check("docsync: a range beyond the end appends (clamped) and the server lives",
              got.rstrip().endswith("// tail"), repr(got)[-60:])

        # --- didChange for a file never opened: ignored --------------------------
        q = os.path.join(DS, "never_opened.dil")
        lsp.notify("textDocument/didChange", {"textDocument": {"uri": path_to_uri(q), "version": 1},
                                              "contentChanges": [{"text": "X : Item { }\n"}]})
        r = lsp.request("textDocument/documentSymbol", {"textDocument": {"uri": path_to_uri(q)}})
        check("docsync: didChange on a never-opened file is ignored; documentSymbol reads the disk (none) -> []",
              (r.get("result") or []) == [], r.get("result"))

        # --- re-open without close, same version, different text ----------------
        p2 = os.path.join(DS, "reopen.dil")
        ta = "Reopen : Item {\n    property int alpha: 1\n}\n"
        tb = "Reopen : Item {\n    property int beta: 2\n}\n"
        write(p2, ta)
        lsp.did_open(p2, ta, version=1)
        s1 = symbols(lsp, p2)
        lsp.did_open(p2, tb, version=1)   # the same version number, new text, no didClose
        s2 = symbols(lsp, p2)
        check("docsync: re-open (no didClose) with the same version shows the NEW text's symbols",
              "Reopen.beta" in s2 and "Reopen.alpha" not in s2, (s1, s2))

        # --- version-less didChange twice: the parse cache keys on version ------
        p3 = os.path.join(DS, "noversion.dil")
        t0 = "NoVer : Item {\n    property int one: 1\n}\n"
        write(p3, t0)
        lsp.did_open(p3, t0, version=1)
        symbols(lsp, p3)
        lsp.notify("textDocument/didChange", {"textDocument": {"uri": path_to_uri(p3)},
                                              "contentChanges": [{"text": "NoVer : Item {\n    property int two: 2\n}\n"}]})
        sa = symbols(lsp, p3)
        lsp.notify("textDocument/didChange", {"textDocument": {"uri": path_to_uri(p3)},
                                              "contentChanges": [{"text": "NoVer : Item {\n    property int three: 3\n}\n"}]})
        sb = symbols(lsp, p3)
        check("docsync: a second version-less didChange still re-parses (stamp 0 == 0 would serve stale symbols)",
              "NoVer.three" in sb, (sa, sb))
        note("spec requires `version` on didChange; this is a robustness note, not a client-visible bug")

        # --- the same version sent twice with different text (a buggy client) ----
        lsp.notify("textDocument/didChange", {"textDocument": {"uri": path_to_uri(p3), "version": 7},
                                              "contentChanges": [{"text": "NoVer : Item {\n    property int seven: 7\n}\n"}]})
        symbols(lsp, p3)
        lsp.notify("textDocument/didChange", {"textDocument": {"uri": path_to_uri(p3), "version": 7},
                                              "contentChanges": [{"text": "NoVer : Item {\n    property int eight: 8\n}\n"}]})
        sc = symbols(lsp, p3)
        check("docsync: same version number twice -> symbols follow the text (or are stale: note)",
              "NoVer.eight" in sc, sc)

        # --- CRLF document: diagnostic line/char, completion position -----------
        p4 = os.path.join(DS, "crlf.dil")
        t4 = "Crlf : Item {\r\n    property int a: 1\r\n    property int b: nosuch\r\n    Text { text: \"x\" }\r\n}\r\n"
        write(p4, t4)
        lsp.did_open(p4, t4)
        d = lsp.diags_for("crlf.dil", timeout=30)["diagnostics"]
        pos = [(x["range"]["start"]["line"], x["range"]["start"]["character"], x["range"]["end"]["line"],
                x["range"]["end"]["character"]) for x in d]
        check("docsync: CRLF text -> diagnostic at line 2, char 20..26 (no \\r counted, range on one line)",
              (2, 20, 2, 26) in pos, pos)
        c = lsp.request("textDocument/completion", {"textDocument": {"uri": path_to_uri(p4)},
                                                    "position": {"line": 1, "character": 21}})
        items = [i.get("label") for i in (c.get("result") or {}).get("items", [])]
        check("docsync: completion at the end of a CRLF line answers (expression place)",
              "Math" in items, len(items))
        # The formatter on a CRLF buffer: keeps CRLF (or refuses); must not corrupt.
        f4 = fmt_text(lsp, p4)
        check("docsync: formatting a CRLF buffer keeps CRLF line ends", f4 is None or ("\r\n" in f4 and "\n\n" not in f4.replace("\r\n", "")),
              repr(f4)[:80])

        # --- no final newline, error on the last line ---------------------------
        p5 = os.path.join(DS, "nonl.dil")
        t5 = "NoNl : Item {\n    property int b: nosuch }"
        write(p5, t5)
        lsp.did_open(p5, t5)
        d = lsp.diags_for("nonl.dil", timeout=30)["diagnostics"]
        pos = [(x["range"]["start"]["line"], x["range"]["start"]["character"]) for x in d]
        check("docsync: no final newline -> diagnostic on the last line at the right column", (1, 20) in pos, pos)

        # --- tabs: one UTF-16 unit each ----------------------------------------
        p6 = os.path.join(DS, "tabs.dil")
        t6 = "Tabs : Item {\n\t\tproperty int b: nosuch\n}\n"
        write(p6, t6)
        lsp.did_open(p6, t6)
        d = lsp.diags_for("tabs.dil", timeout=30)["diagnostics"]
        pos = [(x["range"]["start"]["line"], x["range"]["start"]["character"]) for x in d]
        check("docsync: tabs count one unit each (char 18)", (1, 18) in pos, pos)

        # --- didClose clears the file's diagnostics ------------------------------
        # Fix round 2026-10-20: `since` -- without it this read the FIRST
        # publish for tabs.dil (the one with the error), not the one didClose sent.
        m = lsp.mark()
        lsp.notify("textDocument/didClose", {"textDocument": {"uri": path_to_uri(p6)}})
        d = lsp.diags_for("tabs.dil", timeout=10, since=m)["diagnostics"]
        check("docsync: didClose publishes an empty list for the closed file", d == [], d)

        code = lsp.shutdown_exit()
        check("docsync: clean exit", code == 0, code)
    finally:
        lsp.kill()
        log.close()
    return summary("docsync")


if __name__ == "__main__":
    sys.exit(main())
