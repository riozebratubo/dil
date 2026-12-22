// DIL device runtime: StackLayout, the pages-in-one-place layout.
//
// A file of its own, so a screen with no StackLayout links none of it.

#include "dil/runtime/dil.h"

#ifdef DIL_PREVIEW
#include "dil/runtime/dil_reflect.h"
#define DIL_COUNT_ARRANGE() (++counters().arranges)
#else
#define DIL_COUNT_ARRANGE() ((void)0)
#endif

namespace dil {

// A Timer takes no part in layout, so it is not a page and does not count.
Item* StackLayout::current() const
{
    int k = 0;
    for (Item* it : children)
    {
        if (it->no_layout)
            continue;
        if (k == current_index)
            return it;
        ++k;
    }
    return nullptr;
}

int StackLayout::count() const
{
    int k = 0;
    for (const Item* it : children)
        if (!it->no_layout)
            ++k;
    return k;
}

// As big as the largest child, shown or not, so switching pages does not move
// whatever is around the stack.
Size StackLayout::measure_content(const Ctx& c, Constraints con)
{
    Constraints child;
    child.max_w = con.max_w;
    child.max_h = con.max_h;

    float w = 0.0f, h = 0.0f;
    for (Item* it : children)
    {
        if (!it->laid_out())
            continue;
        const Size s = it->measure(c, child);
        w = fmaxf(w, s.w);
        h = fmaxf(h, s.h);
    }
    return { w, h };
}

Size StackLayout::implicit_size(const Ctx& c)
{
    Size s = measure_content(c, Constraints{});
    if (frame.w > 0.0f)
    {
        Constraints at;
        at.max_w = frame.w;
        s.h      = measure_content(c, at).h;
    }
    return implicit_bounded(s);
}

void StackLayout::arrange(const Ctx& c, Rect final_rect)
{
    DIL_COUNT_ARRANGE();
    frame = final_rect;

    Constraints child;
    child.max_w = final_rect.w;
    child.max_h = final_rect.h;
    // Only the page shown: another keeps its marks until it
    // is shown, when writing currentIndex brings the stack back here.
    Item* const shown = current();
    for (Item* it : children)
    {
        if (!it->laid_out() || (it != shown && !it->no_layout))
            continue;
        it->measure(c, child);
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange_to(c, final_rect);
    }
}

void StackLayout::paint(const Ctx& c)
{
    if (!visible)
        return;
    paint_panel(c);

    Item* const shown = current();
    if (!shown || !shown->laid_out())
        return;
    if (clip)
        c.dl->push_clip(frame.tl(), frame.br());
    shown->render(c);
    if (clip)
        c.dl->pop_clip();
}

// Only the page shown moves on its own: pages share one rect, and a hidden
// ScrollView would otherwise follow a drag on the page in front. A Timer ticks
// wherever it is.
void StackLayout::tick(const Ctx& c)
{
    Item* const shown = current();
    // By index: a ticked handler may create into the stack (review 2026-11-02f).
    for (size_t i = 0; i < children.size(); ++i)
        if (Item* const it = children[i]; it->visible && (it == shown || it->no_layout))
            it->tick(c);
}

void StackLayout::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (!laid_out() || !enabled)
        return;
    if (!clip || frame.contains(p))
        if (Item* const shown = current())
            shown->hit_at(c, p, out);
    hit_self(p, out);
}

} // namespace dil
