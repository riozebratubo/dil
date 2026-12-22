# tool_lsp_fmt_eol.py -- pass 2 LSP probe: formatting with CRLF, mixed EOLs,
# lone CR (the formatter must refuse as a clean no-op), and .req/.qry/.nav docs.
import os
import sys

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


def fmt(lsp, path, text):
    lsp.did_open(path, text)
    r = lsp.request("textDocument/formatting", {
        "textDocument": {"uri": path_to_uri(path)},
        "options": {"tabSize": 4, "insertSpaces": True}})
    return r.get("result")


def main():
    log = open(os.path.join(OUT, "lsp_fmt_eol.log"), "w", encoding="utf-8")
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=HERE)

        # --- CRLF document: reformats and keeps CRLF --------------------------
        p = os.path.join(CASES, "fmt_crlf.dil")
        t = "CrlfProbe : Item {\r\nproperty int a:1\r\n}\r\n"
        open(p, "w", encoding="utf-8", newline="").write(t)
        e = fmt(lsp, p, t)
        ok = isinstance(e, list) and len(e) == 1
        check("CRLF doc: formatting answers one edit", ok, repr(e)[:200])
        if ok:
            nt = e[0]["newText"]
            check("CRLF doc: newText keeps CRLF endings",
                  "\r\n" in nt and nt.count("\r\n") == nt.count("\n"), repr(nt)[:200])
            check("CRLF doc: property got indented", "    property int a: 1" in nt, repr(nt)[:200])

        # --- mixed EOLs: refusal must be a clean no-op (no edits) -------------
        p = os.path.join(CASES, "fmt_mixed.dil")
        t = "MixedProbe : Item {\r\nproperty int a:1\n}\r\n"
        open(p, "w", encoding="utf-8", newline="").write(t)
        e = fmt(lsp, p, t)
        check("mixed EOLs: no edits (clean refusal)", e == [], repr(e)[:200])

        # --- lone CR inside a string: refusal, no edits ------------------------
        p = os.path.join(CASES, "fmt_lonecr.dil")
        t = 'LoneCrProbe : Item {\n    property string s: "a\rb"\n}\n'
        open(p, "w", encoding="utf-8", newline="").write(t)
        e = fmt(lsp, p, t)
        check("lone CR in string: no edits (clean refusal)", e == [], repr(e)[:200])

        # --- a file that does not lex: no edits --------------------------------
        p = os.path.join(CASES, "fmt_broken.dil")
        t = 'BrokenProbe : Item {\n    property string s: "unterminated\n}\n'
        open(p, "w", encoding="utf-8", newline="").write(t)
        e = fmt(lsp, p, t)
        check("unlexable doc: no edits", e == [], repr(e)[:200])

        # --- .req / .qry / .nav documents --------------------------------------
        p = os.path.join(CASES, "fmt_probe.req")
        t = 'Api {\nid: api\nbase: "https://example.com"\n}\n'
        e = fmt(lsp, p, t)
        ok = isinstance(e, list) and len(e) == 1 and "    id: api" in e[0]["newText"]
        check(".req doc formats", ok, repr(e)[:200])

        p = os.path.join(CASES, "fmt_probe.qry")
        t = 'Database Main {\nversions: 1\nMigration { version: 1\nsql: "CREATE TABLE t(a INTEGER)" }\n}\n'
        e = fmt(lsp, p, t)
        ok = isinstance(e, list) and len(e) == 1
        check(".qry doc formats (answers an edit)", ok, repr(e)[:260])

        p = os.path.join(CASES, "fmt_probe.nav")
        t = 'routes Nav {\nhome: "Home"\n}\n'
        e = fmt(lsp, p, t)
        ok = isinstance(e, list)
        check(".nav doc formatting answers", ok, repr(e)[:200])

        # --- an already-formatted doc: zero edits ------------------------------
        p = os.path.join(CASES, "fmt_already.dil")
        t = "AlreadyProbe : Item {\n    property int a: 1\n}\n"
        e = fmt(lsp, p, t)
        check("already formatted: no edits", e == [], repr(e)[:200])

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
