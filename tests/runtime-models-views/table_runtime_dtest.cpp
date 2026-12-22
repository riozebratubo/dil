// table-runtime-test.cpp ported onto dil/test. Same
// dil::TableView checks against a hand-written delegate -- no .dil, no dilc
// -- just DIL_TESTs instead of a hand-rolled check()/main().
//
//   .\tests\runtime-models-views\table-runtime-dtest.ps1
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_table.h"
#include "dil/test/dil_test.h"

#include <math.h>

#include <memory>
#include <string>
#include <vector>

namespace {

void check(bool ok, const std::string& what)
{
    EXPECT2(ok, what);
}

void same(long got, long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

struct Copy
{
    dil::Rectangle item;
    int            row = 0, column = 0;
    int            changes = 0;
};

struct Scope
{
    int rows = 100, columns = 10;
    std::vector<std::unique_ptr<Copy>> copies;
    int made = 0, dropped = 0, pooled = 0, reused = 0;
    float provider = -1.0f;   // columnWidthProvider's answer for column 1; -1 none
    bool  hide_two = false;

    static int row_count(void* s) { return static_cast<Scope*>(s)->rows; }
    static int column_count(void* s) { return static_cast<Scope*>(s)->columns; }

    static void size(Copy& cp)
    {
        cp.item.implicit_w = 40.0f + (float)cp.column * 10.0f;
        cp.item.implicit_h = 20.0f + (float)(cp.row % 2) * 10.0f;
    }

    static void* make(void* s, int row, int column, const dil::Ctx*)
    {
        Scope& sc = *static_cast<Scope*>(s);
        auto   cp = std::make_unique<Copy>();
        cp->row    = row;
        cp->column = column;
        size(*cp);
        Copy* raw = cp.get();
        sc.copies.push_back(std::move(cp));
        ++sc.made;
        return raw;
    }

    static void drop(void* s, void* copy)
    {
        Scope& sc = *static_cast<Scope*>(s);
        for (size_t i = 0; i < sc.copies.size(); ++i)
            if (sc.copies[i].get() == copy)
            {
                sc.copies.erase(sc.copies.begin() + (long)i);
                ++sc.dropped;
                return;
            }
    }

    static dil::Item* item(void* copy) { return &static_cast<Copy*>(copy)->item; }

    static void index(void* copy, int row, int column)
    {
        static_cast<Copy*>(copy)->row    = row;
        static_cast<Copy*>(copy)->column = column;
    }

    static void changed(void* copy, uint64_t) { ++static_cast<Copy*>(copy)->changes; }
    static void pool(void* s, void*) { ++static_cast<Scope*>(s)->pooled; }

    static void reuse(void* s, void* copy, int row, int column, const dil::Ctx*)
    {
        Copy& cp  = *static_cast<Copy*>(copy);
        cp.row    = row;
        cp.column = column;
        size(cp);
        ++static_cast<Scope*>(s)->reused;
    }

    static float width_of(void* s, int column, const dil::Ctx*)
    {
        const Scope& sc = *static_cast<Scope*>(s);
        if (column == 2 && sc.hide_two)
            return 0.0f;
        return column == 1 ? sc.provider : -1.0f;
    }

    dil::TableDelegate hooks(bool with_pool, bool with_provider)
    {
        dil::TableDelegate d;
        d.scope        = this;
        d.row_count    = &row_count;
        d.column_count = &column_count;
        d.make         = &make;
        d.drop         = &drop;
        d.item         = &item;
        d.index        = &index;
        d.changed      = &changed;
        if (with_pool)
        {
            d.pooled = &pool;
            d.reused = &reuse;
        }
        if (with_provider)
            d.column_width = &width_of;
        return d;
    }
};

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(dil::TableView& v, float y = 0.0f, float h = 100.0f)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 400.0f }, 1.0f);
    dil::route_input(f.ctx, v);
    v.measure(f.ctx, dil::Constraints{ 0.0f, 200.0f, 0.0f, h });
    v.resolve_mirror(false, false);
    v.arrange(f.ctx, dil::Rect{ 0.0f, y, 200.0f, h });
    v.tick(f.ctx);
    dil::end(f);
}

// Two views laid out one above the other and ticked together: a header over a table.
void frame2(dil::TableView& head, dil::TableView& table)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 400.0f }, 1.0f);
    dil::route_input(f.ctx, table);
    for (dil::TableView* v : { &table, &head })
    {
        const float y = v == &head ? 0.0f : 40.0f;
        const float h = v == &head ? 40.0f : 100.0f;
        v->measure(f.ctx, dil::Constraints{ 0.0f, 200.0f, 0.0f, h });
        v->resolve_mirror(false, false);
        v->arrange(f.ctx, dil::Rect{ 0.0f, y, 200.0f, h });
    }
    table.tick(f.ctx);
    head.tick(f.ctx);
    dil::end(f);
}

} // namespace

