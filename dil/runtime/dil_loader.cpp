// DIL: Loader. See dil.h.

#include "dil/runtime/dil.h"

namespace dil {

Loader::~Loader()
{
    forget_unreached(this);
}

void Loader::set_loaded(bool has, bool made)
{
    status_ = has ? Ready : Null;
    if (has && made)
    {
        fire_ = true;
        want_next_frame();   // onLoaded runs in a tick
        // ...which a hidden Loader is not given: it says onLoaded anyway.
        tick_if_unreached(this, [](Item& it, const Ctx&) { static_cast<Loader&>(it).fire_loaded(); });
    }
}

// Given a size on an axis, the loaded element takes it; otherwise it keeps its
// own, and the Loader measures to it as an Item measures to its children. A
// layout filling the Loader on an axis (Layout.fillWidth/fillHeight) gives it
// that size as surely as `width:` does, and the loaded item follows it then
// too -- a view swapped by a Loader in a column takes the rest of the column.
// So do anchors that stretch it: `anchors.fill: parent` (or a left and a
// right, a top and a bottom) sizes the Loader, and the loaded item then
// follows the Loader's size -- a whole-window page loaded on demand.
void Loader::arrange(const Ctx& c, Rect final_rect)
{
    const bool anchored_w = anchors && anchors->left.item && anchors->right.item;
    const bool anchored_h = anchors && anchors->top.item && anchors->bottom.item;
    const bool fill_w = w_mode != SizeMode::Content || (layout && layout->fill_w == 1) || anchored_w;
    const bool fill_h = h_mode != SizeMode::Content || (layout && layout->fill_h == 1) || anchored_h;
    if (!fill_w && !fill_h)
    {
        ItemContainer::arrange(c, final_rect);
        return;
    }
    frame = final_rect;
    Constraints child;
    child.max_w     = final_rect.w;
    child.max_h     = final_rect.h;
    child.reference = true;
    for (Item* it : children)
    {
        if (!it->laid_out())
            continue;
        const Size s = it->measure(c, child);
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange_to(c, Rect{ final_rect.x + it->x, final_rect.y + it->y,
                             fill_w ? final_rect.w - it->x : s.w,
                             fill_h ? final_rect.h - it->y : s.h });
    }
}

void Loader::fire_loaded()
{
    if (!fire_)
        return;
    fire_ = false;
    if (on_loaded)
        on_loaded(loaded_ctx);
}

void Loader::tick(const Ctx& c)
{
    fire_loaded();
    ItemContainer::tick(c);
}

} // namespace dil
