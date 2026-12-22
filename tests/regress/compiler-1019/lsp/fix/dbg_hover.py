# dbg_hover.py -- fix round 2026-10-20 (area lsp): narrows the hover/`btn.`
# failures of probe_symbols_hover.py / probe_completion.py on one text.
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from common import (OUT, Lsp, find_pos, path_to_uri, write)  # noqa: E402

SH = os.path.join(OUT, "fixdbg")


def main():
    lsp = Lsp()
    try:
        lsp.initialize(root=SH)
        p = os.path.join(SH, "hov.dil")
        lib = os.path.join(SH, "card.dil")
        write(lib, "Card : Item {\n    property int depth: 1\n    signal tapped()\n}\n")
        t = ('import "card.dil"\nenum Mode { Idle, Busy }\nHov : Item {\n    id: root\n    property int count: 0\n'
             '    property Mode mode: Mode.Busy\n    Button {\n        id: btn\n        text: "b"\n'
             '        onClicked: { root.count = Theme.dark ? 1 : 2 }\n    }\n    Rectangle {\n        id: box\n'
             '        color: "red"\n        width: btn.width + Math.floor(1.5)\n    }\n'
             '    Card { id: card; depth: 2; onTapped: { } }\n    Text { text: card.depth + box.width }\n}\n')
        write(p, t)
        lsp.did_open(p, t)
        for needle, nth, off in (("        text:", 0, 2), ("onTapped", 0, 1), ("        color:", 0, 2), ("onClicked", 0, 1)):
            l, c = find_pos(t, needle, nth)
            h = lsp.request("textDocument/hover", {"textDocument": {"uri": path_to_uri(p)},
                                                   "position": {"line": l, "character": c + off}})
            print(needle.strip(), "->", h.get("result"))
        t3 = t.replace("        color: \"red\"", "        color: \"red\"\n        x: btn.")
        lsp.did_change_full(p, t3, 2)
        l, c = find_pos(t3, "x: btn.")
        r = lsp.request("textDocument/completion", {"textDocument": {"uri": path_to_uri(p)},
                                                    "position": {"line": l, "character": c + 7}})
        print("btn. ->", [i["label"] for i in r["result"]["items"]][:20])
        lsp.shutdown_exit()
    finally:
        lsp.kill()


if __name__ == "__main__":
    main()
