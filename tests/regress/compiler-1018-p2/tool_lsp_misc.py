# tool_lsp_misc.py -- pass 2 LSP probe: workspace/symbol, .qry symbols, the
# fallback diagnostic for dilc output without a position, $/cancelRequest.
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


def main():
    log = open(os.path.join(OUT, "lsp_misc.log"), "w", encoding="utf-8")
    lsp = Lsp(log=log)
    try:
        # root = cases/, not the probe dir itself: a sibling pass-2 agent keeps
        # parser-hang cases (parse_states_stray_brace.dil) in the probe dir, and
        # workspace/symbol parses every .dil under the root in-process -- it
        # would hang on those. (Fix round 2026-10-19: that parser hang is fixed,
        # and workspace/symbol now runs under a time budget with a rotating
        # cursor -- see tool_lsp_p2fix.py -- so this is belt-and-braces now.)
        lsp.initialize(root=CASES)

        # --- workspace/symbol over the probe tree ------------------------------
        r = lsp.request("workspace/symbol", {"query": "bwidget"}, timeout=30)
        syms = r.get("result") or []
        check("workspace/symbol finds BWidget (case-insensitive)",
              any(s.get("name") == "BWidget" for s in syms), "%d results" % len(syms))

        # --- document symbols for a .qry ---------------------------------------
        p = os.path.join(CASES, "sym_probe.qry")
        t = ('Database Main {\n'
             '    versions: 1\n'
             '    Migration { version: 1 sql: "CREATE TABLE t(a INTEGER)" }\n'
             '}\n'
             'Query all {\n'
             '    use Main\n'
             '    query: "SELECT a FROM t"\n'
             '}\n')
        open(p, "w", encoding="utf-8", newline="\n").write(t)
        lsp.did_open(p, t)
        r = lsp.request("textDocument/documentSymbol", {
            "textDocument": {"uri": path_to_uri(p)}})
        syms = r.get("result") or []
        names = [s.get("name") for s in syms]
        check(".qry document symbols list the blocks",
              "Database" in names and "Query" in names, repr(names)[:200])
        nested = [c.get("name") for s in syms for c in s.get("children", {}).get("a", [])] \
            if syms and isinstance(syms[0].get("children"), dict) else \
            [c.get("name") for s in syms for c in (s.get("children") or [])]
        check(".qry symbols nest Migration under Database", "Migration" in nested,
              repr(nested)[:200])

        # --- fallback diagnostic: dilc output without a position ----------------
        p = os.path.join(CASES, "empty_probe.dil")
        t = "// nothing declared here\n"
        open(p, "w", encoding="utf-8", newline="\n").write(t)
        lsp.did_open(p, t)
        d = lsp.diags_for("empty_probe.dil", timeout=25)
        ds = d["diagnostics"]
        check("empty .dil gets a line-1 fallback diagnostic", len(ds) >= 1, repr(ds)[:300])
        if ds:
            check("fallback diagnostic is at line 0 and mentions the error",
                  ds[0]["range"]["start"]["line"] == 0 and "component" in ds[0]["message"],
                  repr(ds[0])[:300])

        # --- $/cancelRequest for an id that is mid-flight ----------------------
        lsp.notify("$/cancelRequest", {"id": 99999})
        h = lsp.request("textDocument/hover", {
            "textDocument": {"uri": path_to_uri(p)},
            "position": {"line": 0, "character": 4}})
        check("server alive after $/cancelRequest", "result" in h, repr(h)[:120])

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
