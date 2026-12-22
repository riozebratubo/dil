# probe_cmake_keywords.py -- read_app_config()'s keyword tables (dil_lsp.cpp
# ~1271) against what dil_app() really takes. A keyword the tables do not know
# is taken as a VALUE of the keyword before it, so the order of an app's
# dil_app() arguments decides whether the editor checks with the right
# options. Each case is a tiny app under build\compiler-1019\lsp\kw\<case>;
# the probe opens its screen in `dilc --lsp` and records the diagnostics,
# beside what `dilc --check` says with the options the build would pass.
#
# Also: `SQLITE system` is never mirrored as `--sqlite android`, so a .qry (and
# the .dil checked against it) that the build refuses is clean in the editor.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import (CONTROLS, OUT, Lsp, check, note, path_to_uri, quiet, run_dilc, summary, write)

KW = os.path.join(OUT, "kw")

MAIN = 'Main : Item {\n    Button { text: "hi" }\n}\n'
QRY = ('Database {\n    id: db\n    Migration {\n        version: 1\n'
       '        sql: "CREATE TABLE note(id INTEGER PRIMARY KEY, title TEXT NOT NULL)"\n    }\n}\n'
       'Notes {\n    database: db\n    table: "note"\n'
       '    Newest {\n        query: "SELECT id, title, row_number() OVER (ORDER BY id) AS \\"rn:int\\" FROM {{table}}"\n'
       '        returns: list\n    }\n}\n')
NAV = 'routes Nav\n\nroute home() -> Main\n'


def app(name, cmake_args, qry=False, nav=False):
    d = os.path.join(KW, name)
    write(os.path.join(d, "ui", "main.dil"), MAIN)
    if qry:
        write(os.path.join(d, "src", "a.qry"), QRY)
    if nav:
        write(os.path.join(d, "ui", "app.nav"), NAV)
    write(os.path.join(d, "main.cpp"), "int main() { return 0; }\n")
    write(os.path.join(d, "CMakeLists.txt"),
          "cmake_minimum_required(VERSION 3.22)\nproject(kw_%s)\n\ndil_app(\n%s)\n" % (name, cmake_args))
    return d


def open_and_collect(lsp, path, text, timeout=60):
    """Opens the file and gathers EVERY publishDiagnostics until 2.5 s of quiet:
    {uri tail: [(line, char, message)]} -- a mis-read option shows up in files
    the user never opened (the controls), not in the one that was opened."""
    with lsp.lock:
        base = len(lsp.msgs)
    lsp.did_open(path, text)
    lsp.diags_for(os.path.basename(path), timeout=timeout, since=base)
    quiet(lsp, 2.5, 30)
    out = {}
    with lsp.lock:
        msgs = lsp.msgs[base:]
    for m in msgs:
        if m.get("method") != "textDocument/publishDiagnostics":
            continue
        uri = m["params"]["uri"]
        tail = "/".join(uri.split("/")[-3:])
        ds = [(x["range"]["start"]["line"], x["range"]["start"]["character"], x.get("message", "")[:90])
              for x in m["params"]["diagnostics"]]
        if ds or tail.endswith("main.dil") or tail.endswith("a.qry"):
            out[tail] = ds
    # Close it, so its results (and the controls' diagnostics it caused) do not
    # ride along in the next case's publishes: publish_all() resends every file.
    lsp.notify("textDocument/didClose", {"textDocument": {"uri": path_to_uri(path)}})
    quiet(lsp, 1.0, 10)
    return out


def bogus(got):
    """Diagnostics anywhere (the opened file or the controls)."""
    return {k: v for k, v in got.items() if v}


