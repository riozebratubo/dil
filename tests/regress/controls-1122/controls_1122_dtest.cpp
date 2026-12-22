// Controls review 27 (2026-11-22): the fixes, one suite each.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1122 -Dil controls-1122-probe.dil -Cpp controls_1122_dtest.cpp
#include "controls-1122-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_pathview.h"
#include "dil/runtime/dil_table.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdint.h>

#include <vector>

using dil::test::Screen;
namespace K = dil::keys;
using P = ui::Controls1122Probe;
using S = Screen<P>;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 600.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

// The root's own children of type T, in the order they are written.
template <class T>
std::vector<T*> kids(S& s)
{
    std::vector<T*> out;
    if (const std::vector<dil::Item*>* k = s.root().child_list())
        for (dil::Item* it : *k)
            if (T* t = dynamic_cast<T*>(it))
                out.push_back(t);
    return out;
}

// The table (not its header, which is a TableView too).
dil::TableView* table_of(S& s)
{
    for (dil::TableView* t : kids<dil::TableView>(s))
        if (!dynamic_cast<dil::HorizontalHeaderView*>(t))
            return t;
    return nullptr;
}

void set_cur(S& s, int r, int c)
{
    s.call_with([&](P& x, const dil::Ctx& ctx) { x.fn_setCur(ctx, r, c); });
    s.frames(2);
}

float colw(S& s, int c)
{
    float w = 0.0f;
    s.call_with([&](P& x, const dil::Ctx& ctx) { w = (float)x.fn_colw(ctx, c); });
    return w;
}

} // namespace

// #1: hidden columns (0, 2, 4) and the hidden row (3) are stepped over.
DIL_TEST(R27Table, keys_step_over_hidden_columns_and_rows)
{
    S s(opts());
    s.advance(300);
    set_cur(s, 2, 1);
    EXPECT_COMPARE((int)s->curCol(), 1);

    s.key(K::Key_Right);
    EXPECT_COMPARE((int)s->curCol(), 3);
    s.key(K::Key_Right);   // 4 is hidden and the last: it stays
    EXPECT_COMPARE((int)s->curCol(), 3);
    s.key(K::Key_Left);
    EXPECT_COMPARE((int)s->curCol(), 1);
    s.key(K::Key_Left);    // 0 is hidden: it stays
    EXPECT_COMPARE((int)s->curCol(), 1);

    s.key(K::Key_End);
    EXPECT_COMPARE((int)s->curCol(), 3);
    s.key(K::Key_Home);
    EXPECT_COMPARE((int)s->curCol(), 1);

    s.key(K::Key_Down);    // row 3 is hidden
    EXPECT_COMPARE((int)s->curRow(), 4);
    s.key(K::Key_Up);
    EXPECT_COMPARE((int)s->curRow(), 2);

    s.key(K::Key_End, K::ControlModifier);
    EXPECT_COMPARE((int)s->curRow(), 5);
    EXPECT_COMPARE((int)s->curCol(), 3);
    s.key(K::Key_Home, K::ControlModifier);
    EXPECT_COMPARE((int)s->curRow(), 0);
    EXPECT_COMPARE((int)s->curCol(), 1);

    for (int i = 0; i < 4; ++i)
    {
        s.key(i % 2 ? K::Key_PageUp : K::Key_PageDown);
        EXPECT2(s->curRow() != 3, "a page never lands on the hidden row");
    }
}

DIL_TEST(R27Table, the_first_key_lands_on_the_first_cell_that_shows)
{
    S s(opts());
    s.advance(300);
    set_cur(s, -1, -1);
    s.key(K::Key_Down);
    EXPECT_COMPARE((int)s->curCol(), 1);
}

// #2: mirrored, the columns still run left to right, and so do the keys.
DIL_TEST(R27Table, mirrored_left_and_right_are_not_swapped)
{
    S s(opts());
    s.call_with([](P& x, const dil::Ctx& ctx) { x.fn_flip(ctx, true); });
    s.advance(300);
    set_cur(s, 0, 1);
    s.key(K::Key_Right);
    EXPECT_COMPARE((int)s->curCol(), 3);
    s.key(K::Key_Left);
    EXPECT_COMPARE((int)s->curCol(), 1);
}

// #6: a header's edges found by the binary search, column 0 hidden.
DIL_TEST(R27Header, edges_are_found_past_hidden_columns)
{
    S s(opts());
    s.advance(300);
    EXPECT_COMPARE((int)colw(s, 1), 60);
    s.mouse_drag(60.0f, 175.0f, 90.0f, 175.0f);   // column 1's right edge
    s.advance(100);
    EXPECT_COMPARE((int)colw(s, 1), 90);
    s.mouse_drag(150.0f, 175.0f, 130.0f, 175.0f); // column 3's, now at 150
    s.advance(100);
    EXPECT_COMPARE((int)colw(s, 3), 40);
    EXPECT_COMPARE((int)colw(s, 0), 0);
    s.mouse_drag(30.0f, 175.0f, 50.0f, 175.0f);   // inside column 1: no edge
    s.advance(100);
    EXPECT_COMPARE((int)colw(s, 1), 90);
}

