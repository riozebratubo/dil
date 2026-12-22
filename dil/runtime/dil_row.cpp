// DIL device runtime: Row and Column, one-line positioners.
//
// A file of its own, so a screen that writes neither links neither.

#include "dil/runtime/dil.h"

#ifdef DIL_PREVIEW
#include "dil/runtime/dil_reflect.h"
#define DIL_COUNT_ARRANGE() (++counters().arranges)
#else
#define DIL_COUNT_ARRANGE() ((void)0)
#endif

namespace dil {

// Along the line the children are measured with no limit -- a positioner does
// not share out room -- and across it against what the positioner was offered,
// so a child's `height: 100%` in a Row is the Row's height.
Size LinePositioner::measure_content(const Ctx& c, Constraints con)
{
    const bool  horiz = axis == Axis::Horizontal;
    const float pl = pad_left(), pr = pad_right(), pt = pad_top(), pb = pad_bottom();

    Constraints child;
    if (horiz)
        child.max_h = bounded(con.max_h) ? fmaxf(0.0f, con.max_h - pt - pb) : kUnbounded;
    else
        child.max_w = bounded(con.max_w) ? fmaxf(0.0f, con.max_w - pl - pr) : kUnbounded;

    float along = 0.0f, across = 0.0f;
    int   shown = 0;
    for (Item* it : children)
    {
        if (!it->laid_out())
            continue;
        const Size s = it->measure(c, child);
        if (!positioned(*it, s, !horiz, horiz))
            continue;
        along += horiz ? s.w : s.h;
        across = fmaxf(across, horiz ? s.h : s.w);
        ++shown;
    }
    if (shown > 1)
        along += spacing * (float)(shown - 1);

    return horiz ? Size{ along + pl + pr, across + pt + pb }
                 : Size{ across + pl + pr, along + pt + pb };
}

// One after another from the start of the line -- from the right edge, for a
// Row laid out right to left -- each placed across the line by its alignment.
// Across the line, an anchor to the positioner itself says where a child goes,
// as Row and Column let one: a Column's child with
// anchors.horizontalCenter: parent.horizontalCenter is centred. dilc turns the
// anchors it can see into an alignment; these are the ones it cannot -- a
// component's root anchoring itself to whatever holds it,
// created into the positioner while it runs.
static Align cross_align(const Item* it, const Item* self, bool horiz)
{
    const Anchors* a = it->anchors;
    if (!a)
        return it->align;
    auto to_me = [&](const AnchorRef& r) { return r.item && (r.item == self || r.item == anchor_parent()); };
    if (horiz)
    {
        if (to_me(a->vcenter)) return Align::Center;
        if (to_me(a->bottom))  return Align::End;
        if (to_me(a->top))     return Align::Start;
    }
    else
    {
        if (to_me(a->hcenter)) return Align::Center;
        if (to_me(a->right))   return Align::End;
        if (to_me(a->left))    return Align::Start;
    }
    return it->align;
}

// Where an item's baseline is, in screen px, as it was last placed: its own
// (a Text's), else the first one inside it -- a control's is its content
// item's -- else its top.
static float first_baseline(const Item* it)
{
    if (it->baseline() > 0.0f)
        return it->frame.y + it->baseline();
    if (const std::vector<Item*>* kids = it->child_list())
        for (const Item* ch : *kids)
            if (ch && ch->visible)
            {
                const float b = first_baseline(ch);
                if (b > ch->frame.y)
                    return b;
            }
    return it->frame.y;
}

void LinePositioner::arrange(const Ctx& c, Rect final_rect)
{
    DIL_COUNT_ARRANGE();
    frame = final_rect;

    const bool horiz = axis == Axis::Horizontal;
    const Rect in    = inner(final_rect);

    Constraints child;
    if (horiz)
        child.max_h = in.h;
    else
        child.max_w = in.w;

    // layoutDirection, turned over again when mirrored. A Column has none, but
    // mirrored, its anchored children's alignment across it is turned over.
    const bool rtl    = horiz && (right_to_left != mirrored_);
    float      cursor = horiz ? (rtl ? in.right() : in.x) : in.y;

    if (hook)
        hook->scan(c, *this);
    int index = -1;
    for (Item* it : children)
    {
        ++index;
        if (!it->laid_out())
            continue;
        const Size s = it->measure(c, child);
        if (!positioned(*it, s, !horiz, horiz))
        {
            // Where the next one goes, taking no room and no spacing.
            it->resolve_mirror(pass_mirror_, pass_inherit_);
            it->arrange_to(c, horiz ? Rect{ rtl ? cursor - s.w : cursor, in.y, s.w, s.h }
                                    : Rect{ in.x, cursor, s.w, s.h });
            continue;
        }
        if (horiz)
        {
            const float at_x = rtl ? cursor - s.w : cursor;
            it->resolve_mirror(pass_mirror_, pass_inherit_);
            // A child's own y moves it across the line, as a Row leaves it.
            float at_y = align_in(cross_align(it, this, true), in.y, in.h, s.h) + it->y;
            // anchors.baseline on a sibling placed before it: its baseline on
            // that sibling's line.
            if (it->anchors && it->anchors->baseline.item && it->anchors->baseline.item != this &&
                it->anchors->baseline.item->parent == this)
            {
                const Item* sib  = it->anchors->baseline.item;
                const Rect& f    = sib->frame;
                float       line = first_baseline(sib);
                switch (it->anchors->baseline.line)
                {
                case AnchorLine::Top:     line = f.y; break;
                case AnchorLine::Bottom:  line = f.y + f.h; break;
                case AnchorLine::VCenter: line = f.y + f.h * 0.5f; break;
                default: break;
                }
                at_y = line - it->baseline() + it->anchors->baseline_offset;
            }
            it->arrange_to(c, shown(it, index, Rect{ at_x, at_y, s.w, s.h }));
            cursor = rtl ? cursor - s.w - spacing : cursor + s.w + spacing;
        }
        else
        {
            // ...and a child's own x, across a Column. Mirrored, what its
            // anchors said (the alignment dilc read them as, with their margin
            // or offset in x) is turned over, as anchors mirror; a child
            // with none stays where its x says, a Column takes
            // no part in mirroring -- and leaves it.
            // Every child was turned over, and a plain one sat at the right
            // (review 2026-11-05f).
            const Align across = cross_align(it, this, false);
            float       at_x   = align_in(across, in.x, in.w, s.w) + it->x;
            if (mirrored_ && across != Align::Stretch)
                at_x = 2.0f * in.x + in.w - at_x - s.w;
            it->resolve_mirror(pass_mirror_, pass_inherit_);
            it->arrange_to(c, shown(it, index, Rect{ at_x, cursor, s.w, s.h }));
            cursor += s.h + spacing;
        }
    }
    if (hook)
        hook->done();
}

} // namespace dil