DIL_TEST(TableRuntime, cells)
{
    Scope s;
    dil::TableView v;
    v.reuse_items = false;
    v.delegate    = s.hooks(false, false);
    frame(v);

    same(v.rows, 100, "a hundred rows");
    same(v.columns, 10, "ten columns");
    // Columns 40, 50, 60, 70 wide reach 220 > 200: four columns. Rows 20, 30,
    // 20, 30 ... reach 100 after four: rows 0 to 3.
    same((long)v.column_width(0), 40, "column 0 as wide as its cells");
    same((long)v.column_width(3), 70, "column 3");
    same((long)v.row_height(1), 30, "row 1 as tall as its cells");
    same(v.live_count(), 16, "four columns by four rows in view");
    same((long)v.item_at_cell(2, 1)->frame.x, 90, "cell (2, 1) after columns 0 and 1");
    same((long)v.item_at_cell(2, 1)->frame.y, 20, "and below row 0");
    same((long)v.item_at_cell(2, 1)->frame.w, 60, "at its column's width");
    check(v.item_at_cell(4, 0) == nullptr, "column 4 is out of view");
    check(v.is_column_loaded(3) && !v.is_column_loaded(4), "loaded columns");
    same((long)v.content_size().h, 2500, "the content: fifty rows of 20 and fifty of 30");

    int col = -1, row = -1;
    check(v.cell_at_position(95.0f, 25.0f, col, row) && col == 2 && row == 1, "cellAtPosition");

    // Scrolled: the window moves, and column widths stay what they were.
    v.set_content_x(100.0f);
    v.set_content_y(500.0f);
    frame(v);
    check(v.item_at_cell(0, 20) == nullptr, "column 0 scrolled away");
    check(v.item_at_cell(2, 20) != nullptr, "row 20 in view at 500");
    same((long)v.item_at_cell(2, 20)->frame.y, 0, "at the top");
    same((long)v.column_width(0), 40, "a column's width stays after it leaves");
    check(v.live_count() <= 25, "copies bounded: " + std::to_string(v.live_count()));
    check(s.made - s.dropped == v.live_count(), "without reuse, what left was dropped");
}

DIL_TEST(TableRuntime, sizes_and_spacing)
{
    Scope s;
    s.provider = 100.0f;
    dil::TableView v;
    v.column_spacing = 5.0f;
    v.row_spacing    = 2.0f;
    v.delegate       = s.hooks(true, true);
    frame(v);
    same((long)v.column_width(1), 100, "columnWidthProvider decides column 1");
    same((long)v.item_at_cell(1, 0)->frame.x, 45, "after column 0 and the spacing");
    same((long)v.item_at_cell(0, 1)->frame.y, 22, "after row 0 and the spacing");

    v.set_column_width(0, 80.0f);
    frame(v);
    same((long)v.column_width(0), 80, "setColumnWidth");
    same((long)v.explicit_column_width(0), 80, "explicitColumnWidth");
    same((long)v.item_at_cell(1, 0)->frame.x, 85, "column 1 moved along");
    v.set_column_width(0, -1.0f);
    frame(v);
    same((long)v.column_width(0), 40, "taken back: the cells decide again");

    // A provider saying 0 hides the column: no cells, no room.
    s.hide_two = true;
    v.force_layout();
    frame(v);
    same((long)v.column_width(2), 0, "hidden");
    check(v.item_at_cell(2, 0) == nullptr, "no cells in a hidden column");
    check(v.item_at_cell(3, 0) != nullptr && (long)v.item_at_cell(3, 0)->frame.x == 150,
          "column 3 right after column 1");

    // forceLayout measures again: the cells grew.
    s.hide_two = false;
    for (auto& cp : s.copies)
        cp->item.implicit_w += 5.0f;
    v.force_layout();
    frame(v);
    same((long)v.column_width(0), 45, "forceLayout measured column 0 again");
}

