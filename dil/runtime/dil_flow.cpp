// DIL device runtime: Flow, wrapping positioner.
//
// A file of its own, so a screen with no Flow links none of it.

#include "dil/runtime/dil.h"

#ifdef DIL_PREVIEW
#include "dil/runtime/dil_reflect.h"
#define DIL_COUNT_ARRANGE() (++counters().arranges)
#else
#define DIL_COUNT_ARRANGE() ((void)0)
#endif

namespace dil {

Size Flow::lay(const Ctx& c, float wrap, const Rect* into)
{
    const bool ltr = !top_to_bottom;
    const bool rtl = right_to_left != mirrored_;   // mirrored turns it over again

    // What a child measures against: the extent lines wrap at, along the line,
    // and no limit across it.
    Constraints child;
    if (ltr)
        child.max_w = wrap;
    else
        child.max_h = wrap;

    float along = 0.0f;       // where the next child starts, along its line
    float line  = 0.0f;       // where the current line starts, across the lines
    float thick = 0.0f;       // how thick the current line is so far
    float widest = 0.0f;      // the longest line
    bool  fresh = true;       // nothing on the current line yet
    bool  any   = false;

    int index = -1;
    for (Item* it : children)
    {
        ++index;
        if (!it->laid_out())
            continue;
        const Size  s    = it->measure(c, child);
        const float len  = ltr ? s.w : s.h;
        const float side = ltr ? s.h : s.w;

        if (!positioned(*it, s, !ltr, ltr))
        {
            // Where the next one goes, taking no room and no spacing.
            if (into)
            {
                const float at_x = ltr ? (rtl ? into->right() - along - s.w : into->x + along)
                                       : (rtl ? into->right() - line - s.w : into->x + line);
                const float at_y = ltr ? into->y + line : into->y + along;
                it->resolve_mirror(pass_mirror_, pass_inherit_);
                it->arrange_to(c, Rect{ at_x, at_y, s.w, s.h });
            }
            continue;
        }

        // A child that does not fit starts a new line, unless it is the first on
        // its line, which goes there however long it is.
        if (!fresh && bounded(wrap) && along + len > wrap)
        {
            line  += thick + spacing;
            along  = 0.0f;
            thick  = 0.0f;
            fresh  = true;
        }

        if (into)
        {
            float at_x, at_y;
            if (ltr)
            {
                at_x = rtl ? into->right() - along - s.w : into->x + along;
                at_y = into->y + line;
            }
            else
            {
                at_x = rtl ? into->right() - line - s.w : into->x + line;
                at_y = into->y + along;
            }
            it->resolve_mirror(pass_mirror_, pass_inherit_);
            it->arrange_to(c, shown(it, index, Rect{ at_x, at_y, s.w, s.h }));
        }

        widest = fmaxf(widest, along + len);
        along += len + spacing;
        thick  = fmaxf(thick, side);
        fresh  = false;
        any    = true;
    }

    const float across = any ? line + thick : 0.0f;
    return ltr ? Size{ widest, across } : Size{ across, widest };
}

// Read with no width to measure against, `measure_content()` never wraps
// (`bounded(wrap)` is false), so the base `Item::implicit_size()` -- one
// unconstrained `measure_content(Constraints{})` call -- reports every child
// on one line, however many lines it actually draws once it has a real
// width. A parent that sizes itself from `implicitHeight` (a VerticalLayout
// wrapping a title Label and a Flow of controls, say) then reserves only
// that one-line height, and the Flow's real, wrapped rows draw past it into
// whatever sits below -- the same width-dependent-height problem Text and
// BoxLayout already solve for their own wrapping content, by re-measuring at
// `frame.w` once the item has been arranged at least once. Flow needs the
// same second pass.
//
// Top to bottom, the lines are columns and wrap at the height: re-measured at
// `frame.h`, which says how wide the columns make it. Re-measured at the width,
// a TopToBottom Flow reported one column however many it drew, and a Row
// beside it was drawn over (review 2026-11-21d).
Size Flow::implicit_size(const Ctx& c)
{
    Size s = measure_content(c, Constraints{});
    if (top_to_bottom)
    {
        // The height it gives itself, when it does: known before the first
        // layout, so an implicitWidth read then is already the columns'.
        const bool  own = h_mode == SizeMode::Affine && h_frac == 0.0f && h_off > 0.0f;
        const float at_h = own ? h_off : frame.h;
        if (at_h > 0.0f)
        {
            Constraints at;
            at.max_h = at_h;
            s.w      = measure_content(c, at).w;
        }
    }
    else if (frame.w > 0.0f)
    {
        Constraints at;
        at.max_w = frame.w;
        s.h      = measure_content(c, at).h;
    }
    return implicit_bounded(s);
}

Size Flow::measure_content(const Ctx& c, Constraints con)
{
    const float pl = pad_left(), pr = pad_right(), pt = pad_top(), pb = pad_bottom();
    const float wrap = top_to_bottom
                     ? (bounded(con.max_h) ? fmaxf(0.0f, con.max_h - pt - pb) : kUnbounded)
                     : (bounded(con.max_w) ? fmaxf(0.0f, con.max_w - pl - pr) : kUnbounded);
    const Size s = lay(c, wrap, nullptr);
    return { s.w + pl + pr, s.h + pt + pb };
}

void Flow::arrange(const Ctx& c, Rect final_rect)
{
    DIL_COUNT_ARRANGE();
    frame = final_rect;
    const Rect in = inner(final_rect);
    if (hook)
        hook->scan(c, *this);
    lay(c, top_to_bottom ? in.h : in.w, &in);
    if (hook)
        hook->done();
}

} // namespace dil
