# probe_fix1020.py -- the fix round of the 2026-10-19 review, area `lsp`:
# what the review's own probes do not cover. Each check is the behaviour an
# editor expects (PASS) -- run by run_all.ps1 after the review's probes.
#
#   L-5   a --check child that dies silently (or with a crash code) is not a
#         clean file: a notice, and the last good results stay
#   dep   one edit re-checks only the files it reaches (importers), and only
#         files whose lists changed are re-published
#   lint  a `.dillint` problem (no line:col) reaches the editor
#   tmp   a dead server's %TEMP%/dilc-lsp-<pid> is swept at start-up
#   uri   file://localhost/D:/... is a local path
#   snip  the `Behavior on` snippet only for a client with snippetSupport
#   imp   completion after `import "` lists .dil files and folders
#   L-20  bytes after `exit` do not crash the server
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import (DILC, OUT, Lsp, check, find_pos, note, path_to_uri, quiet, summary, write)  # noqa: E402

FX = os.path.join(OUT, "fix1020")


def pubs_since(lsp, since):
    """[(uri, [messages])] in arrival order."""
    with lsp.lock:
        msgs = lsp.msgs[since:]
    return [(m["params"]["uri"], [d["message"] for d in m["params"]["diagnostics"]])
            for m in msgs if m.get("method") == "textDocument/publishDiagnostics"]


def complete(lsp, path, line, ch):
    c = lsp.request("textDocument/completion", {"textDocument": {"uri": path_to_uri(path)},
                                                "position": {"line": line, "character": ch}})
    return (c.get("result") or {}).get("items", [])


def test_crash():
    d = os.path.join(FX, "crash")
    shutil.rmtree(d, ignore_errors=True)
    bat = os.path.join(d, "child.bat")
    write(bat, "@echo off\r\n"
               "if exist \"%~dp0crash.flag\" exit /b -1073740791\r\n"
               "if exist \"%~dp0silent.flag\" exit /b 3\r\n"
               "\"" + DILC + "\" %*\r\n")
    p = os.path.join(d, "ui", "main.dil")
    t = "Main : Item {\n    property int bad: nosuch\n}\n"
    write(p, t)
    lsp = Lsp(extra_args=["--lsp-child", bat])
    try:
        lsp.initialize(root=d)
        m = lsp.mark()
        lsp.did_open(p, t)
        first = lsp.diags_for(p, timeout=60, since=m)["diagnostics"]
        check("crash: the real check through the stand-in reports the error", any("nosuch" in x["message"] for x in first),
              [x["message"] for x in first])
        for flag, word in (("crash.flag", "crashed"), ("silent.flag", "failed")):
            write(os.path.join(d, flag), "x")
            m = lsp.mark()
            lsp.did_change_full(p, t + "\n", 2 if flag == "crash.flag" else 3)
            got = lsp.diags_for(p, timeout=60, since=m)["diagnostics"]
            msgs = [x["message"] for x in got]
            check("crash (%s): the file is not published clean -- a notice says the check %s" % (flag, word),
                  any(("dilc --check " + word) in x for x in msgs), msgs)
            check("crash (%s): the last good check's error stays" % flag, any("nosuch" in x for x in msgs), msgs)
            os.remove(os.path.join(d, flag))
        lsp.shutdown_exit()
    finally:
        lsp.kill()


def test_dependencies():
    d = os.path.join(FX, "dep")
    shutil.rmtree(d, ignore_errors=True)
    a = os.path.join(d, "a.dil")
    b = os.path.join(d, "b.dil")
    lib = os.path.join(d, "lib.dil")
    ta = 'import "lib.dil"\nA : Item {\n    Lib { }\n}\n'
    tb = "B : Item {\n    property int n: 1\n}\n"
    tl = "Lib : Item {\n    property int ok: 1\n}\n"
    write(a, ta)
    write(b, tb)
    write(lib, tl)
    lsp = Lsp()
    try:
        lsp.initialize(root=d)
        for pth, tx in ((a, ta), (b, tb), (lib, tl)):
            m = lsp.mark()
            lsp.did_open(pth, tx)
            lsp.diags_for(pth, timeout=60, since=m)
        quiet(lsp, 2.0, 60)
        # An edit to lib.dil: a.dil imports it, b.dil does not.
        m = lsp.mark()
        lsp.did_change_full(lib, "Lib : Item {\n    property int ok: nosuch\n}\n", 2)
        quiet(lsp, 3.0, 60)
        pubs = pubs_since(lsp, m)
        uris = [u.rsplit("/", 1)[-1] for u, _ in pubs]
        note("after editing lib.dil: publishes %r" % uris)
        check("dep: editing lib.dil re-checks its importer a.dil", "a.dil" in uris, uris)
        check("dep: ...but not b.dil, which does not import it", "b.dil" not in uris, uris)
        check("dep: lib.dil's error is published", any(u.endswith("lib.dil") and any("nosuch" in x for x in ms)
                                                      for u, ms in pubs), pubs)
        # An edit to b.dil that changes nothing reachable: only b.dil is published.
        m = lsp.mark()
        lsp.did_change_full(b, tb + "\n", 2)
        quiet(lsp, 3.0, 60)
        uris = [u.rsplit("/", 1)[-1] for u, _ in pubs_since(lsp, m)]
        note("after editing b.dil: publishes %r" % uris)
        check("dep: an edit to an unrelated file publishes that file only (once)", uris == ["b.dil"], uris)
        lsp.shutdown_exit()
    finally:
        lsp.kill()