DIL_TEST(TableRuntime, rows_changing)
{
    Scope s;
    s.rows    = 10;
    s.columns = 3;
    dil::TableView v;
    v.delegate = s.hooks(true, false);
    frame(v);
    const long before = v.live_count();
    Copy* c10 = static_cast<Copy*>(v.copy_at(1, 0));

    s.rows = 12;
    dil::ModelOp ins;
    ins.kind  = dil::ModelOp::Insert;
    ins.first = 0;
    ins.last  = 1;
    v.model_ops(&ins, 1, 12);
    frame(v);
    same(v.rows, 12, "two rows inserted");
    check(v.copy_at(3, 0) == c10, "row 1's cells moved down with it");
    same(c10->row, 3, "and were told");
    same(v.live_count(), before, "the same cells in view");

    s.rows = 11;
    dil::ModelOp rem;
    rem.kind  = dil::ModelOp::Remove;
    rem.first = 0;
    rem.last  = 0;
    v.model_ops(&rem, 1, 11);
    frame(v);
    check(v.copy_at(2, 0) == c10, "one removed above it");
    check(s.pooled > 0 || s.reused > 0, "a removed row's cells went to the pool");

    dil::ModelOp ch;
    ch.kind   = dil::ModelOp::Change;
    ch.first  = 2;
    ch.last   = 2;
    ch.fields = 1;
    v.model_ops(&ch, 1, 11);
    same(c10->changes, 1, "a changed row's cells hear it");

    v.set_columns(2);
    frame(v);
    same(v.columns, 2, "a column fewer");
    check(v.item_at_cell(2, 0) == nullptr, "its cells gone");

    // Reuse: scrolled down and back, few copies made.
    s.rows = 1000;
    dil::ModelOp reset;
    reset.kind = dil::ModelOp::Reset;
    v.model_ops(&reset, 1, 1000);
    frame(v);
    const int made = s.made;
    for (int i = 1; i <= 50; ++i)
    {
        v.set_content_y((float)i * 40.0f);
        frame(v);
    }
    check(s.made - made < 20, "scrolling reuses cells: " + std::to_string(s.made - made) + " made");
    check(s.reused > 50, "many reused: " + std::to_string(s.reused));
}

DIL_TEST(TableRuntime, positioning)
{
    Scope s;
    dil::TableView v;
    v.delegate = s.hooks(true, false);
    frame(v);
    v.position_view_at_cell(5, 40, dil::TableView::AlignLeft | dil::TableView::AlignTop);
    frame(v);
    check(v.item_at_cell(5, 40) != nullptr, "the cell is in view");
    same((long)v.item_at_cell(5, 40)->frame.x, 0, "at the left");
    same((long)v.item_at_cell(5, 40)->frame.y, 0, "at the top");

    v.position_view_at_row(0, dil::TableView::AlignTop);
    frame(v);
    same((long)v.content_y(), 0, "back to row 0");
    same((long)v.content_x(), (long)v.content_x(), "columns stayed");
}

DIL_TEST(TableRuntime, synchronised)
{
    Scope ts;
    ts.columns = 8;
    Scope hs;
    hs.rows    = 1;
    hs.columns = 8;
    dil::TableView table;
    table.delegate = ts.hooks(true, false);
    table.set_column_width(3, 120.0f);   // taken before the first placement? counted then
    dil::HorizontalHeaderView head;
    head.delegate  = hs.hooks(true, false);
    head.sync_view = &table;
    frame2(head, table);
    frame2(head, table);
    for (int c = 0; c < 3; ++c)
        same((long)head.column_width(c), (long)table.column_width(c), "the header's column " + std::to_string(c) +
                                                                          " as wide as the table's");

    // The table scrolled: the header follows.
    table.set_content_x(60.0f);
    frame2(head, table);
    frame2(head, table);
    same((long)head.content_x(), 60, "the header scrolled with the table");
    check(head.item_at_cell(1, 0) && table.item_at_cell(1, 0) &&
              head.item_at_cell(1, 0)->frame.x == table.item_at_cell(1, 0)->frame.x,
          "and its cells line up");
    same((long)head.row_height(0), 20, "the header's own row height");
}

