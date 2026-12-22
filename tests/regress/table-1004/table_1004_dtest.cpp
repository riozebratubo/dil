// TableView's current cell, selection, signals and alternating rows, 2026-10-04.
//
//   .\tests\regress\dtest-run.ps1 -Dir table-1004 -Dil table-1004.dil -Cpp table_1004_dtest.cpp -Accessibility
//   (the editor checks find a cell's editor by its role: accessibility on, as it became opt-in)
#include "table-1004.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;
namespace K = dil::keys;

namespace {

using S = Screen<ui::Table1004>;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;   // px == dp: the cells are 100 wide and 30 tall
    return o;
}

// How many cells say `letter`: S selected, C current, E editing, A alternate.
int cells(S& s, const char* letter)
{
    return (int)s.find_all(std::string("text:'") + letter + "'").size();
}

float cx(int column) { return (float)column * 100.0f + 50.0f; }
float cy(int row) { return (float)row * 30.0f + 15.0f; }

void tap(S& s, int row, int column) { s.tap(cx(column), cy(row)); }

bool cell_sel(S& s, int r, int c)
{
    bool on = false;
    s.call_with([&](ui::Table1004& x, const dil::Ctx& ctx) { on = x.fn_isSel(ctx, r, c); });
    return on;
}

bool row_sel(S& s, int r)
{
    bool on = false;
    s.call_with([&](ui::Table1004& x, const dil::Ctx& ctx) { on = x.fn_isRowSel(ctx, r); });
    return on;
}

} // namespace

DIL_TEST(Table1004, a_tap_selects_the_cell_and_makes_it_current)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE(cells(s, "S"), 0);
    EXPECT_COMPARE(cells(s, "-"), 10);

    tap(s, 0, 0);
    EXPECT_COMPARE(cells(s, "S"), 1);
    EXPECT_COMPARE((int)s->curN(), 1);
    EXPECT_COMPARE((int)s->curRow(), 0);
    EXPECT_COMPARE((int)s->curCol(), 0);
    EXPECT_COMPARE((int)s->prevRow(), -1);
    EXPECT_COMPARE((int)s->selN(), 1);
    EXPECT_COMPARE((int)s->viewCurrent(), 0);   // what a binding reads
    EXPECT_COMPARE((int)s->viewSelected(), 1);

    tap(s, 2, 1);
    EXPECT_COMPARE(cells(s, "S"), 1);
    EXPECT_COMPARE((int)s->curRow(), 2);
    EXPECT_COMPARE((int)s->curCol(), 1);
    EXPECT_COMPARE((int)s->prevRow(), 0);
    EXPECT_COMPARE((int)s->viewCurrent(), 2);
}

DIL_TEST(Table1004, behavior_says_whether_a_cell_a_row_or_a_column_is_selected)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_behave(c, 2); });   // SelectRows
    tap(s, 1, 1);
    EXPECT_COMPARE(cells(s, "S"), 2);

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_behave(c, 3); });   // SelectColumns
    tap(s, 1, 1);
    EXPECT_COMPARE(cells(s, "S"), 5);

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_behave(c, 0); });   // SelectionDisabled
    tap(s, 3, 0);
    EXPECT_COMPARE((int)s->curRow(), 3);   // the current cell still moves
    EXPECT_COMPARE(cells(s, "S"), 5);      // and nothing new is selected
}

DIL_TEST(Table1004, ctrl_toggles_and_shift_extends)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");

    tap(s, 0, 0);
    s.key_down(K::Key_Control, K::ControlModifier);
    tap(s, 2, 0);
    EXPECT_COMPARE(cells(s, "S"), 2);
    tap(s, 2, 0);   // a second Ctrl-tap takes it away
    EXPECT_COMPARE(cells(s, "S"), 1);
    s.key_up(K::Key_Control);

    tap(s, 0, 0);
    s.key_down(K::Key_Shift, K::ShiftModifier);
    tap(s, 2, 1);   // from the cell last selected
    EXPECT_COMPARE(cells(s, "S"), 6);
    s.key_up(K::Key_Shift);

    // Ctrl and Shift together add the range to what was there.
    tap(s, 4, 0);
    s.key_down(K::Key_Control, K::ControlModifier);
    s.key_down(K::Key_Shift, K::ControlModifier | K::ShiftModifier);
    tap(s, 3, 1);
    EXPECT_COMPARE(cells(s, "S"), 4);
    s.key_up(K::Key_Shift, K::ControlModifier);
    s.key_up(K::Key_Control);

    // One cell only.
    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_mode(c, 0); });
    tap(s, 0, 0);
    s.key_down(K::Key_Control, K::ControlModifier);
    tap(s, 1, 0);
    EXPECT_COMPARE(cells(s, "S"), 1);
    s.key_up(K::Key_Control);
}

