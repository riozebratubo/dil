# tool_lsp_basic.py -- pass 2 LSP probe: diagnostics UTF-16 columns, hover,
# completion, formatting, shutdown/exit code.
# Run: python tool_lsp_basic.py   (from this directory)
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


def main():
    log = open(os.path.join(OUT, "lsp_basic.log"), "w", encoding="utf-8")
    lsp = Lsp(log=log)
    try:
        init = lsp.initialize(root=HERE)
        caps = init.get("result", {}).get("capabilities", {})
        check("initialize responds with capabilities", "textDocumentSync" in caps)

        # --- UTF-16 diagnostics columns ------------------------------------
        path = os.path.join(CASES, "utf16.dil")
        text = open(path, "rb").read().decode("utf-8")
        lsp.did_open(path, text)
        diags = lsp.diags_for("utf16.dil")
        ds = diags["diagnostics"]
        check("utf16: one diagnostic", len(ds) == 1, repr(ds)[:300])
        if ds:
            st = ds[0]["range"]["start"]
            en = ds[0]["range"]["end"]
            # 'nosuchthing' starts at UTF-16 unit 32 on line 2 (0-based), ends at 43.
            check("utf16: diagnostic line is 2", st["line"] == 2, str(st))
            check("utf16: start character is 32 (UTF-16 units, not byte col 36)",
                  st["character"] == 32, str(st))
            check("utf16: end character is 43 (token end)",
                  en["line"] == 2 and en["character"] == 43, str(en))

        # --- hover over a name after the emoji ------------------------------
        # hover over 's' property name: line 2, char 20 (0-based)
        h = lsp.request("textDocument/hover", {
            "textDocument": {"uri": path_to_uri(path)},
            "position": {"line": 2, "character": 20}})
        check("hover after emoji answers", "result" in h, repr(h)[:200])

        # --- completion ------------------------------------------------------
        # at end of 'nosuchthing' -> expression completion; must answer, not crash
        c = lsp.request("textDocument/completion", {
            "textDocument": {"uri": path_to_uri(path)},
            "position": {"line": 2, "character": 43}})
        items = (c.get("result") or {}).get("items", [])
        check("completion answers with items", len(items) > 0, "%d items" % len(items))

        # completion textEdit range in UTF-16 units, with an emoji string
        # earlier on the same line: `    property string e: "E" + Ma`
        p2 = os.path.join(CASES, "complete_emoji.dil")
        t2 = 'CompleteProbe : Item {\n    property string e: "\U0001F642" + Ma\n}\n'
        open(p2, "w", encoding="utf-8", newline="\n").write(t2)
        lsp.did_open(p2, t2)
        # utf16 on line 1: 4sp + 'property string e: ' (19) + '"' + emoji(2) +
        # '"' + ' + ' (3) = 30 -> 'M' at unit 30, cursor after 'a' = 32.
        c2 = lsp.request("textDocument/completion", {
            "textDocument": {"uri": path_to_uri(p2)},
            "position": {"line": 1, "character": 32}})
        items2 = (c2.get("result") or {}).get("items", [])
        math = [i for i in items2 if i.get("label") == "Math"]
        check("completion after emoji string offers Math", len(math) == 1,
              "%d items" % len(items2))
        if math:
            r = math[0]["textEdit"]["range"]
            check("completion textEdit replaces 'Ma' at UTF-16 cols 30..32",
                  r["start"]["character"] == 30 and r["end"]["character"] == 32, str(r))

        # member place on a clean line offers element kinds + members
        p2b = os.path.join(CASES, "complete_member.dil")
        t2b = 'MemberProbe : Item {\n    Re\n}\n'
        open(p2b, "w", encoding="utf-8", newline="\n").write(t2b)
        lsp.did_open(p2b, t2b)
        c2b = lsp.request("textDocument/completion", {
            "textDocument": {"uri": path_to_uri(p2b)},
            "position": {"line": 1, "character": 6}})
        items2b = (c2b.get("result") or {}).get("items", [])
        check("member place offers Rectangle",
              any(i.get("label") == "Rectangle" for i in items2b), "%d items" % len(items2b))

        # --- formatting (clean .dil, via overlay text) -----------------------
        p3 = os.path.join(CASES, "fmt_lsp.dil")
        t3 = "FmtProbe : Item {\nproperty int a:1\n}\n"
        open(p3, "w", encoding="utf-8", newline="\n").write(t3)
        lsp.did_open(p3, t3)
        f = lsp.request("textDocument/formatting", {
            "textDocument": {"uri": path_to_uri(p3)},
            "options": {"tabSize": 4, "insertSpaces": True}})
        edits = f.get("result")
        check("formatting returns one whole-document edit", isinstance(edits, list) and len(edits) == 1,
              repr(edits)[:200])
        if edits:
            check("formatting edit indents the property",
                  "    property int a: 1" in edits[0]["newText"], repr(edits[0]["newText"])[:200])
            rng = edits[0]["range"]
            check("formatting edit covers whole doc", rng["start"] == {"line": 0, "character": 0},
                  str(rng))

        # --- formatting honours the unsaved buffer, not the disk -------------
        lsp.did_change_full(p3, "FmtProbe : Item {\nproperty int b:2\n}\n", 2)
        f2 = lsp.request("textDocument/formatting", {
            "textDocument": {"uri": path_to_uri(p3)},
            "options": {"tabSize": 4, "insertSpaces": True}})
        e2 = f2.get("result")
        ok = isinstance(e2, list) and len(e2) == 1 and "property int b: 2" in e2[0]["newText"]
        check("formatting formats the overlay (b:2), not the disk (a:1)", ok, repr(e2)[:200])

        code = lsp.shutdown_exit()
        check("shutdown+exit gives exit code 0", code == 0, "code=%r" % code)
    finally:
        lsp.kill()
        log.close()

    fails = [r for r in results if r[0] == "FAIL"]
    print("\n%d checks, %d FAIL" % (len(results), len(fails)))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
