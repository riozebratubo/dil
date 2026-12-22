"""BoxLayout paints and hits only the children it shows.

paint_children()/hit_children() do not ask shows() -- StackLayout hands them
its own list -- so a child an EditableToolBar took out of the row (aside, not
drawn: a piece gone into ⋯) was still drawn and hit where it last was: an app's
⋯ glyph showed at the window's corner. Run once from the repo root.
"""
import sys

CPP = "dil/runtime/dil.cpp"
H = "dil/runtime/dil.h"


def patch(path, pairs):
    s = open(path, "rb").read().decode("utf-8")
    crlf = "\r\n" in s
    s = s.replace("\r\n", "\n")
    for old, new in pairs:
        if s.count(old) != 1:
            sys.exit("%s: expected one match (%d): %r" % (path, s.count(old), old[:80]))
        s = s.replace(old, new)
    if crlf:
        s = s.replace("\n", "\r\n")
    open(path, "wb").write(s.encode("utf-8"))


patch(CPP, [
    ("""void BoxLayout::paint(const Ctx& c)
{
    if (!visible)
        return;

    paint_panel_and(c, children);
}
""", """void BoxLayout::paint(const Ctx& c)
{
    if (!visible)
        return;

    paint_panel_and(c, aside.empty() ? children : shown_kids_());
}

// The children but those taken out of the row (aside, not drawn): what paint
// and hit go through while an EditableToolBar has pieces in ⋯.
const std::vector<Item*>& BoxLayout::shown_kids_()
{
    shown_.clear();
    for (Item* it : children)
        if (shows(it))
            shown_.push_back(it);
    return shown_;
}
"""),
    ("""void BoxLayout::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (!laid_out() || !enabled)
        return;

    // Top down: the last child painted is the one on top.
    hit_self_and(c, children, p, out);
}
""", """void BoxLayout::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (!laid_out() || !enabled)
        return;

    // Top down: the last child painted is the one on top.
    hit_self_and(c, aside.empty() ? children : shown_kids_(), p, out);
}
"""),
])

patch(H, [
    ("""    // Laid out by the row: shown, and neither taken out nor floated.
    bool placed_(const Item* it) const { return it->laid_out() && (aside.empty() || !aside_of(it)); }
""", """    // Laid out by the row: shown, and neither taken out nor floated.
    bool placed_(const Item* it) const { return it->laid_out() && (aside.empty() || !aside_of(it)); }
    // What paint() and hit() go through while some are taken out.
    const std::vector<Item*>& shown_kids_();
    std::vector<Item*>        shown_;
"""),
])
print("patched", CPP, H)