def main():
    cases = {}
    # A: a missing keyword right after STYLE -> the style becomes the next word.
    cases["a_style_sqlite"] = app("a_style_sqlite",
        "    SOURCES main.cpp\n    STYLE material\n    SQLITE system\n"
        "    DIL ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil\n    SQL\n")
    # B: after QUERIES -> SQLITE and system become .qry files.
    cases["b_queries_sqlite"] = app("b_queries_sqlite",
        "    SOURCES main.cpp\n    DIL ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil\n"
        "    QUERIES ${CMAKE_CURRENT_SOURCE_DIR}/src/a.qry\n    SQLITE system\n    STYLE material\n", qry=True)
    # C: STYLE then PROCESS (desktop dil::process opt-in).
    cases["c_style_process"] = app("c_style_process",
        "    SOURCES main.cpp\n    DIL ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil\n    STYLE material\n    PROCESS\n")
    # D: STYLE then TEXT bidi shaping (samples/complextext's order puts TEXT after DIL, harmless; here it is not).
    cases["d_style_text"] = app("d_style_text",
        "    SOURCES main.cpp\n    DIL ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil\n    STYLE material\n    TEXT bidi shaping emoji\n")
    # E: ROUTES then NOTIFICATIONS -> a .nav named NOTIFICATIONS.
    cases["e_routes_notifications"] = app("e_routes_notifications",
        "    SOURCES main.cpp\n    DIL ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil\n"
        "    ROUTES ${CMAKE_CURRENT_SOURCE_DIR}/ui/app.nav\n    NOTIFICATIONS\n    STYLE material\n", nav=True)
    # F: the same words in an order that happens to be harmless (control).
    cases["f_control_order"] = app("f_control_order",
        "    SOURCES main.cpp\n    SQL\n    SQLITE system\n    PROCESS\n    NOTIFICATIONS\n"
        "    STYLE material\n    DIL ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil\n")
    # G: SQLITE system in a harmless place, with a .qry the 3.22 engine refuses.
    cases["g_sqlite_divergence"] = app("g_sqlite_divergence",
        "    SOURCES main.cpp\n    SQL\n    SQLITE system\n    STYLE material\n"
        "    DIL ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil\n    QUERIES ${CMAKE_CURRENT_SOURCE_DIR}/src/a.qry\n", qry=True)

    log = open(os.path.join(OUT, "cmake_keywords.log"), "w", encoding="utf-8")
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=KW)
        got = {}
        for name, d in cases.items():
            p = os.path.join(d, "ui", "main.dil")
            got[name] = open_and_collect(lsp, p, MAIN)
            b = bogus(got[name])
            print("  %-26s -> %d file(s) with diagnostics: %s" % (name, len(b),
                  "; ".join("%s: %r" % (k, v[:1]) for k, v in list(b.items())[:3])))
            # What the server's own command line produces, through --check-app (same build_check_args()).
            code_c, out_c, _ = run_dilc(["--check-app", p])
            print("     --check-app: code %d, %s" % (code_c, out_c.strip().replace("\r", "")[:300].replace("\n", " | ")))
        # PASS = the editor behaves; FAIL = the finding is confirmed.
        for name, why in (("a_style_sqlite", "STYLE material SQLITE system -> --style system"),
                          ("c_style_process", "STYLE material PROCESS -> --style PROCESS"),
                          ("d_style_text", "STYLE material TEXT bidi -> --style emoji")):
            check("kw %s: a clean screen produces no diagnostics anywhere (%s)" % (name, why),
                  not bogus(got[name]), list(bogus(got[name]).items())[:2])
        # Fix round 2026-10-20: with SQLITE read as the keyword it is, this app
        # IS a SQLITE system app, so its a.qry's window function is rightly
        # refused against 3.22 (L-3) -- that error, under a.qry, is the only one.
        bq = bogus(got["b_queries_sqlite"])
        check("kw b_queries_sqlite: no 'cannot read .../SQLITE'; the only diagnostic is a.qry's SQLite 3.22 refusal",
              all(k.endswith("a.qry") for k in bq) and all("3.22" in m for v in bq.values() for (_, _, m) in v),
              list(bq.items())[:2])
        check("kw e_routes_notifications: no diagnostics anywhere (ROUTES app.nav NOTIFICATIONS -> --routes .../NOTIFICATIONS)",
              not bogus(got["e_routes_notifications"]), list(bogus(got["e_routes_notifications"]).items())[:2])
        check("kw f_control_order: the same words in a harmless order check clean (control)",
              not bogus(got["f_control_order"]), list(bogus(got["f_control_order"]).items())[:2])

        # G: the .qry and its screen in the editor vs the build's --sqlite android.
        gq = os.path.join(cases["g_sqlite_divergence"], "src", "a.qry")
        gd = bogus(open_and_collect(lsp, gq, QRY))
        print("  g .qry editor diags -> %r" % (list(gd.items())[:2],))
        code_b, out_b, _ = run_dilc(["--check", gq])
        code_a, out_a, _ = run_dilc(["--check", gq, "--sqlite", "android"])
        print("  g .qry bundled: code %d %r\n  g .qry android: code %d %r" % (code_b, out_b[:200], code_a, out_a[:300]))
        check("kw g (precondition): the .qry is accepted by the bundled engine and refused under --sqlite android",
              code_b == 0 and code_a != 0, "bundled=%d android=%d" % (code_b, code_a))
        check("kw g: the editor refuses what the SQLITE system build refuses (it does not: no --sqlite android passed)",
              bool(gd) or bool(bogus(got["g_sqlite_divergence"])), (list(gd.items())[:1], list(bogus(got["g_sqlite_divergence"]).items())[:1]))
        gm = os.path.join(cases["g_sqlite_divergence"], "ui", "main.dil")
        code_m, out_m, _ = run_dilc(["--check", gm, "--controls", CONTROLS, "--style", "material",
                                     "--queries", gq, "--query-namespace", "qry", "--sqlite", "android"])
        note("g: the .dil with the build's own flags (--sqlite android): code %d %r" % (code_m, out_m[:200]))

        # What dilc itself says to the mis-read options, for the record.
        am = os.path.join(cases["a_style_sqlite"], "ui", "main.dil")
        code_s, out_s, _ = run_dilc(["--check", am, "--controls", CONTROLS, "--style", "system"])
        note("dilc --check --style system: code %d %r" % (code_s, out_s[:200]))

        # --check-app --all over complextext-like args: TEXT words counted as files.
        tdir = app("h_text_after_dil",
                   "    SOURCES main.cpp\n    DIL ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil\n    TEXT bidi shaping emoji\n")
        code_c, out_c, _ = run_dilc(["--check-app", "--all", tdir])
        note("--check-app --all with `DIL x.dil TEXT bidi shaping emoji`: %r" % out_c.strip()[-120:])
        check("check-app counts the TEXT words as the app's files (4 'checked', not 1)",
              "checked 1 file" in out_c, out_c.strip()[-80:])

        code = lsp.shutdown_exit()
        check("kw: clean exit", code == 0, code)
    finally:
        lsp.kill()
        log.close()
    return summary("cmake_keywords")


if __name__ == "__main__":
    sys.exit(main())
