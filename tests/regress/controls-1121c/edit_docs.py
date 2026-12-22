# controls-1121c: doc edits for the EditableToolBar fixes (groupText, insert
# slot, overflow: false pinning, right to left, ⋯ rows of a group).
import sys

def apply(path, pairs):
    s = open(path, encoding="utf-8", newline="").read()
    crlf = "\r\n" in s
    for old, new in pairs:
        if crlf:
            old, new = old.replace("\n", "\r\n"), new.replace("\n", "\r\n")
        n = s.count(old)
        if n != 1:
            sys.exit("%s: match %d for: %s" % (path, n, old[:70]))
        s = s.replace(old, new)
    open(path, "w", encoding="utf-8", newline="").write(s)
    print("ok", path, len(pairs))

apply("docs/dil_controls/editable-toolbar.md", [
("""| `text` | string | its `ToolTip.text`, else the key | its name in ⋯, in the Delete row, in Insert button ▸ and in the tip shown while arranging |
""",
"""| `text` | string | its `ToolTip.text`, else the key | its name in ⋯, in the Delete row, in Insert button ▸ and in the tip shown while arranging |
| `groupText` | string | its items' `text`s, joined with ", " | a group's name in the Delete row and Insert button ▸; written on any one of its items |
"""),
("""  divider**, then `pieceMenuRows`. What is inserted goes right after the
  piece clicked, or at the end when the click was on no piece;
""",
"""  divider**, then `pieceMenuRows`. What is inserted goes right after the
  piece clicked, or between the two pieces around the click when it was on
  none (first, before them all; last, past them);
"""),
("""| `overflow` | bool | `true` | what has no room goes into ⋯; false: it is cut off at the end |
""",
"""| `overflow` | bool | `true` | what has no room goes into ⋯; false: the end items stay pinned at the end and the pieces past them are cut at the bar's edge |
"""),
("""order**, each item of a group as a row of its own, with its text, glyph or icon,
""",
"""order**, each item of a group as a row of its own (once each: a group whose
items give no `action` is one row, by its key), with its text, glyph or icon,
"""),
("""| `group` | string | rows with one group are one piece, saved under the group's name |
""",
"""| `group` | string | rows with one group are one piece, saved under the group's name |
| `groupText` | string | the group's name in Delete and Insert button ▸ (any one of its rows); empty: its rows' texts, joined |
"""),
("""- Right-to-left (`layoutDirection: Dil.RightToLeft`) bars are not mirrored by
  the overflow or the pinning yet.
""",
"""- Right to left (`LayoutMirroring`, or a right-to-left locale), the end items
  are at the left-hand end and the pieces run from the right; this is covered
  by the probe only, not yet looked at in an app.
"""),
])

apply("docs/EDITABLE_TOOLBAR_GUIDE.md", [
("""They are one piece in the order (`"zoom"`). Each shows or hides by its own
`visible`, and in ⋯ each is a row of its own, triggered by its action.
""",
"""They are one piece in the order (`"zoom"`). Each shows or hides by its own
`visible`, and in ⋯ each is a row of its own, triggered by its action.

In the menus that list pieces (Delete, Insert button ▸) the group is named by
its items' texts joined -- "Zoom out, Zoom in". Give it a name of its own with
`EditableToolBar.groupText: "Zoom"` on any one of its items (a model row:
`groupText: "Zoom"`).
"""),
])
