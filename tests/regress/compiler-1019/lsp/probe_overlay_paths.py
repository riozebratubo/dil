# probe_overlay_paths.py -- the --check child's view of paths: an unsaved
# imported file reached through `../lib/x.dil` (which URI the error is
# published under), an import spelt in another case, a directory with a space
# and non-ASCII letters (quote_arg + the child's argv decoding), `.dillint`
# found beside the file rather than the server's cwd, the overlay temp
# directory's life, and what the editor sees of a multi-line error message.
import os
import shutil
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import (CONTROLS, OUT, ROOT, Lsp, check, note, path_to_uri, quiet, read, run_dilc, summary, write)

OV = os.path.join(OUT, "overlay")


def pubs_since(lsp, since):
    with lsp.lock:
        msgs = lsp.msgs[since:]
    out = {}
    for m in msgs:
        if m.get("method") == "textDocument/publishDiagnostics":
            out[m["params"]["uri"]] = [(x["range"]["start"]["line"], x["range"]["start"]["character"], x["message"][:80])
                                       for x in m["params"]["diagnostics"]]
    return out


def main():
    if os.path.isdir(OV):
        shutil.rmtree(OV, ignore_errors=True)
    log = open(os.path.join(OUT, "overlay_paths.log"), "w", encoding="utf-8")
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=OV)

        # --- an unsaved import through ../lib: where does its error go? ----------
        app_main = os.path.join(OV, "app", "ui", "main.dil")
        lib = os.path.join(OV, "app", "lib", "card.dil")
        write(lib, "Card : Item {\n    property int ok: 1\n}\n")
        write(app_main, 'import "../lib/card.dil"\nMain : Item {\n    Card { }\n}\n')
        m = lsp.mark()
        lsp.did_open(app_main, read(app_main))
        lsp.diags_for("main.dil", timeout=60, since=m)
        # Now open the lib with an UNSAVED error and edit main (schedule_others covers both).
        m = lsp.mark()
        lsp.did_open(lib, "Card : Item {\n    property int bad: nosuch\n}\n")
        lsp.diags_for("card.dil", timeout=60, since=m)
        quiet(lsp, 2.0, 60)
        p = pubs_since(lsp, m)
        card_uris = [u for u in p if u.lower().endswith("card.dil")]
        print("  publishes:", {u.rsplit("/", 3)[-3:] and "/".join(u.rsplit("/", 3)[1:]): v for u, v in p.items()})
        check("overlay: the unsaved import's error is published once, under the client's own URI for card.dil",
              len(card_uris) == 1 and card_uris[0] == path_to_uri(lib) and p[card_uris[0]],
              (card_uris, path_to_uri(lib)))
        has_dotdot = any("/../" in u or "%2E%2E" in u.upper() for u in p)
        check("overlay: no published URI carries `..` or the overlay temp path",
              not has_dotdot and not any("dilc-lsp-" in u for u in p), list(p)[:4])

        # --- the same import spelt in another case, lib NOT open: which URI? -----
        app2 = os.path.join(OV, "app2", "ui", "main.dil")
        lib2 = os.path.join(OV, "app2", "lib", "widget.dil")
        write(lib2, "Widget : Item {\n    property int bad: nosuch\n}\n")
        write(app2, 'import "../LIB/Widget.dil"\nMain : Item {\n    Widget { }\n}\n')
        m = lsp.mark()
        lsp.did_open(app2, read(app2))
        lsp.diags_for("main.dil", timeout=60, since=m)
        quiet(lsp, 2.0, 60)
        p = pubs_since(lsp, m)
        wu = [u for u in p if u.lower().endswith("widget.dil")]
        print("  case-different import publishes under:", wu)
        check("overlay: an import written `../LIB/Widget.dil` is published under the on-disk spelling (lib/widget.dil)",
              wu and all(u.endswith("/lib/widget.dil") for u in wu), wu)
        note("import spelled in another case: published URIs %r" % wu)
        # Now the user opens the real file: its diagnostics move to the client's
        # URI -- and the phantom `LIB/Widget.dil` entry must be cleared (empty publish).
        m = lsp.mark()
        lsp.did_open(lib2, read(lib2))
        lsp.diags_for(lib2, timeout=60, since=m)
        quiet(lsp, 2.0, 60)
        p = pubs_since(lsp, m)
        phantom = [u for u in p if u.endswith("/LIB/Widget.dil")]
        real = [u for u in p if u.endswith("/lib/widget.dil")]
        # Fix round 2026-10-20 (L-7): with the on-disk spelling there is no
        # phantom URI to clear; any publish to one must be an empty list.
        ever_phantom = [u for u in pubs_since(lsp, 0) if u.endswith("/LIB/Widget.dil")]
        check("overlay: once the real file is open, no `LIB/Widget.dil` URI is left with problems (none was ever published, or it got an empty list)",
              (not ever_phantom or (phantom and all(p[u] == [] for u in phantom))) and real and all(p[u] for u in real),
              ("phantom publishes", {u: p[u] for u in phantom}, "ever", ever_phantom, "real", {u: p[u] for u in real}))

        # --- space + non-ASCII directory: quote_arg and the child's argv ---------
        udir = os.path.join(OV, "sp ace éè 日本", "ui")
        upath = os.path.join(udir, "main.dil")
        write(upath, "Main : Item {\n    property int bad: nosuch\n}\n")
        m = lsp.mark()
        lsp.did_open(upath, read(upath))
        d = lsp.diags_for(upath, timeout=60, since=m)["diagnostics"]
        msgs = [x["message"][:100] for x in d]
        check("paths: a path with a space, accents and CJK letters is checked (the real error shows, no 'cannot read')",
              any("nosuch" in x for x in msgs) and not any("could not" in x or "cannot" in x for x in msgs), msgs)
        code, out, _ = run_dilc(["--check-app", upath])
        note("--check-app on the unicode path: code %d %r" % (code, out.strip()[:160]))

        # --- .dillint beside the file, server cwd elsewhere -----------------------
        ldir = os.path.join(OV, "lintcfg", "ui")
        lpath = os.path.join(ldir, "main.dil")
        text = ('Main : Item {\n    function f() -> int { let unusedLocal = 1; return 2 }\n'
                '    Button { text: "b"; onClicked: { } }\n    Text { text: "x" }\n}\n')
        write(lpath, text)
        m = lsp.mark()
        lsp.did_open(lpath, text)
        d1 = lsp.diags_for(lpath, timeout=60, since=m)["diagnostics"]
        w1 = [x["message"][:60] for x in d1 if x.get("severity") == 2]
        # Turn every lint rule the first run reported off, in a .dillint beside the file.
        rules = set()
        for x in d1:
            msg = x["message"]
            if "[" in msg and "]" in msg:
                rules.add(msg[msg.rfind("[") + 1:msg.rfind("]")])
        note("lint warnings without .dillint: %r (rules %r)" % (w1, sorted(rules)))
        if rules:
            write(os.path.join(ldir, ".dillint"),
                  '{ "rules": { %s } }\n' % ", ".join('"%s": "off"' % r for r in sorted(rules)))
            m = lsp.mark()
            lsp.notify("textDocument/didSave", {"textDocument": {"uri": path_to_uri(lpath)}})
            d2 = lsp.diags_for(lpath, timeout=60, since=m)["diagnostics"]
            w2 = [x["message"][:60] for x in d2 if x.get("severity") == 2]
            check("lint: a .dillint beside the file is honoured by the check child (server cwd = repo root)",
                  len(w2) < len(w1), (w1, w2))
        else:
            note("no lint warning to silence; .dillint discovery not exercised here")

        # --- multi-line error: only the first line reaches the editor? -----------
        # A ShaderEffect refused by the GLSL front end gives a one-line message;
        # the loader's import-cycle message is multi-line-ish. Use a .qry whose
        # message carries a second line ("in the form: ...").
        qdir = os.path.join(OV, "qry")
        qpath = os.path.join(qdir, "a.qry")
        write(qpath, 'Database {\n    id: db\n    Migration {\n        version: 1\n'
                     '        sql: "CREATE TABLE t(a INTEGER)"\n    }\n}\n'
                     'Q {\n    database: db\n    table: "t"\n    Bad {\n        query: "SELECT a FROMM {{table}}"\n'
                     '        returns: list\n    }\n}\n')
        m = lsp.mark()
        lsp.did_open(qpath, read(qpath))
        d = lsp.diags_for("a.qry", timeout=60, since=m)["diagnostics"]
        code, out, _ = run_dilc(["--check", qpath])
        lines = [l for l in out.replace("\r", "").split("\n") if l.strip()]
        print("  dilc prints %d lines; the editor got %d diagnostics: %r" % (len(lines), len(d), [x["message"][:120] for x in d]))
        extra = [l for l in lines if ": error: " not in l and ": warning: " not in l]
        check("multi-line: continuation lines of dilc's message reach the editor (they are dropped: note)",
              not extra or any(any(e.strip()[:20] in x["message"] for e in extra) for x in d), extra[:3])

        # --- overlay temp directory: present while running, gone after exit ------
        tmp = os.path.join(os.environ.get("TEMP", ""), "dilc-lsp-%d" % lsp.p.pid)
        check("tmpdir: %TEMP%/dilc-lsp-<pid> exists while the server runs", os.path.isdir(tmp), tmp)
        files = sorted(os.listdir(tmp)) if os.path.isdir(tmp) else []
        note("overlay files at the end of the session: %r" % files)
        code = lsp.shutdown_exit()
        check("tmpdir: removed after a clean exit", not os.path.isdir(tmp), tmp)
        check("overlay probe: clean exit", code == 0, code)
    finally:
        lsp.kill()
        log.close()
    # A killed server (editor crash) leaves its directory behind: by design, noted.
    lsp2 = Lsp()
    try:
        lsp2.initialize(root=OV)
        lsp2.did_open(app_main, read(app_main))
        lsp2.diags_for("main.dil", timeout=60)
        tmp2 = os.path.join(os.environ.get("TEMP", ""), "dilc-lsp-%d" % lsp2.p.pid)
        lsp2.kill()
        time.sleep(0.5)
        note("after kill -9: %s %s" % (tmp2, "LEFT BEHIND" if os.path.isdir(tmp2) else "gone"))
        if os.path.isdir(tmp2):
            shutil.rmtree(tmp2, ignore_errors=True)
    finally:
        lsp2.kill()
    return summary("overlay_paths")


if __name__ == "__main__":
    sys.exit(main())