def test_dillint():
    d = os.path.join(FX, "lintapp")
    shutil.rmtree(d, ignore_errors=True)
    p = os.path.join(d, "ui", "main.dil")
    t = "Main : Item {\n    Text { text: \"x\" }\n}\n"
    write(p, t)
    write(os.path.join(d, "main.cpp"), "int main() { return 0; }\n")
    write(os.path.join(d, "CMakeLists.txt"),
          "cmake_minimum_required(VERSION 3.22)\nproject(lintapp)\ndil_app(\n    SOURCES main.cpp\n    LINT\n"
          "    DIL ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil\n)\n")
    write(os.path.join(d, "ui", ".dillint"), '{ "rules": { "no-such-rule-at-all": "off" } }\n')
    lsp = Lsp()
    try:
        lsp.initialize(root=d)
        m = lsp.mark()
        lsp.did_open(p, t)
        got = lsp.diags_for(p, timeout=60, since=m)["diagnostics"]
        msgs = [(x["range"]["start"]["line"], x.get("severity"), x["message"]) for x in got]
        check("lint: a misspelt .dillint rule reaches the editor as a warning on line 1 (app has LINT)",
              any(".dillint" in mm and sev == 2 and ln == 0 for ln, sev, mm in msgs), msgs)
        lsp.shutdown_exit()
    finally:
        lsp.kill()


def test_tmp_sweep():
    tmp = tempfile.gettempdir()
    stale = os.path.join(tmp, "dilc-lsp-3999999")
    os.makedirs(stale, exist_ok=True)
    write(os.path.join(stale, "0.txt"), "x")
    lsp = Lsp()
    try:
        lsp.initialize(root=FX)
        time.sleep(0.3)
        check("tmp: a dead server's %TEMP%/dilc-lsp-<pid> is removed at start-up", not os.path.isdir(stale), stale)
        mine = os.path.join(tmp, "dilc-lsp-%d" % lsp.p.pid)
        lsp.shutdown_exit()
    finally:
        lsp.kill()
    note("own dir after exit: %s" % ("gone" if not os.path.isdir(mine) else "LEFT"))


