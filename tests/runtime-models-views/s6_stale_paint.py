"""v9 stage 6 fix, found on the device ("Pure virtual function called" in
Item::render, with stress on): a row removal dropped the section labels in its
range without taking their items out of the view's children, and a change
applied after the tick -- the stress timer's -- was painted before the view
placed its content again. Before this stage a full layout ran after every
change and hid both.

A dropped label now leaves the children at once, and a ListView, a PathView or
a TableView whose rows changed since it was placed places them before it
paints."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

c = Patch('dil/runtime/dil_view.cpp')
c.rep(r'''        case ModelOp::Remove:
            if (hd.row >= op.first && hd.row <= op.last)
            {
                if (delegate.drop_section)
                    delegate.drop_section(delegate.scope, hd.copy);
                heads_.erase(heads_.begin() + (long)i);
            }''', r'''        case ModelOp::Remove:
            if (hd.row >= op.first && hd.row <= op.last)
            {
                // Out of the children now: this frame may be painted before
                // the content is placed again.
                if (delegate.section_item)
                {
                    const Item* it = delegate.section_item(hd.copy);
                    for (size_t k = children.size(); k-- > 0;)
                        if (children[k] == it)
                            children.erase(children.begin() + (long)k);
                }
                if (delegate.drop_section)
                    delegate.drop_section(delegate.scope, hd.copy);
                heads_.erase(heads_.begin() + (long)i);
            }''')
c.rep(r'''void ListView::paint(const Ctx& c)
{
    if (transitions)''', r'''void ListView::paint(const Ctx& c)
{
    // Rows changed after this frame's tick -- a timer's handler, applied in the
    // recompute after it: placed now, so nothing is painted where it was.
    if (visible && stale_ && (viewport_.w > 0.0f || viewport_.h > 0.0f))
        replace_now(c);
    if (transitions)''')
c.save()

p = Patch('dil/runtime/dil_pathview.h')
p.rep(r'''    void arrange(const Ctx& c, Rect final_rect) override;
    void tick(const Ctx& c) override;''', r'''    void arrange(const Ctx& c, Rect final_rect) override;
    void tick(const Ctx& c) override;
    void paint(const Ctx& c) override;''')
p.save()
q = Patch('dil/runtime/dil_pathview.cpp')
q.rep(r'''void PathView::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{''', r'''void PathView::paint(const Ctx& c)
{
    // Rows changed after this frame's tick: placed before they are painted.
    if (visible && stale_ && (frame.w > 0.0f || frame.h > 0.0f))
        place(c);
    ItemContainer::paint(c);
}

void PathView::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{''')
q.save()

t = Patch('dil/runtime/dil_table.h')
t.rep(r'''    void tick(const Ctx& c) override;

protected:
    void place_content(const Ctx& c) override;''', r'''    void tick(const Ctx& c) override;
    void paint(const Ctx& c) override;

protected:
    void place_content(const Ctx& c) override;''')
t.save()
u = Patch('dil/runtime/dil_table.cpp')
u.rep(r'''void TableView::tick(const Ctx& c)
{''', r'''void TableView::paint(const Ctx& c)
{
    // Rows changed after this frame's tick: placed before they are painted.
    if (visible && stale_ && (viewport_.w > 0.0f || viewport_.h > 0.0f))
        replace_now(c);
    Flickable::paint(c);
}

void TableView::tick(const Ctx& c)
{''')
u.save()
print('ok')