DIL_TEST(Table1004, the_arrow_keys_move_and_extend)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");

    tap(s, 0, 0);   // the table holds the keys once tapped
    s.key(K::Key_Down);
    EXPECT_COMPARE((int)s->curRow(), 1);
    EXPECT_COMPARE(cells(s, "S"), 1);

    s.key(K::Key_Down, K::ShiftModifier);
    EXPECT_COMPARE((int)s->curRow(), 2);
    EXPECT_COMPARE(cells(s, "S"), 2);

    s.key(K::Key_Right);
    EXPECT_COMPARE((int)s->curCol(), 1);
    EXPECT_COMPARE(cells(s, "S"), 1);

    s.key('A', K::ControlModifier);
    EXPECT_COMPARE(cells(s, "S"), 10);

    s.key(K::Key_Up, K::ControlModifier);   // moves the current cell, leaves the selection
    EXPECT_COMPARE((int)s->curRow(), 1);
    EXPECT_COMPARE(cells(s, "S"), 10);

    s.key(K::Key_End, K::ControlModifier);
    EXPECT_COMPARE((int)s->curRow(), 4);
    EXPECT_COMPARE((int)s->curCol(), 1);
    s.key(K::Key_Home);
    EXPECT_COMPARE((int)s->curCol(), 0);

    // Past the edges it stays.
    s.key(K::Key_Left);
    EXPECT_COMPARE((int)s->curCol(), 0);
    s.key(K::Key_Down);
    EXPECT_COMPARE((int)s->curRow(), 4);
}

DIL_TEST(Table1004, methods_select_and_report)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_pick(c, 2, 1); });
    EXPECT_COMPARE(cells(s, "S"), 1);
    bool on = false;
    s.call_with([&](ui::Table1004& x, const dil::Ctx& c) { on = x.fn_isSel(c, 2, 1); });
    EXPECT2(on, "isSelected on the cell picked");
    s.call_with([&](ui::Table1004& x, const dil::Ctx& c) { on = x.fn_isSel(c, 2, 0); });
    EXPECT2(!on, "isSelected on its neighbour");

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_range(c, 0, 0, 1, 1); });
    EXPECT_COMPARE(cells(s, "S"), 4);
    s.call_with([&](ui::Table1004& x, const dil::Ctx& c) { on = x.fn_isRowSel(c, 0); });
    EXPECT2(on, "a row with every cell selected");
    s.call_with([&](ui::Table1004& x, const dil::Ctx& c) { on = x.fn_isRowSel(c, 2); });
    EXPECT2(!on, "a row with none");

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_toggle(c, 0, 0); });
    EXPECT_COMPARE(cells(s, "S"), 3);
    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_wipe(c); });
    EXPECT_COMPARE(cells(s, "S"), 0);
    EXPECT_COMPARE((int)s->viewSelected(), 0);
    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_all(c); });
    EXPECT_COMPARE(cells(s, "S"), 10);
    EXPECT_COMPARE((int)s->viewSelected(), 10);

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_wipe(c); x.fn_setCur(c, 4, 1); });
    EXPECT_COMPARE(cells(s, "C"), 1);
    EXPECT_COMPARE((int)s->curRow(), 4);
}