def test_uri_and_snippets_and_import():
    d = os.path.join(FX, "misc")
    shutil.rmtree(d, ignore_errors=True)
    p = os.path.join(d, "ui", "main.dil")
    t = 'import "../lib/w.dil"\nMain : Item {\n    Rectangle {\n        \n    }\n}\n'
    write(p, t)
    write(os.path.join(d, "lib", "w.dil"), "W : Item { }\n")
    write(os.path.join(d, "lib", "other.dil"), "Other : Item { }\n")
    os.makedirs(os.path.join(d, "lib", "sub"), exist_ok=True)
    lsp = Lsp()
    try:
        params = {"processId": os.getpid(), "rootUri": path_to_uri(d),
                  "capabilities": {"textDocument": {"completion": {"completionItem": {"snippetSupport": True}}}}}
        lsp.request("initialize", params)
        lsp.did_open(p, t)
        # file://localhost/D:/... names the same local file.
        loc_uri = "file://localhost/" + path_to_uri(p)[len("file:///"):]
        r = lsp.request("textDocument/documentSymbol", {"textDocument": {"uri": loc_uri}})
        names = [s["name"] for s in (r.get("result") or [])]
        check("uri: file://localhost/<path> is the local file (documentSymbol finds Main)", "Main" in names, names)
        l, c = find_pos(t, "        \n")
        items = complete(lsp, p, l, 8)
        beh = [i for i in items if i["label"] == "Behavior on"]
        check("snip: with snippetSupport the `Behavior on` item is a snippet (insertTextFormat 2)",
              beh and beh[0].get("insertTextFormat") == 2, beh)
        l, c = find_pos(t, 'import "../lib/')
        items = complete(lsp, p, l, c + len('import "../lib/'))
        labels = sorted(i["label"] for i in items)
        check("imp: after `import \"../lib/` the folder's .dil files and sub-folders are offered",
              "w.dil" in labels and "other.dil" in labels and "sub/" in labels, labels)
        edit = [i for i in items if i["label"] == "w.dil"][0]["textEdit"]["range"] if "w.dil" in labels else None
        check("imp: the edit replaces the file name after the last `/` (to the quote)",
              edit and edit["start"]["character"] == c + len('import "../lib/') and
              edit["end"]["character"] == c + len('import "../lib/w.dil'), edit)
        lsp.shutdown_exit()
    finally:
        lsp.kill()
    # Without snippetSupport: plain text.
    lsp = Lsp()
    try:
        lsp.initialize(root=d)
        lsp.did_open(p, t)
        l, c = find_pos(t, "        \n")
        items = complete(lsp, p, l, 8)
        beh = [i for i in items if i["label"] == "Behavior on"]
        check("snip: without snippetSupport the `Behavior on` item is plain text",
              beh and beh[0].get("insertTextFormat") in (None, 1) and "$" not in beh[0].get("insertText", ""), beh)
        lsp.shutdown_exit()
    finally:
        lsp.kill()


def test_parent_scope_and_surrogates():
    # set(<var> <value> PARENT_SCOPE): the modifier is not a value (STYLE was `PARENT_SCOPE`).
    d = os.path.join(FX, "pscope")
    shutil.rmtree(d, ignore_errors=True)
    p = os.path.join(d, "ui", "main.dil")
    t = "Main : Item {\n    property bool w: Theme.dark\n}\n"
    write(p, t)
    write(os.path.join(d, "main.cpp"), "int main() { return 0; }\n")
    write(os.path.join(d, "CMakeLists.txt"),
          "cmake_minimum_required(VERSION 3.22)\nproject(pscope)\nset(_style fluent PARENT_SCOPE)\n"
          "set(_cached material CACHE STRING \"the style\" FORCE)\n"
          "dil_app(\n    SOURCES main.cpp\n    STYLE ${_style}\n    DIL ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil\n)\n")
    lsp = Lsp()
    try:
        lsp.initialize(root=d)
        m = lsp.mark()
        lsp.did_open(p, t)
        diags = lsp.diags_for(p, timeout=60, since=m)["diagnostics"]
        l, c = find_pos(t, "Theme.")
        r = lsp.request("textDocument/definition", {"textDocument": {"uri": path_to_uri(p)},
                                                    "position": {"line": l, "character": c + 2}})
        res = r.get("result")
        uri = (res[0] if isinstance(res, list) else res or {}).get("uri", "")
        check("cmake: set(_style fluent PARENT_SCOPE) gives STYLE fluent (Theme -> fluent/theme.dil)", "/fluent/" in uri, uri)
        check("cmake: ...and the screen checks clean (no `--style PARENT_SCOPE`)", diags == [],
              [x["message"][:80] for x in diags])
        # L-19: lone and broken surrogate escapes become U+FFFD, not CESU bytes.
        q = os.path.join(d, "ui", "lone.dil")
        body = ('{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"%s",'
                '"languageId":"dil","version":1,"text":"Lone : Item {\\n    property string s:    \\"\\ud800\\u0041|\\udc00\\"\\n}\\n"}}}'
                % path_to_uri(q))
        lsp.send_raw(body.encode("utf-8"))
        r = lsp.request("textDocument/formatting", {"textDocument": {"uri": path_to_uri(q)},
                                                    "options": {"tabSize": 4, "insertSpaces": True}})
        new = ((r.get("result") or [{}])[0] or {}).get("newText", "")
        check("L-19: `\\ud800\\u0041` reads as U+FFFD then A, a lone `\\udc00` as U+FFFD",
              "�A|�" in new, repr(new))
        lsp.shutdown_exit()
    finally:
        lsp.kill()


