# probe_completion_debug.py -- narrows two surprises from probe_completion.py:
# `btn.` (an id whose kind is a control) answered nothing, and the locals of a
# function/handler body were not offered. Minimal texts, full label lists.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from common import (OUT, Lsp, check, find_pos, note, path_to_uri, summary, write)

CP = os.path.join(OUT, "completion")


def complete(lsp, path, line, ch):
    c = lsp.request("textDocument/completion", {"textDocument": {"uri": path_to_uri(path)},
                                                "position": {"line": line, "character": ch}})
    return [i.get("label") for i in (c.get("result") or {}).get("items", [])]


def main():
    log = open(os.path.join(OUT, "completion_debug.log"), "w", encoding="utf-8")
    lsp = Lsp(log=log)
    try:
        lsp.initialize(root=CP)
        p = os.path.join(CP, "dbg.dil")

        # 1. `btn.` with a Button id, nothing else around.
        t = 'Dbg : Item {\n    Button { id: btn; text: "x" }\n    property int w: btn.\n}\n'
        write(p, t)
        lsp.did_open(p, t)
        l, c = find_pos(t, "btn.")
        labels = complete(lsp, p, l, c + 4)
        check("dbg: `btn.` (Button id) offers text", "text" in labels, "%d: %r" % (len(labels), labels[:8]))
        h = lsp.request("textDocument/hover", {"textDocument": {"uri": path_to_uri(p)},
                                               "position": {"line": 1, "character": 6}})
        note("hover on Button -> %r" % ((h.get("result") or {}).get("contents", {}).get("value", "")[:100],))
        d = lsp.request("textDocument/definition", {"textDocument": {"uri": path_to_uri(p)},
                                                    "position": {"line": 1, "character": 6}})
        note("definition of Button -> %r" % (str(d.get("result"))[:140],))

        # 2. the same with a built-in kind id.
        t = 'Dbg : Item {\n    Rectangle { id: box }\n    property int w: box.\n}\n'
        lsp.did_change_full(p, t, 2)
        l, c = find_pos(t, "box.")
        labels = complete(lsp, p, l, c + 4)
        check("dbg: `box.` (Rectangle id) offers width", "width" in labels, "%d" % len(labels))

        # 3. function body locals, minimal.
        t = 'Dbg : Item {\n    function f(a: int, b) -> int {\n        let loc = 1\n        return lo\n    }\n}\n'
        lsp.did_change_full(p, t, 3)
        l, c = find_pos(t, "return lo")
        labels = complete(lsp, p, l, c + len("return lo"))
        check("dbg: function body offers a, b, loc", all(x in labels for x in ("a", "b", "loc")),
              "%d: locals? %r" % (len(labels), [x for x in labels if x in ("a", "b", "loc", "local")]))

        # 4. handler body, minimal (one-line header).
        t = 'Dbg : Item {\n    Button {\n        onClicked: {\n            let inner = 1\n            x = in\n        }\n    }\n}\n'
        lsp.did_change_full(p, t, 4)
        l, c = find_pos(t, "x = in")
        labels = complete(lsp, p, l, c + len("x = in"))
        check("dbg: handler body (header alone on its line) offers inner", "inner" in labels, len(labels))

        # 5. handler body after other members on previous lines (header = several members).
        t = ('Dbg : Item {\n    Button {\n        id: b\n        text: "t"\n        onClicked: {\n'
             '            let inner = 1\n            x = in\n        }\n    }\n}\n')
        lsp.did_change_full(p, t, 5)
        l, c = find_pos(t, "x = in")
        labels = complete(lsp, p, l, c + len("x = in"))
        check("dbg: handler body after `id:`/`text:` lines offers inner (classify header spans the lines above)",
              "inner" in labels, len(labels))

        # 6. function after other members on previous lines.
        t = ('Dbg : Item {\n    property int q: 1\n    signal s(n: int)\n    function f(a: int) -> int {\n'
             '        let loc = 1\n        return lo\n    }\n}\n')
        lsp.did_change_full(p, t, 6)
        l, c = find_pos(t, "return lo")
        labels = complete(lsp, p, l, c + len("return lo"))
        check("dbg: function after a property and a signal line offers a, loc",
              all(x in labels for x in ("a", "loc")), [x for x in labels if x in ("a", "loc")])

        code = lsp.shutdown_exit()
        check("dbg: clean exit", code == 0, code)
    finally:
        lsp.kill()
        log.close()
    return summary("completion_debug")


if __name__ == "__main__":
    sys.exit(main())