// Rows removed above move what is selected and the current cell down with them,
// and what was in the rows removed is gone.
DIL_TEST(Table1004, rows_removed_take_the_selection_along)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_behave(c, 2); });
    tap(s, 3, 0);
    EXPECT_COMPARE((int)s->curRow(), 3);

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_dropRow(c, 1); });
    s.settle();
    EXPECT_COMPARE((int)s->viewCurrent(), 2);   // the same row, one higher
    bool on = false;
    s.call_with([&](ui::Table1004& x, const dil::Ctx& c) { on = x.fn_isRowSel(c, 2); });
    EXPECT2(on, "the selected row moved up with it");
    s.call_with([&](ui::Table1004& x, const dil::Ctx& c) { on = x.fn_isRowSel(c, 3); });
    EXPECT2(!on, "and left nothing where it was");

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_dropRow(c, 2); });
    s.settle();
    EXPECT_COMPARE((int)s->viewSelected(), 0);
    // The current row's own row went: the one before it is current, as
    // the selection model has it (review 2026-11-02g; it used to be cleared).
    EXPECT_COMPARE((int)s->viewCurrent(), 1);
    EXPECT_COMPARE((int)s->curRow(), 1);   // currentChanged said so
}

DIL_TEST(Table1004, alternating_rows_say_which_are_alternate)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE(cells(s, "A"), 0);
    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_alternate(c, true); });
    EXPECT_COMPARE(cells(s, "A"), 4);   // rows 1 and 3
    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_alternate(c, false); });
    EXPECT_COMPARE(cells(s, "A"), 0);
}

//-----------------------------------------------------------------------------
// Editing: the second table, `sheet`, whose delegate has a TextField as its
// editDelegate. Its cells are 100 by 30, from y 210; three rows show.
//-----------------------------------------------------------------------------

namespace {

void tap_sheet(S& s, int row, int column) { s.tap(cx(column), 210.0f + cy(row)); }

// Whether a cell's editor is up: the text field is a visible EditableText.
int editors(S& s) { return (int)s.find_all("role:EditableText").size(); }

} // namespace

DIL_TEST(Table1004, a_double_tap_edits_and_return_commits)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE(editors(s), 0);

    tap_sheet(s, 1, 0);
    EXPECT_COMPARE((int)s->startN(), 0);   // one tap selects
    tap_sheet(s, 1, 0);                    // two edit
    s.advance(100);
    EXPECT_COMPARE((int)s->startN(), 1);
    EXPECT_COMPARE(editors(s), 1);

    s.type("x");
    s.key(K::Key_Return);
    s.advance(100);
    EXPECT_COMPARE((int)s->endN(), 1);
    EXPECT2(s->lastCommitted(), "committed");
    EXPECT_COMPARE((int)s->commitRow(), 1);
    EXPECT2(s->committed().find('x') != std::string::npos, "the text typed was the editor's: " + s->committed());
    EXPECT_COMPARE(editors(s), 0);
}

DIL_TEST(Table1004, escape_gives_an_edit_up)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");

    tap_sheet(s, 0, 1);
    tap_sheet(s, 0, 1);
    s.advance(100);
    EXPECT_COMPARE(editors(s), 1);
    s.type("9");
    s.key(K::Key_Escape);
    s.advance(100);
    EXPECT_COMPARE((int)s->endN(), 1);
    EXPECT2(!s->lastCommitted(), "given up, not committed");
    EXPECT_COMPARE((int)s->commitRow(), -9);   // onCommit never ran
    EXPECT_COMPARE(editors(s), 0);
}

DIL_TEST(Table1004, f2_and_triggers_decide_what_edits)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");

    tap_sheet(s, 2, 0);
    s.key(K::Key_F2);   // the current cell, as EditKeyPressed says
    s.advance(100);
    EXPECT_COMPARE((int)s->startN(), 1);
    EXPECT_COMPARE(editors(s), 1);
    s.key(K::Key_Escape);
    s.advance(100);

    // A tap on another cell ends an edit, committing it.
    s.key(K::Key_F2);
    s.advance(100);
    EXPECT_COMPARE(editors(s), 1);
    tap_sheet(s, 1, 1);
    s.advance(100);
    EXPECT_COMPARE(editors(s), 0);
    EXPECT2(s->lastCommitted(), "the tap elsewhere committed");

    // No triggers: nothing a person does edits.
    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_triggers(c, 0); });
    tap_sheet(s, 0, 0);
    tap_sheet(s, 0, 0);
    s.key(K::Key_F2);
    s.advance(100);
    EXPECT_COMPARE(editors(s), 0);

    // SingleTapped: one tap does.
    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_triggers(c, 1); });
    tap_sheet(s, 1, 0);
    s.advance(100);
    EXPECT_COMPARE(editors(s), 1);
}