def test_nav():
    # Completion and the outline of a .nav (the lead's follow-up, 2026-10-20).
    d = os.path.join(FX, "navapp")
    shutil.rmtree(d, ignore_errors=True)
    types = os.path.join(d, "ui", "types.dil")
    write(types, "enum Sort { Title, Author }\nstruct Filter {\n    text: string\n}\n")
    p = os.path.join(d, "ui", "app.nav")
    t = ('// pages\nroutes Nav\nimport "types.dil"\n\n'
         'route home() -> HomePage\n'
         'route book(id: int, sort: Sort = Sort.Title, ids: list<int>) -> BookPage path "book/{id}" reload\n'
         'route edit(id: int,\n           f: Filter = {})\n                  -> EditPage\n'
         'route pick() -> Picker popup over home\n'
         'route x(s: Sort = Sort.) -> P\n'
         'route y(n: ) -> P popup over \n')
    write(p, t)
    lsp = Lsp()
    try:
        lsp.initialize(root=d)
        lsp.did_open(p, t, language="dil-nav")
        r = lsp.request("textDocument/documentSymbol", {"textDocument": {"uri": path_to_uri(p)}})
        syms = r.get("result") or []
        check("nav outline: one `routes Nav` table", len(syms) == 1 and syms[0]["name"] == "Nav", syms)
        kids = syms[0].get("children", []) if syms else []
        names = [k["name"] for k in kids]
        check("nav outline: its routes, in order", names == ["home", "book", "edit", "pick", "x", "y"], names)
        det = {k["name"]: k.get("detail") for k in kids}
        check("nav outline: a route's detail is its parameters and page",
              det.get("book", "").startswith("(id: int, sort: Sort = Sort.Title, ids: list<int>) -> BookPage")
              and det.get("home") == "() -> HomePage" and det.get("edit") == "(id: int, f: Filter = {}) -> EditPage", det)
        e = [k for k in kids if k["name"] == "edit"]
        check("nav outline: a route written over three lines spans them",
              e and e[0]["range"]["start"]["line"] == 6 and e[0]["range"]["end"]["line"] == 8, e and e[0]["range"])
        bad = []
        for k in kids:
            rr, sr = k["range"], k["selectionRange"]
            if not ((rr["start"]["line"], rr["start"]["character"]) <= (sr["start"]["line"], sr["start"]["character"])
                    and (sr["end"]["line"], sr["end"]["character"]) <= (rr["end"]["line"], rr["end"]["character"])):
                bad.append(k["name"])
        check("nav outline: every selectionRange is inside its range", not bad, bad)

        l, c = find_pos(t, "route y(n: ")
        items = complete(lsp, p, l, c + len("route y(n: "))
        labels = [i["label"] for i in items]
        check("nav completion: keywords, parameter types and the imported enum/struct",
              all(x in labels for x in ("route", "path", "popup", "reload", "keep", "int", "list<int>", "Sort", "Filter")),
              labels)
        check("nav completion: nothing from the .dil branch (no Rectangle, Math, Theme)",
              not any(x in labels for x in ("Rectangle", "Math", "Theme", "property")), [x for x in labels][:20])
        l, c = find_pos(t, "Sort = Sort.)")
        items = complete(lsp, p, l, c + len("Sort = Sort."))
        labels = sorted(i["label"] for i in items)
        check("nav completion: after `Sort.` the enum's values", labels == ["Author", "Title"], labels)
        l, c = find_pos(t, "popup over \n")
        items = complete(lsp, p, l, c + len("popup over "))
        labels = sorted(i["label"] for i in items)
        check("nav completion: after `over` the route names", "home" in labels and "book" in labels and
              "route" not in labels, labels)
        l, c = find_pos(t, 'import "types.dil"')
        items = complete(lsp, p, l, c + len('import "'))
        labels = [i["label"] for i in items]
        check("nav completion: after `import \"` the .dil files beside it", "types.dil" in labels, labels)
        lsp.shutdown_exit()
    finally:
        lsp.kill()


def test_after_exit():
    lsp = Lsp()
    try:
        lsp.initialize(root=FX)
        lsp.request("shutdown")
        lsp.notify("exit")
        try:
            for _ in range(20):
                lsp.send_raw(b'{"jsonrpc":"2.0","method":"initialized"}')
        except Exception:
            pass
        code = lsp.finish(10)
        check("L-20: messages after `exit` do not crash the server (exit code 0)", code == 0, code)
    finally:
        lsp.kill()


def main():
    os.makedirs(FX, exist_ok=True)
    test_crash()
    test_dependencies()
    test_dillint()
    test_tmp_sweep()
    test_uri_and_snippets_and_import()
    test_parent_scope_and_surrogates()
    test_nav()
    test_after_exit()
    return summary("fix1020")


if __name__ == "__main__":
    sys.exit(main())
