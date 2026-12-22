// table-test.dil driven the same way table-test.cpp's own
// hand-rolled frame()/tap() did, just registered as DIL_TESTs.
//
// This one could NOT be ported onto dil::test::Screen<T>: table-test.dil
// declares `property bool up: true` (a sort-direction flag), and `up` is a
// reserved name under the current dilc (build\arm64-v8a-demo, 2026-09-26) --
// the same class of finding as dil/README.md:1787 (stage T1) and
// stage5-test.dil (this stage, see stage5_dtest.cpp's own comment).
// tests\runtime-models-views\screen-test.ps1/all-suites.ps1 still pass today only because
// they point at build\arm64-v8a\dilc-host\bin\dilc.exe, a day-older binary
// that predates whatever change added the check. Disclosed rather than
// "fixed" by editing the original .dil; this port compiles table-test.dil
// with that same older dilc, which the raw approach below (no
// --test-hooks/DIL_TEST_HOOKS reflection tables needed) is otherwise fine
// with.
//
// 2026-09-30: no longer. Incremental layout makes generated code tell the
// runtime what it changed (dil::relayout()), so code from an older dilc lays
// out wrong against today's runtime. The property is now `ascendingUp`, and
// the fixture compiles with the current dilc.
//
//   .\tests\runtime-models-views\table-dtest.ps1
#include "table-test.dil.h"

#include "dil/test/dil_test.h"

#include <math.h>

#include <string>
#include <vector>