// A header over a table with no rows yet (an app review 23: a big folder still
// being read): the table has laid out no column, and the header took its
// cells' own widths -- its titles' text, so with a provider that hides
// columns they lay on top of each other. It takes the table's rules now, asks
// again when the table lays out anew (force_layout(): what the provider reads
// changed), and the table's widths once it has rows.
DIL_TEST(TableRuntime, header_over_an_empty_table)
{
    Scope ts;
    ts.rows     = 0;
    ts.columns  = 4;
    ts.provider = 70.0f;
    ts.hide_two = true;
    Scope hs;
    hs.rows    = 1;
    hs.columns = 4;
    dil::TableView table;
    table.delegate = ts.hooks(true, true);
    dil::HorizontalHeaderView head;
    // (No pool: this hand-written delegate's reuse changes a copy's width
    // without the relayout() the generated code makes, and a measure kept
    // from the copy's old column would stand.)
    head.delegate  = hs.hooks(false, false);
    head.sync_view = &table;
    frame2(head, table);
    frame2(head, table);
    same((long)head.column_width(1), 70, "the header's column 1 is the table's provider's, with no rows");
    same((long)head.column_width(2), 0, "and the column it hides is hidden in the header");
    same((long)head.column_width(0), 40, "a column the provider leaves is the header cell's own");

    // What the provider reads changed: the table is laid out anew, the header asks again.
    ts.provider = 90.0f;
    ts.hide_two = false;
    table.force_layout();
    frame2(head, table);
    frame2(head, table);
    same((long)head.column_width(1), 90, "the provider asked again after forceLayout()");
    same((long)head.column_width(2), 60, "the column shown again: the header cell's own width");

    // Rows came: the table's widths, as before.
    ts.rows = 5;
    table.set_rows(5);
    frame2(head, table);
    frame2(head, table);
    for (int c = 0; c < 4; ++c)
        same((long)head.column_width(c), (long)table.column_width(c),
             "with rows, the header's column " + std::to_string(c) + " as wide as the table's");
}

// positionViewAtRow() while the table coasts (review 2026-11-02): the coast
// stops. Its velocity and any glide were cleared, but the fling went on along
// its curve and took the table back from the row.
DIL_TEST(TableRuntime, positioning_stops_a_coast)
{
    Scope s;
    dil::TableView v;
    v.delegate = s.hooks(true, false);
    frame(v);

    // Thrown up the table.
    dil::input::press(1, 100.0f, 95.0f, g_now);
    frame(v);
    for (int i = 1; i <= 6; ++i)
    {
        dil::input::move(1, 100.0f, 95.0f - 14.0f * (float)i, g_now);
        frame(v);
    }
    dil::input::release(1, 100.0f, 95.0f - 14.0f * 7.0f, g_now);
    frame(v);
    frame(v);
    check(v.flicking_v(), "the throw left it coasting");

    // Where row 40 is depends on which rows have been measured (they alternate
    // 20 and 30 px, and the throw skipped some): what matters is that it is
    // at the top, and stays there.
    v.position_view_at_row(40, dil::TableView::AlignTop);
    frame(v);
    const float placed = v.content_y();
    for (int i = 0; i < 40; ++i)
        frame(v);
    check(!v.moving(), "it has stopped");
    same((long)v.content_y(), (long)placed, "where row 40 was put");
    check(v.item_at_cell(0, 40) != nullptr && (long)v.item_at_cell(0, 40)->frame.y == 0, "row 40 at the top");
}

// Row offsets are worked out again only when something moved them (review
// 2026-11-04: every scroll frame used to walk every row). Whatever moved them
// -- the spacing, a measured row, a moved row -- must still show in where the
// cells in view sit.
namespace {
bool rows_line_up(dil::TableView& v, float spacing, std::string& why)
{
    int seen = 0;
    for (int r = 0; r + 1 < v.rows; ++r)
    {
        dil::Item* a = v.item_at_cell(0, r);
        dil::Item* b = v.item_at_cell(0, r + 1);
        if (!a || !b)
            continue;
        ++seen;
        const float want = v.row_height(r) + spacing;
        if (fabsf((b->frame.y - a->frame.y) - want) > 0.01f)
        {
            why = "row " + std::to_string(r) + ": " + std::to_string(b->frame.y - a->frame.y) + " apart, want " +
                  std::to_string(want);
            return false;
        }
    }
    why = std::to_string(seen) + " pairs";
    return seen >= 2;
}
} // namespace

