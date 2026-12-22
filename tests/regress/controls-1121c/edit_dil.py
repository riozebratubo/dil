# controls-1121c: the EditableToolBar .dil edits (RTL edit area, ghost offset,
# insert slot, onCanceled, native clip, groupText). Each replacement must
# match exactly once.
import sys

p = "dil/controls/common/editable_tool_bar.dil"
s = open(p, encoding="utf-8", newline="").read()

R = [
(
"""    readonly property real dil_editRight: control.dil_editRightDp(control.dil_version, control.width)
""",
"""    // The edge of the end items nearest the pieces while arranged, in the
    // bar's dp (their left edge; right to left, their right one), and the
    // part of the bar the pieces have: 0..edge, or edge..width mirrored.
    readonly property real dil_editRight: control.dil_editRightDp(control.dil_version, control.width)
    readonly property bool dil_editRtl: control.dil_rtl(control.dil_version)
"""),
(
"""        const float r_ = dil::toolbar_for(&self).edit_right();
        if (r_ < 0.0f || c.scale <= 0.0f)
            return w;
        return (r_ - self.root().frame.x) / c.scale;
    }
""",
"""        const dil::ToolBarState& s_ = dil::toolbar_for(&self);
        const float              r_ = s_.edit_right();
        if (r_ < 0.0f || c.scale <= 0.0f)
            return s_.rtl() ? 0.0 : w;
        return (r_ - self.root().frame.x) / c.scale;
    }
    function dil_rtl(v: int) -> bool reads() native {
        (void)v;
        return dil::toolbar_for(&self).rtl();
    }
    // Where something put in at x (dp over editArea) goes in the order.
    function dil_slotAt(x: real) -> int native {
        return dil::toolbar_for(&self).slot_at(self.n_editArea_.frame.x + (float)x * c.scale);
    }
    function dil_insertedAt(keys: list<string>, pos: int, key: string) -> list<string> reads() native {
        return dil::toolbar::inserted_at(keys, pos, key);
    }
"""),
(
"""        // Arranged in a window too narrow for every piece: those past the
        // end items are cut at the bar's edge.
        clip: control.dil_editing
""",
"""        // Too narrow for every piece (arranged, overflow off, or nothing
        // left to put in ⋯): those past the end items are cut at the bar's
        // edge. Set natively (dil_toolbar.h's fit), not here.
"""),
(
"""        x: 0
        y: 0
        z: 1
        width: Math.max(0, control.dil_editRight)
""",
"""        x: control.dil_editRtl ? Math.max(0, control.dil_editRight) : 0
        y: 0
        z: 1
        width: control.dil_editRtl ? Math.max(0, control.width - control.dil_editRight) : Math.max(0, control.dil_editRight)
"""),
(
"""        property real grab: 0       // where on the piece it was taken, dp from its left edge
""",
"""        property real grab: 0       // where on the piece it was taken, dp from its left edge
"""),
(
"""        property real ghostX: 0
        property int  menuAt: -1    // the piece the menu is about (-1: none)
""",
"""        property real ghostX: 0     // in the bar's dp
        property int  menuAt: -1    // the piece the menu is about (-1: none)
        property int  menuSlot: 0   // where the menu puts a piece in the order
"""),
(
"""                editArea.grab = mouse.x - b[0]
""",
"""                editArea.grab = editArea.x + mouse.x - b[0]
"""),
(
"""            editArea.ghostX = Math.max(0, Math.min(editArea.width - editArea.heldW, mouse.x - editArea.grab))
""",
"""            editArea.ghostX = Math.max(editArea.x, Math.min(editArea.x + editArea.width - editArea.heldW,
                                                            editArea.x + mouse.x - editArea.grab))
"""),
(
"""        onReleased: { control.dil_dragEnd() }
""",
"""        onReleased: { control.dil_dragEnd() }
        // The press taken away (the window left, a popup): no ghost left up.
        onCanceled: { control.dil_dragEnd() }
"""),
(
"""            if mouse.button == Dil.RightButton {
                editArea.menuAt = control.dil_pieceAt(mouse.x)
                pieceMenu.popup(editArea, mouse.x, mouse.y)
""",
"""            if mouse.button == Dil.RightButton {
                editArea.menuAt = control.dil_pieceAt(mouse.x)
                editArea.menuSlot = control.dil_slotAt(mouse.x)
                pieceMenu.popup(editArea, mouse.x, mouse.y)
"""),
(
"""            editArea.menuAt = control.dil_pieceAt(mouse.x)
            control.dil_dragEnd()
""",
"""            editArea.menuAt = control.dil_pieceAt(mouse.x)
            editArea.menuSlot = control.dil_slotAt(mouse.x)
            control.dil_dragEnd()
"""),
(
"""    // A right click (or a long press) on the bar while it is arranged: the
    // piece under it deleted, or a deleted one (or a divider) put right after
    // it -- at the end when it was on no piece.
""",
"""    // A right click (or a long press) on the bar while it is arranged: the
    // piece under it deleted, or a deleted one (or a divider) put right after
    // it -- between the two pieces around it when it was on none.
"""),
(
"""                    onTriggered: { control.dil_editKeys = control.dil_inserted(control.dil_editKeys, editArea.menuAt, modelData) }
""",
"""                    onTriggered: { control.dil_editKeys = control.dil_insertedAt(control.dil_editKeys, editArea.menuSlot, modelData) }
"""),
(
"""            onTriggered: { control.dil_editKeys = control.dil_inserted(control.dil_editKeys, editArea.menuAt, "div") }
""",
"""            onTriggered: { control.dil_editKeys = control.dil_insertedAt(control.dil_editKeys, editArea.menuSlot, "div") }
"""),
]

crlf = "\r\n" in s
for old, new in R:
    if crlf:
        old, new = old.replace("\n", "\r\n"), new.replace("\n", "\r\n")
    n = s.count(old)
    if n != 1:
        sys.exit("match %d for: %s" % (n, old[:70]))
    s = s.replace(old, new)

open(p, "w", encoding="utf-8", newline="").write(s)
print("ok", len(R))