// #4, #5: selectionCount, isRowSelected and isColumnSelected against a cell
// by cell count, through random selections in every behaviour.
DIL_TEST(R27Selection, counts_and_whole_lines_match_cell_by_cell)
{
    S s(opts());
    s.advance(300);
    dil::TableView* t = table_of(s);
    EXPECT2(t != nullptr, "the table");
    if (!t)
        return;
    const int nr = t->rows, nc = t->columns;
    EXPECT_COMPARE(nr, 6);
    EXPECT_COMPARE(nc, 5);

    uint32_t seed = 12345;
    auto rnd = [&](int n) {
        seed = seed * 1664525u + 1013904223u;
        return (int)((seed >> 8) % (uint32_t)n);
    };
    int mismatches = 0, whole_rows = 0, whole_cols = 0;
    for (int trial = 0; trial < 30; ++trial)
    {
        t->selection_behavior = 1 + trial % 3;
        t->selection_mode     = dil::TableView::ExtendedSelection;
        t->clear_selection();
        for (int op = 0; op < 120; ++op)
        {
            const int k = rnd(20);
            if (k == 0)
                t->select_range(rnd(nr), rnd(nc), rnd(nr), rnd(nc), rnd(2) == 0);
            else
                t->select_cell(rnd(nr), rnd(nc), rnd(4));
            int count = 0;
            for (int r = 0; r < nr; ++r)
                for (int c = 0; c < nc; ++c)
                    count += t->is_selected(r, c) ? 1 : 0;
            if (count != t->selection_count())
                ++mismatches;
            for (int r = 0; r < nr; ++r)
            {
                bool all = true;
                for (int c = 0; c < nc; ++c)
                    all = all && t->is_selected(r, c);
                if (all != t->is_row_selected(r))
                    ++mismatches;
                whole_rows += all ? 1 : 0;
            }
            for (int c = 0; c < nc; ++c)
            {
                bool all = true;
                for (int r = 0; r < nr; ++r)
                    all = all && t->is_selected(r, c);
                if (all != t->is_column_selected(c))
                    ++mismatches;
                whole_cols += all ? 1 : 0;
            }
        }
    }
    EXPECT_COMPARE(mismatches, 0);
    EXPECT2(whole_rows > 0 && whole_cols > 0, "the random selections had whole rows and whole columns");
}

// #4: the kept count follows a change to the rows.
DIL_TEST(R27Selection, the_kept_count_follows_new_rows)
{
    S s(opts());
    s.advance(300);
    dil::TableView* t = table_of(s);
    if (!t)
        return;
    t->select_all();
    EXPECT_COMPARE(t->selection_count(), 30);
    s.call_with([](P& x, const dil::Ctx& ctx) { x.fn_addRow(ctx); });
    s.advance(100);
    EXPECT_COMPARE(t->rows, 7);
    EXPECT_COMPARE(t->selection_count(), 35);
    t->select_cell(0, 1, dil::TableView::Toggle);   // SelectCells: one cell off
    EXPECT_COMPARE(t->selection_count(), 34);
}

// #3: a mirrored list's vertical bar is on its left edge; a plain one's on the right.
DIL_TEST(R27ScrollBar, a_mirrored_vertical_bar_is_on_the_left)
{
    S s(opts());
    s.advance(300);
    std::vector<dil::ListView*> lists = kids<dil::ListView>(s);
    EXPECT_COMPARE((int)lists.size(), 2);
    if (lists.size() != 2)
        return;
    dil::Item* rb = lists[0]->bar(true);
    dil::Item* lb = lists[1]->bar(true);
    EXPECT2(rb && lb, "both lists have a bar");
    if (!rb || !lb)
        return;
    const dil::Rect rf = lists[0]->frame, lf = lists[1]->frame;
    EXPECT2(rb->frame.w > 0.0f, "the bar is laid out");
    EXPECT2(rb->frame.x < rf.x + 10.0f, "mirrored: at the left edge");
    EXPECT2(lb->frame.x + lb->frame.w > lf.x + lf.w - 10.0f, "not mirrored: at the right edge");
}

// #7: the rows wanted are found right placement after placement (the flags
// are kept and cleared between them).
DIL_TEST(R27PathView, placements_over_a_big_model_keep_only_what_shows)
{
    S s(opts());
    s.advance(300);
    std::vector<dil::PathView*> paths = kids<dil::PathView>(s);
    EXPECT_COMPARE((int)paths.size(), 1);
    if (paths.empty())
        return;
    dil::PathView* pv = paths[0];
    const int at_start = pv->live_count();
    EXPECT2(at_start > 0 && at_start <= 12, "a few copies");
    EXPECT2(pv->item_at_index(0) != nullptr, "row 0 shows");

    for (int i : { 10000, 19990, 5, 12345 })
    {
        s.call_with([&](P& x, const dil::Ctx& ctx) { x.fn_pathTo(ctx, i); });
        s.advance(100);
        EXPECT2(pv->item_at_index(i) != nullptr, "the row brought to the start has a copy");
        EXPECT2(pv->live_count() <= 12, "and only a few copies are kept");
    }
    EXPECT2(pv->item_at_index(10000) == nullptr, "a row long gone has no copy");
}
