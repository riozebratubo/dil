// DIL device runtime: Grid, grid positioner -- not GridLayout, which
// stretches and spans.
//
// A file of its own, so a screen with no Grid links none of it.

#include "dil/runtime/dil.h"

#ifdef DIL_PREVIEW
#include "dil/runtime/dil_reflect.h"
#define DIL_COUNT_ARRANGE() (++counters().arranges)
#else
#define DIL_COUNT_ARRANGE() ((void)0)
#endif

namespace dil {

// A child that takes a cell: one laid out with a width and a height (
// positioners leave the rest out). Read after solve() has measured it.
static bool in_cell(const Item* it)
{
    return it->laid_out() && Positioner::positioned(*it, it->measured(), false, false);
}

int Grid::solve(const Ctx& c)
{
    const Constraints free_box{};
    int               n = 0;
    for (Item* it : children)
        if (it->laid_out() && positioned(*it, it->measure(c, free_box), false, false))
            ++n;

    // The shape: columns if given, then enough rows for everything; else
    // enough columns for the rows given; else four columns.
    // (n - 1) / cols + 1, not (n + cols - 1) / cols: `columns: 2147483647`
    // for "all in one row" overflowed the sum (review 2026-11-14).
    int cols = 4, nrows = 1;
    if (columns > 0)
    {
        cols  = columns;
        nrows = n > 0 ? (n - 1) / cols + 1 : 1;
        if (rows > nrows)
            nrows = rows;
    }
    else if (rows > 0)
    {
        nrows = rows;
        cols  = n > 0 ? (n - 1) / nrows + 1 : 1;
    }
    else
    {
        nrows = n > 0 ? (n - 1) / cols + 1 : 1;
    }
    if (cols < 1)  cols = 1;
    if (nrows < 1) nrows = 1;

    // Left to right, the columns fill before the next row starts; top to
    // bottom, the rows fill before the next column does. Only the tracks that
    // hold something take room.
    int used_c = 0, used_r = 0;
    {
        int k = 0;
        for (Item* it : children)
        {
            if (!in_cell(it))
                continue;
            const int col = top_to_bottom ? k / nrows : k % cols;
            const int row = top_to_bottom ? k % nrows : k / cols;
            if (col + 1 > used_c) used_c = col + 1;
            if (row + 1 > used_r) used_r = row + 1;
            ++k;
        }
    }

    shape_cols_ = cols;
    shape_rows_ = nrows;
    cols_.assign((size_t)used_c, Track{});
    rows_.assign((size_t)used_r, Track{});

    int k = 0;
    for (Item* it : children)
    {
        if (!in_cell(it))
            continue;
        const int  col = top_to_bottom ? k / nrows : k % cols;
        const int  row = top_to_bottom ? k % nrows : k / cols;
        const Size s   = it->measured();
        cols_[(size_t)col].size = fmaxf(cols_[(size_t)col].size, s.w);
        rows_[(size_t)row].size = fmaxf(rows_[(size_t)row].size, s.h);
        ++k;
    }

    const float gap_x = column_spacing >= 0.0f ? column_spacing : spacing;
    const float gap_y = row_spacing >= 0.0f ? row_spacing : spacing;
    float at = 0.0f;
    for (Track& t : cols_)
    {
        t.pos = at;
        at += t.size + gap_x;
    }
    at = 0.0f;
    for (Track& t : rows_)
    {
        t.pos = at;
        at += t.size + gap_y;
    }
    return n;
}

Size Grid::measure_content(const Ctx& c, Constraints)
{
    solve(c);
    const float gap_x = column_spacing >= 0.0f ? column_spacing : spacing;
    const float gap_y = row_spacing >= 0.0f ? row_spacing : spacing;

    float w = 0.0f, h = 0.0f;
    if (!cols_.empty())
        w = cols_.back().pos + cols_.back().size;
    if (!rows_.empty())
        h = rows_.back().pos + rows_.back().size;
    (void)gap_x;
    (void)gap_y;
    return { w + pad_left() + pad_right(), h + pad_top() + pad_bottom() };
}

// Each child in its cell at its own size, placed inside the cell by the grid's
// item alignments. Right to left, the columns run from the right edge.
void Grid::arrange(const Ctx& c, Rect final_rect)
{
    DIL_COUNT_ARRANGE();
    frame = final_rect;
    solve(c);

    const Rect in = inner(final_rect);
    const int  cols  = shape_cols_;
    const bool rtl   = right_to_left != mirrored_;   // mirrored turns it over again
    const int  nrows = shape_rows_;

    if (hook)
        hook->scan(c, *this);
    int k     = 0;
    int index = -1;
    for (Item* it : children)
    {
        ++index;
        if (!it->laid_out())
            continue;
        if (!in_cell(it))
        {
            // At the corner, taking no cell.
            it->resolve_mirror(pass_mirror_, pass_inherit_);
            it->arrange_to(c, Rect{ in.x, in.y, it->measured().w, it->measured().h });
            continue;
        }
        const int    col  = top_to_bottom ? k / nrows : k % cols;
        const int    row  = top_to_bottom ? k % nrows : k / cols;
        const Track& ct   = cols_[(size_t)col];
        const Track& rt   = rows_[(size_t)row];
        const Size   s    = it->measured();

        // Right to left is the grid turned over, so the item alignment inside a
        // cell turns over with it, as effective alignment does.
        float at_x = align_in(h_item_align, in.x + ct.pos, ct.size, s.w);
        if (rtl)
            at_x = 2.0f * in.x + in.w - at_x - s.w;
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange_to(c, shown(it, index, Rect{ at_x, align_in(v_item_align, in.y + rt.pos, rt.size, s.h),
                                              s.w, s.h }));
        ++k;
    }
    if (hook)
        hook->done();
}

} // namespace dil