namespace {

void check(bool ok, const std::string& what)
{
    EXPECT2(ok, what);
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

void same(long got, long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(ui::TableTest& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 300.0f, 1000.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

const std::vector<dil::Item*>& kids(dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it->child_list();
    return k ? *k : none;
}

std::string tree(dil::Item* it)
{
    if (!it)
        return "(none)";
    if (const dil::Text* t = dynamic_cast<dil::Text*>(it))
        return t->text;
    if (!it->child_list())
        return "#";
    std::string out = "[";
    bool first = true;
    for (dil::Item* k : kids(it))
    {
        out += (first ? "" : " ") + tree(k);
        first = false;
    }
    return out + "]";
}

dil::Item* child(ui::TableTest& s, size_t i)
{
    return kids(&s.root())[i];
}

void tap(ui::TableTest& s, const dil::Item* it)
{
    const dil::Rect r = it->frame;
    dil::input::press(1, r.x + 2.0f, r.y + r.h * 0.5f, g_now);
    frame(s);
    dil::input::release(1, r.x + 2.0f, r.y + r.h * 0.5f, g_now);
    frame(s);
    frame(s);
}

struct People : dil::Model<ui::Person>
{
    std::vector<ui::Person> rows;
    int count() const override { return (int)rows.size(); }
    const ui::Person& row(int i) const override { return rows[(size_t)i]; }
};

// A C++ table: rows of cells, `value` row * 10 + column, `note` a letter per row.
struct Sheet : dil::TableModel<ui::Cell>
{
    int rows_ = 4, cols_ = 3;
    std::vector<std::vector<ui::Cell>> cells;

    void fill()
    {
        cells.assign((size_t)rows_, std::vector<ui::Cell>((size_t)cols_));
        for (int r = 0; r < rows_; ++r)
            for (int c = 0; c < cols_; ++c)
            {
                cells[(size_t)r][(size_t)c].value = r * 10 + c;
                cells[(size_t)r][(size_t)c].note  = std::string(1, (char)('a' + r));
            }
    }
    int count() const override { return (int)cells.size(); }
    int column_count() const override { return cols_; }
    const ui::Cell& cell(int r, int c) const override { return cells[(size_t)r][(size_t)c]; }
};

std::string two(int i)
{
    return (i < 10 ? "0" : "") + std::to_string(i);
}

} // namespace

DIL_TEST(Table, table)
{
    ui::TableTest s;
    People        people;
    for (int i = 0; i < 50; ++i)
    {
        ui::Person p;
        p.name = "p" + two(i);
        p.age  = (i * 7) % 60;
        p.team = "t" + std::to_string(i % 3);
        people.rows.push_back(p);
    }
    s.set_people(&people);
    frame(s);
    frame(s);
    frame(s);

    dil::TableView* head  = static_cast<dil::TableView*>(child(s, 1));
    dil::TableView* t     = static_cast<dil::TableView*>(child(s, 2));
    dil::TableView* side  = static_cast<dil::TableView*>(child(s, 4));
    dil::Item*      btns  = child(s, 5);
    dil::TableView* one   = static_cast<dil::TableView*>(child(s, 6));

    same(tree(child(s, 3)), "50x3", "rows and columns");
    same(tree(t->item_at_cell(0, 0)), "[p00]", "cell (0, 0) shows the name");
    same(tree(t->item_at_cell(1, 1)), "[7]", "cell (1, 1) the age");
    same(tree(t->item_at_cell(2, 2)), "[t2]", "cell (2, 2) the team");
    same((long)t->column_width(0), 80, "column 0 from the provider");
    same((long)t->column_width(1), 60, "column 1 from its cells");
    same((long)(t->item_at_cell(1, 0)->frame.x - t->frame.x), 82, "after column 0 and the spacing");
    same((long)(t->item_at_cell(0, 1)->frame.y - t->frame.y), 21, "after row 0 and the spacing");

    // The header: the table's column names, lined up with its columns.
    same(tree(head->item_at_cell(0, 0)), "[name]", "header titles are the columns");
    same(tree(head->item_at_cell(2, 0)), "[team]", "all of them");
    same((long)head->column_width(1), 60, "the header's widths are the table's");
    same((long)head->item_at_cell(1, 0)->frame.x, (long)t->item_at_cell(1, 0)->frame.x, "lined up");

    // The vertical header, with its own delegate: row numbers from 1.
    same(tree(side->item_at_cell(0, 0)), "1", "row numbers");
    same(tree(side->item_at_cell(0, 2)), "3", "counted from 1");
    same((long)side->row_height(1), (long)t->row_height(1), "row heights the table's");

    // Tapping a cell: row, column, the row's field and display.
    tap(s, t->item_at_cell(1, 2));
    same(tree(child(s, 0)), "2,1 p02 14 of 50", "a cell's handler reads its row, column and row");

    // Sorting by a header's title.
    tap(s, head->item_at_cell(1, 0));
    frame(s);
    same(tree(t->item_at_cell(0, 0)), "[p00]", "sorted by age: 0 first");
    same(tree(t->item_at_cell(1, 1)), "[1]", "then 1");
    same(tree(t->item_at_cell(0, 1)), "[p43]", "which is p43");
    tap(s, kids(btns)[4]);
    frame(s);
    same(tree(t->item_at_cell(1, 0)), "[59]", "descending: 59 first");

    // What the provider reads changed: laid out again.
    tap(s, kids(btns)[0]);
    frame(s);
    same((long)t->column_width(0), 120, "the provider's column 0 widened");
    same((long)(t->item_at_cell(1, 0)->frame.x - t->frame.x), 122, "column 1 moved along");
    same((long)head->column_width(0), 120, "and the header followed");

    tap(s, kids(btns)[1]);
    same(tree(child(s, 0)), "cell 0,1", "cellAtPosition");
    tap(s, kids(btns)[2]);
    same(tree(child(s, 0)), "width 60 true", "columnWidth and isColumnLoaded");

    // Positioned: row 40 at the top. The columns are narrower than the view, so
    // column 2 stays where it is.
    tap(s, kids(btns)[3]);
    frame(s);
    const dil::Item* cell = t->item_at_cell(2, 40);
    check(cell != nullptr, "the cell is in view");
    if (cell)
    {
        same((long)(cell->frame.x - t->frame.x), 184, "its column where it was: nothing to scroll");
        same((long)(cell->frame.y - t->frame.y), 0, "at the top");
    }
    frame(s);
    same((long)head->content_x(), (long)t->content_x(), "the header scrolled with it");
    same((long)side->content_y(), (long)t->content_y(), "and the side header");

    // A table of single values: one column.
    same(std::to_string(one->columns), "1", "one column");
    same(tree(one->item_at_cell(0, 2)), "z20", "display, row and column");
}

DIL_TEST(Table, sheet)
{
    ui::TableTest s;
    People        people;
    Sheet         sh;
    sh.fill();
    s.set_people(&people);
    s.set_sheet(&sh);
    frame(s);
    frame(s);
    dil::TableView* t = static_cast<dil::TableView*>(child(s, 7));
    same(std::to_string(t->rows) + "x" + std::to_string(t->columns), "4x3", "the table model's rows and columns");
    same(tree(t->item_at_cell(2, 1)), "12b@12", "cell (2, 1): its fields, row and column");
    tap(s, t->item_at_cell(2, 1));
    same(tree(child(s, 0)), "native 12b", "a native handler's model is the cell tapped");

    // A row inserted: below it the cells move down.
    std::vector<ui::Cell> extra((size_t)sh.cols_);
    for (int c = 0; c < sh.cols_; ++c)
    {
        extra[(size_t)c].value = 90 + c;
        extra[(size_t)c].note  = "z";
    }
    sh.cells.insert(sh.cells.begin() + 1, extra);
    sh.rows_ = 5;
    sh.inserted(1, 1);
    frame(s);
    frame(s);
    same(std::to_string(t->rows), "5", "five rows");
    same(tree(t->item_at_cell(0, 1)), "90z@10", "the inserted row");
    same(tree(t->item_at_cell(2, 2)), "12b@22", "the old row 1, now row 2");

    // A cell changed.
    sh.cells[0][0].value = 7;
    sh.changed(0, 0, ui::Cell::F_value);
    frame(s);
    same(tree(t->item_at_cell(0, 0)), "7a@00", "a changed cell shows it");

    // The columns changed: a reset.
    sh.cols_ = 4;
    sh.fill();
    sh.reset();
    frame(s);
    frame(s);
    same(std::to_string(t->columns), "4", "four columns now");
    same(tree(t->item_at_cell(3, 1)), "13b@13", "the new column's cells");
}