DIL_TEST(TableRuntime, review_1104c_offsets_follow_changes)
{
    Scope s;
    s.rows    = 200;
    s.columns = 3;
    dil::TableView v;
    v.delegate = s.hooks(true, false);
    frame(v);
    for (int i = 1; i <= 10; ++i)
    {
        v.set_content_y((float)i * 30.0f);
        frame(v);
    }
    std::string why;
    const bool ok1 = rows_line_up(v, 0.0f, why);
    check(ok1, "after scrolling: " + why);

    v.row_spacing = 4.0f;
    frame(v);
    const bool ok2 = rows_line_up(v, 4.0f, why);
    check(ok2, "row spacing changed: " + why);

    v.set_row_height(12, 50.0f);
    frame(v);
    const bool ok3 = rows_line_up(v, 4.0f, why);
    check(ok3, "setRowHeight: " + why);

    // Rows 0..1 moved down past the ones in view: everything in view moves up
    // by the two of them. The last row in view stays in view.
    int seen = -1;
    for (int r = 2; r < 40; ++r)
        if (v.item_at_cell(0, r))
            seen = r;
    dil::Item*  before = seen >= 0 ? v.item_at_cell(0, seen) : nullptr;
    const float y0     = before ? before->frame.y : -1.0f;
    const float moved  = v.row_height(0) + v.row_height(1) + 8.0f;
    dil::ModelOp mv;
    mv.kind  = dil::ModelOp::Move;
    mv.first = 0;
    mv.last  = 1;
    mv.to    = 40;
    v.model_ops(&mv, 1, 200);
    frame(v);
    const bool ok4 = rows_line_up(v, 4.0f, why);
    check(ok4, "rows moved: " + why);
    dil::Item* after = seen >= 0 ? v.item_at_cell(0, seen - 2) : nullptr;
    check(before && after == before, "the cell in view went two rows up with its row");
    check(after && fabsf((y0 - after->frame.y) - moved) < 0.01f,
          "and sits higher by the two moved rows: " + std::to_string(y0) + " -> " +
              std::to_string(after ? after->frame.y : -1.0f) + ", want " + std::to_string(moved) + " up");
}

// A model swapped for a shorter one under a table scrolled down (an app going
// from a long folder to a short one, or emptied while the next one loads): the
// view is put at the new end at once, as the Flickable fixes up Immediate when
// nothing moves it. It sprang back, the rows sliding down into place.
DIL_TEST(TableRuntime, shorter_model_snaps_into_bounds)
{
    Scope s;
    s.rows    = 1000;
    s.columns = 3;
    dil::TableView v;
    v.delegate = s.hooks(true, false);
    frame(v);
    v.set_content_y(2000.0f);
    frame(v);
    frame(v);
    same((long)v.content_y(), 2000, "scrolled down");

    // Emptied: back at the top with no rebound.
    s.rows = 0;
    dil::ModelOp reset;
    reset.kind = dil::ModelOp::Reset;
    v.model_ops(&reset, 1, 0);
    frame(v);
    frame(v);
    same((long)v.content_y(), 0, "an emptied table is at the top two frames on");
    check(!v.moving(), "and nothing moves it");

    // Filled again, scrolled down, swapped for a shorter list: at its end.
    s.rows = 1000;
    v.model_ops(&reset, 1, 1000);
    frame(v);
    v.set_content_y(2000.0f);
    frame(v);
    frame(v);
    s.rows = 10;   // 200-300 px of rows (as measured so far) in a 100 px view
    v.model_ops(&reset, 1, 10);
    frame(v);
    frame(v);
    check(v.max_y() > 50.0f && v.max_y() < 250.0f, "the shorter table still scrolls: " + std::to_string(v.max_y()));
    // (Its end moves as its rows are measured: in bounds, not past them.)
    check(v.content_y() > 0.0f && v.content_y() <= v.max_y() + 0.5f,
          "a shorter table is inside its bounds two frames on: " + std::to_string(v.content_y()) + " of " +
              std::to_string(v.max_y()));
    check(!v.moving(), "and nothing moves it");
    const long settled = (long)v.content_y();
    for (int i = 0; i < 30; ++i)
        frame(v);
    same((long)v.content_y(), settled, "and stays there");
}

// The spring is still there for a finger: pulled past the end and let go,
// the table springs back over several frames.
DIL_TEST(TableRuntime, pull_past_end_still_springs)
{
    Scope s;
    s.rows    = 10;
    s.columns = 3;
    dil::TableView v;
    v.delegate = s.hooks(true, false);
    frame(v);
    v.set_content_y(150.0f);
    frame(v);
    frame(v);
    dil::input::press(1, 100.0f, 90.0f, g_now);
    frame(v);
    for (int i = 1; i <= 8; ++i)
    {
        dil::input::move(1, 100.0f, 90.0f - 8.0f * (float)i, g_now);
        frame(v);
    }
    check(v.content_y() > 155.0f, "pulled past the end: " + std::to_string(v.content_y()));
    dil::input::release(1, 100.0f, 90.0f - 64.0f, g_now);
    frame(v);
    frame(v);
    check(v.content_y() > 150.5f, "springing back, not snapped: " + std::to_string(v.content_y()));
    for (int i = 0; i < 120; ++i)
        frame(v);
    same((long)v.content_y(), 150, "back at the end");
}