// edit() from a handler, and a row removed from under the editor.
DIL_TEST(Table1004, edit_from_a_handler_and_a_removed_row)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const int before = (int)s->startN();
    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_edit(c, 1, 1); });
    s.advance(100);
    EXPECT_COMPARE((int)s->startN(), before + 1);
    EXPECT_COMPARE(editors(s), 1);

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_dropRow(c, 1); });
    s.advance(100);
    EXPECT_COMPARE(editors(s), 0);
    EXPECT2(!s->lastCommitted(), "a removed row's edit is given up");
}

// A header's column edge, dragged, resizes the column of the table it follows;
// the header follows the table in turn. A press away from an edge does not.
DIL_TEST(Table1004, a_header_edge_resizes_its_column)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    float w0 = 0.0f, h0 = 0.0f;
    s.call_with([&](ui::Table1004& x, const dil::Ctx& c) { w0 = (float)x.fn_colw(c, 0); h0 = (float)x.fn_hdrw(c, 0); });
    EXPECT2(w0 == 100.0f && h0 == 100.0f, "both start at 100 (got " + std::to_string(w0) + ", " + std::to_string(h0) + ")");

    s.swipe_at(100.0f, 345.0f, 40.0f, 0.0f);   // the edge between column 0 and column 1
    s.advance(100);
    float w1 = 0.0f, h1 = 0.0f, w1b = 0.0f;
    s.call_with([&](ui::Table1004& x, const dil::Ctx& c) {
        w1 = (float)x.fn_colw(c, 0);
        h1 = (float)x.fn_hdrw(c, 0);
        w1b = (float)x.fn_colw(c, 1);
    });
    EXPECT2(fabsf(w1 - 140.0f) < 1.0f, "the table's column 0 is 140 (got " + std::to_string(w1) + ")");
    EXPECT2(fabsf(h1 - 140.0f) < 1.0f, "and the header's (got " + std::to_string(h1) + ")");
    EXPECT2(w1b == 100.0f, "column 1 is as it was");

    // Away from an edge: a press in the middle of a title drags nothing.
    s.swipe_at(60.0f, 345.0f, 30.0f, 0.0f);
    s.advance(100);
    float w2 = 0.0f;
    s.call_with([&](ui::Table1004& x, const dil::Ctx& c) { w2 = (float)x.fn_colw(c, 0); });
    EXPECT2(fabsf(w2 - 140.0f) < 1.0f, "unchanged (got " + std::to_string(w2) + ")");
}

// More than eight ranges (review 2026-11-20): with whole rows the selection
// is asked of sorted runs, otherwise of each range; both say the same.
DIL_TEST(Table1004, many_toggles_answer_the_same_as_few)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_behave(c, 2); });   // SelectRows
    // Rows 0..4 toggled in turn, twelve times: 0,1,2,3,4,0,1,2,3,4,0,1.
    bool want[5] = {};
    for (int i = 0; i < 12; ++i)
    {
        const int r = i % 5;
        s.call_with([r](ui::Table1004& x, const dil::Ctx& c) { x.fn_toggle(c, r, 0); });
        want[r] = !want[r];
    }
    s.frames(1);
    int n = 0;
    for (int r = 0; r < 5; ++r)
    {
        EXPECT_COMPARE(row_sel(s, r), want[r]);
        EXPECT_COMPARE(cell_sel(s, r, 1), want[r]);
        n += want[r] ? 2 : 0;
    }
    EXPECT_COMPARE(cells(s, "S"), n);
    EXPECT_COMPARE(cell_sel(s, 5, 0), false);   // past the rows

    // Cells, not rows: the same twelve toggles on column 1 only.
    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_wipe(c); });
    s.call_with([](ui::Table1004& x, const dil::Ctx& c) { x.fn_behave(c, 1); });   // SelectCells
    bool cell[5] = {};
    for (int i = 0; i < 12; ++i)
    {
        const int r = i % 5;
        s.call_with([r](ui::Table1004& x, const dil::Ctx& c) { x.fn_toggle(c, r, 1); });
        cell[r] = !cell[r];
    }
    s.frames(1);
    for (int r = 0; r < 5; ++r)
    {
        EXPECT_COMPARE(cell_sel(s, r, 1), cell[r]);
        EXPECT_COMPARE(cell_sel(s, r, 0), false);
        EXPECT_COMPARE(row_sel(s, r), false);
    }
}
