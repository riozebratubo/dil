// DIL - TableView, and the header views that follow one. Included
// by generated code that writes one.
//
// TableView: a Flickable of cells, a copy of the delegate for each cell in
// view, placed in columns and rows. A column is as wide as its
// columnWidthProvider says, or setColumnWidth set, or -- neither -- the widest
// implicit width of its cells loaded when the column first came into view; a
// row likewise, by height. Those sizes stay until forceLayout(), so
// scrolling never makes a column jump. Cells leaving the view go to a pool and
// come back for the next ones: default, reuseItems true.
//
// A view with a syncView takes that view's column widths and horizontal
// position (syncDirection Dil.Horizontal), its row heights and vertical position
// (Dil.Vertical), or both; moving either moves both. HorizontalHeaderView and
// VerticalHeaderView are TableViews with one row, or one column, synchronised
// to the table they head.
//
// Everything in px. Defined in dil_table.cpp, so a screen with no table links
// none of it.
#pragma once

#include "dil/runtime/dil_view.h"

#include <memory>
#include <string>

namespace dil {

// A table's cells, when they come from C++: rows and columns of Cell, a DIL
// struct or a value. Rows are announced as any model's are -- inserted,
// removed, moved, changed -- and a change to the columns is a reset.
class TableModelBase : public ModelBase
{
public:
    virtual int column_count() const = 0;

    // What a header view shows for a column, or for a row: its number, unless
    // the model says otherwise.
    virtual std::string column_title(int column) const { return std::to_string(column); }
    virtual std::string row_title(int row) const { return std::to_string(row); }
};

template <class Cell>
class TableModel : public TableModelBase
{
public:
    // row in [0, count()), column in [0, column_count()).
    virtual const Cell& cell(int row, int column) const = 0;
};

// Cell (row, column), or a default one when there is none.
template <class Cell>
const Cell& cell_at(const TableModel<Cell>* m, int row, int column)
{
    if (m && row >= 0 && row < m->count() && column >= 0 && column < m->column_count())
        return m->cell(row, column);
    static const Cell fallback{};
    return fallback;
}

template <class Cell>
int column_count_of(const TableModel<Cell>* m)
{
    return m ? m->column_count() : 0;
}

// What generated code hands a TableView: how to count, make, drop and tell the
// copies of its delegate.
struct TableDelegate
{
    void* scope = nullptr;

    int (*row_count)(void* scope)    = nullptr;
    int (*column_count)(void* scope) = nullptr;

    // A copy for a cell, computed once, so it can be measured.
    void* (*make)(void* scope, int row, int column, const Ctx* c) = nullptr;
    void  (*drop)(void* scope, void* copy) = nullptr;
    Item* (*item)(void* copy) = nullptr;

    // A copy now shows another cell; a copy whose row changed.
    void (*index)(void* copy, int row, int column) = nullptr;
    void (*changed)(void* copy, uint64_t fields) = nullptr;

    // A copy set aside, and taken back for another cell. Null: copies leaving
    // are dropped.
    void (*pooled)(void* scope, void* copy) = nullptr;
    void (*reused)(void* scope, void* copy, int row, int column, const Ctx* c) = nullptr;

    // columnWidthProvider and rowHeightProvider, in px: < 0 lets the cells'
    // implicit sizes decide, 0 hides the column or row. Null when not written.
    float (*column_width)(void* scope, int column, const Ctx* c) = nullptr;
    float (*row_height)(void* scope, int row, const Ctx* c) = nullptr;

    // The edit delegate of a cell that is being edited: asked to take focus
    // (`take`) or whether it has it. 1 it has focus, 0 it has not, -1 the copy
    // has no editor. Null when the delegate names no editDelegate.
    int (*editor_focus)(void* copy, bool take) = nullptr;

    // TableView.onCommit of that editor, run when the table commits an edit.
    void (*editor_commit)(void* copy) = nullptr;

    // A DelegateModel's persistedItems: whether a row's cells are kept when
    // they leave the view. Null: none is.
    bool (*persisted)(void* scope, int row) = nullptr;
};

// The pointer handler that selects the cell tapped, and edits it: see TableView.
class TableCellTap;

class TableView : public Flickable
{
public:
    TableView();
    ~TableView() override;

    // ...or the cells changed since they were placed.
    bool placement_stale() const override { return Flickable::placement_stale() || stale_ || copies_stale_; }

    // ---- written by generated bindings ------------------------------------------
    float column_spacing = 0.0f;   // px
    float row_spacing    = 0.0f;
    bool  reuse_items    = true;

    // How many rows and columns, as bindings read them.
    int rows    = 0;
    int columns = 0;

    TableDelegate delegate;

    // syncView and syncDirection: Dil.Horizontal (1), Dil.Vertical (2), or both.
    TableView* sync_view      = nullptr;
    int        sync_direction = 3;

    // ---- the model ------------------------------------------------------------------
    //
    // What happened to the rows, in order; `now` is how many there are after.
    void model_ops(const ModelOp* ops, size_t n, int now);
    void set_rows(int now);
    void set_columns(int now);

    // Asks the providers again and measures the cells in view again.
    void force_layout();

    // A cell's own content changed: the cells are placed again in the next
    // tick, keeping the sizes they have -- touched up, in place (touch_up()).
    void copies_changed()
    {
        copies_stale_ = true;
        want_next_frame();
    }

    // ---- sizes, in px -------------------------------------------------------------------
    float column_width(int column) const;   // as laid out; -1 while it has not been
    float row_height(int row) const;
    void  set_column_width(int column, float px);   // < 0 takes it back
    void  set_row_height(int row, float px);
    void  clear_column_widths();
    void  clear_row_heights();
    float explicit_column_width(int column) const;  // -1 when none was set
    float explicit_row_height(int row) const;
    float implicit_column_width(int column) const;  // the widest cell of it measured; -1
    float implicit_row_height(int row) const;
    bool  is_column_loaded(int column) const;
    bool  is_row_loaded(int row) const;

    // ---- cells ------------------------------------------------------------------------------
    void* copy_at(int row, int column) const;

    // The copy for a row's first cell, made now if it has none: a
    // DelegateModel's create(), as ListView::keep_copy. None before the table
    // has been laid out, or beyond its rows. 2026-12-08.
    void* keep_copy(int row, const Ctx& c);
    Item* item_at_cell(int column, int row) const;

    // The cell under a point, px from the view's top-left; false for none.
    bool cell_at_position(float x, float y, int& column, int& row) const;

    int live_count() const { return (int)live_.size(); }
    int pooled_count() const { return (int)pool_.size(); }

    // TableView.PositionMode, as flags.
    enum Position : int
    {
        AlignLeft = 0x1, AlignRight = 0x2, AlignHCenter = 0x4,
        AlignTop = 0x20, AlignBottom = 0x40, AlignVCenter = 0x80,
        AlignCenter = 0x84, Visible = 0x1000, Contain = 0x2000,
    };

    // Takes effect when the content is next placed.
    void position_view_at_cell(int column, int row, int mode);
    void position_view_at_row(int row, int mode);
    void position_view_at_column(int column, int mode);

    // Different whenever sizes or the cells in view changed: what a synchronised
    // view and polled bindings follow.
    uint32_t layout_serial() const { return layout_serial_; }

    // ---- the current cell and the selection --------------------------------------------
    //
    // These are kept elsewhere in an ItemSelectionModel the app makes and hands over;
    // here the view holds them. A cell is selected by a tap (Shift extends it from
    // the cell last selected, Ctrl adds one or takes one away), by the arrow keys
    // (Shift extends), by Ctrl+A, or by the methods below. What a tap or a key
    // selects is a cell, a whole row or a whole column, as selectionBehavior says.
    // A row inserted or removed above moves them with it; a model reset or a
    // count that did not follow the rows empties them.
    enum SelectionBehavior : int { SelectionDisabled = 0, SelectCells = 1, SelectRows = 2, SelectColumns = 3 };
    enum SelectionMode : int { SingleSelection = 0, ContiguousSelection = 1, ExtendedSelection = 2 };

    // How a selection is changed: replaced by the cell, the cell toggled, or the
    // range from the anchor replaced by / added to the selection.
    enum Select : int { Replace = 0, Toggle = 1, Extend = 2, ExtendAdd = 3 };

    int selection_behavior = SelectCells;
    int selection_mode     = ExtendedSelection;

    int  current_row() const { return cur_r_; }
    int  current_column() const { return cur_c_; }
    bool is_current(int row, int column) const { return row == cur_r_ && column == cur_c_; }
    bool is_selected(int row, int column) const;
    bool is_row_selected(int row) const;
    bool is_column_selected(int column) const;
    bool has_selection() const { return selection_count() > 0; }
    int  selection_count() const;

    // The rows wholly selected, as runs [first, last] in order -- worked out
    // from the selection's ranges, never row by row: what an app with a big
    // model asks instead of is_row_selected() for each of its rows.
    void selected_row_ranges(std::vector<std::pair<int, int>>& out) const;
    // The selection replaced by these whole rows (runs [first, last]); the
    // current cell stays where it is.
    void select_row_ranges(const std::vector<std::pair<int, int>>& runs);

    // Goes up each time the model's notices are taken (model_ops): the rows
    // the selection and the current cell name are the model's own once this
    // has changed since the app's last notice -- until then they are the rows
    // as they were before it.
    uint32_t model_serial() const { return model_serial_; }

    // For an app that tells the model's rows itself and knows what is to be
    // selected after them (a file list re-sorted by a change on disk): once
    // the notices it just sent are taken, the selection is these whole rows
    // and the current row `current_row` (-1 none, -2 left as the notices
    // leave it) -- in the frame they are taken, before any input of that frame.
    void select_rows_after_model(const std::vector<std::pair<int, int>>& runs, int current_row = -2);
    void forget_select_after_model();

    // Different whenever the current cell, the selection or the cell being edited
    // changes: what a delegate's `current`, `selected` and `editing` follow.
    int selection_revision() const { return (int)sel_rev_; }

    void set_current_cell(int row, int column);
    void select_cell(int row, int column, int how = Replace);
    void select_range(int row0, int column0, int row1, int column1, bool add);
    void clear_selection();
    void select_all();

    void (*on_current_changed)(void*, int, int, int, int) = nullptr;   // row, column, then the previous
    void*  current_changed_ctx                            = nullptr;
    void (*on_selection_changed)(void*)                   = nullptr;
    void*  selection_changed_ctx                          = nullptr;

    // ---- a TreeView's -----------------------------------------------------------------------
    //
    // What the view asks of the rows it shows a tree through, with a TreeView
    // only: Left closes the current row, or goes to its parent; Right opens it, or
    // goes to its first child.
    struct TreeHooks
    {
        void* ctx = nullptr;
        int  (*depth)(void* ctx, int row)         = nullptr;
        bool (*has_children)(void* ctx, int row)  = nullptr;
        bool (*expanded)(void* ctx, int row)      = nullptr;
        void (*open)(void* ctx, int row)          = nullptr;
        void (*close)(void* ctx, int row)         = nullptr;
        void (*set_root)(void* ctx, const std::vector<int>& path) = nullptr;
    };
    TreeHooks tree;
    void install_tree(const TreeHooks& h)
    {
        tree = h;
        if (tree.set_root && !root_path_.empty())
            tree.set_root(tree.ctx, root_path_);
    }

    // rootPath: the node whose children are the top level, as a path of child
    // indexes from the top; empty is the whole tree.
    const std::vector<int>& root_path() const { return root_path_; }
    void set_root_path(const std::vector<int>& path)
    {
        if (path == root_path_)
            return;
        root_path_ = path;
        if (tree.set_root)
            tree.set_root(tree.ctx, root_path_);
    }

    // expanded(row, depth) and collapsed(row, recursively): said by the rows.
    void (*on_expanded)(void*, int, int)  = nullptr;
    void*  expanded_ctx                   = nullptr;
    void (*on_collapsed)(void*, int, bool) = nullptr;
    void*  collapsed_ctx                  = nullptr;

    // ---- editing ----------------------------------------------------------------------------
    //
    // editTriggers, as flags. The edit delegate of the cell shows over it
    // while it is edited; Return or Enter commits it and Escape gives it up.
    enum EditTrigger : int { NoEditTriggers = 0, SingleTapped = 1, DoubleTapped = 2, SelectedTapped = 4,
                             EditKeyPressed = 8, AnyKeyPressed = 16 };

    int edit_triggers = DoubleTapped | EditKeyPressed;

    // The cell being edited, or -1. Only a cell whose delegate has an edit
    // delegate can be.
    int  editing_row() const { return edit_r_; }
    int  editing_column() const { return edit_c_; }
    bool is_editing(int row, int column) const { return row == edit_r_ && column == edit_c_; }
    void edit(int row, int column);
    void commit_edit();       // runs the editor's onCommit, then closes it
    void close_editor();      // closes it without
    void (*on_edit_started)(void*, int, int) = nullptr;
    void*  edit_started_ctx                  = nullptr;
    void (*on_edit_finished)(void*, int, int, bool) = nullptr;   // row, column, committed
    void*  edit_finished_ctx                        = nullptr;

    // A cell was activated -- tapped twice, or Return or Enter with it current --
    // and no edit began from it (activated): what opens
    // the row of a file list. With no listener the keys are left alone.
    void (*on_activated)(void*, int, int) = nullptr;   // row, column
    void*  activated_ctx                  = nullptr;

    // Every tap on a cell, after it was selected: `was_selected` when the tap
    // was a plain one (no Shift, no Ctrl), the first of its pair, on a cell
    // that was selected already -- what a file list waits a moment on before
    // it lets the name be typed, in case a second tap makes it an activation.
    void (*on_cell_tapped)(void*, int, int, bool) = nullptr;   // row, column, was_selected
    void*  cell_tapped_ctx                        = nullptr;

    // ---- the look ----------------------------------------------------------------------------
    //
    // alternatingRows: a delegate reads `alternate`, true on every second row.
    bool alternating_rows() const { return alternating_rows_; }
    void set_alternating_rows(bool on)
    {
        if (on == alternating_rows_)
            return;
        alternating_rows_ = on;
        ++sel_rev_;
        want_next_frame();
    }

    // A header's: dragging the edge of a column (or a row) resizes the one it
    // heads in the table it follows.
    bool resizable_columns = false;
    bool resizable_rows    = false;

    // A header selects nothing and resizes by its edges: its handlers, in place
    // of a table's.
    void use_header_handlers(bool horizontal);

    // The key a table hears while it has focus, and the first look at a key an
    // editor inside it would otherwise take (Return and Escape).
    bool key_press(const Ctx& c, KeyEvent& ev) override;
    bool pre_key(const Ctx& c, KeyEvent& ev) override;

    void tick(const Ctx& c) override;
    void paint(const Ctx& c) override;

protected:
    void place_content(const Ctx& c) override;
    bool touch_up(const Ctx& c);

private:
    friend class TableCellTap;
    friend class TableEdgeDrag;

    struct SelOp
    {
        int  r0, r1, c0, c1;   // inclusive; INT_MAX ends are the whole row or column
        bool add;
    };

    void selection_changed();
    void current_changed(int was_row, int was_col);
    void sel_ranges_for(int row, int column, int& r0, int& r1, int& c0, int& c1) const;
    void sel_rows_inserted(int first, int k);
    void sel_rows_removed(int first, int last);
    void sel_clear_all();
    bool tapped(const Ctx& c, Vec2 p, bool second);
    bool move_current(const Ctx& c, const KeyEvent& ev);
    // Whether column (or row) i takes room -- sized to 0 it is hidden; not
    // sized yet, its rules are asked -- and the first from `from` that does,
    // stepping by `dir` (+1 or -1); -1 for none.
    bool shown_(bool column, int i, const Ctx& c);
    int  next_shown_(bool column, int from, int dir, const Ctx& c);
    bool editable(int row, int column) const;
    void finish_edit(bool committed);

    std::vector<SelOp> sel_;
    // is_selected()'s quick way while every range takes whole rows (a list's
    // SelectRows): the rows selected as sorted runs [first, last], found by a
    // binary search. Each range was asked of every cell drawn, so many
    // Ctrl+clicks made every frame slower (review 2026-11-20). Worked out
    // again when the selection, its revision or the table's size changes.
    mutable std::vector<std::pair<int, int>> runs_;
    mutable bool     runs_ok_    = false;
    mutable bool     runs_whole_ = false;
    mutable uint32_t runs_rev_   = 0;
    mutable size_t   runs_n_     = 0;
    mutable int      runs_rows_  = -1, runs_cols_ = -1;
    bool is_selected_slow_(int row, int column) const;
    bool runs_fresh_() const;
    // Whether every cell of row `line` (column, with `column` true) in
    // [0, n) is selected: one cell asked per stretch between the ranges'
    // ends, never one per cell (review 2026-11-22).
    bool line_selected_(bool column, int line) const;
    // selection_count()'s answer, kept until the selection or the size moves:
    // it is a polled binding (selectionCount), asked every poll.
    mutable int      count_     = 0;
    mutable bool     count_ok_  = false;
    mutable uint32_t count_rev_ = 0;
    mutable size_t   count_n_   = 0;
    mutable int      count_rows_ = -1, count_cols_ = -1;
    std::vector<int>   root_path_;
    bool     alternating_rows_ = false;
    int      cur_r_ = -1, cur_c_ = -1;
    int      anc_r_ = -1, anc_c_ = -1;   // where a Shift-extend starts from
    uint32_t sel_rev_ = 0;
    uint32_t model_serial_ = 0;
    bool     after_on_     = false;   // select_rows_after_model() waits for the notices
    int      after_cur_    = -2;
    std::vector<std::pair<int, int>> after_runs_;
    void     take_model_ops(const ModelOp* ops, size_t n, int now);
    int      edit_r_ = -1, edit_c_ = -1;
    int      edit_focus_tries_ = 0;
    bool     edit_had_focus_   = false;
    std::unique_ptr<PointerHandler> tap_;
    std::unique_ptr<PointerHandler> edge_;

    struct Live
    {
        int   row    = 0;
        int   column = 0;
        void* copy   = nullptr;
    };

    struct Axis
    {
        std::vector<float> size;       // resolved px; < 0 not yet
        std::vector<float> fixed;      // set by setColumnWidth / setRowHeight; < 0 none
        std::vector<float> implicit;   // the largest implicit size measured; < 0 none
        std::vector<float> start;      // n + 1 entries
        double known_sum = 0.0;
        int    known_n   = 0;
        float  fallback_scale = 1.0f;   // px per dp, for the size of what was never measured

        // `start` holds what rebuild() last made of these: worked out again
        // only when a size, the count, the spacing or the estimate moved --
        // not on every scroll frame, which used to walk every row
        // (review 2026-11-04).
        bool   dirty         = true;
        float  built_spacing = -1.0f;
        float  built_est     = -1.0f;

        void  resize(int n);
        void  insert(int at, int k);
        void  erase(int first, int last);
        float estimate() const;
        float of(int i) const { return size[(size_t)i] >= 0.0f ? size[(size_t)i] : estimate(); }
        void  set(int i, float px);
        void  rebuild(float spacing);
        int   at(float pos) const;       // the entry a position falls in
        int   before(float end) const;   // the last entry starting before `end`
    };

    int   live_index(int row, int column) const;
    void* obtain(int row, int column, const Ctx& c);
    void  release(size_t at, bool may_pool);
    void  release_all();
    void  restart_rows(int now);
    bool  size_from_rules(bool column, int i, const Ctx& c);
    void  size_from_cells(bool column, int i);
    void  follow_sync(const Ctx& c);
    float target_along(const Axis& a, int i, float extent, float spacing, int mode, bool horizontal,
                       float now) const;

    std::vector<Live>  live_;   // sorted by row, then column
    std::vector<void*> pool_;
    Axis   cols_, rows_;
    bool   counted_        = false;
    bool   stale_          = true;
    bool   remeasure_      = false;
    float  sizes_scale_    = 0.0f;    // the display scale the sizes are in the pixels of
    bool   copies_stale_   = false;   // a cell's own content changed since the cells were placed
    // What the cells were last placed against, for touch_up(): with all of it
    // as it was, the cells' rectangles are too.
    Rect     placed_vp_{};
    uint32_t placed_layout_gen_ = 0;   // 0: never placed
    int      placed_rows_ = -1, placed_columns_ = -1;
    float    placed_cs_ = 0.0f, placed_rs_ = 0.0f;
    bool     placed_mirror_ = false, placed_inherit_ = false;
    int    pending_row_    = -1;
    int    pending_column_ = -1;
    int    pending_mode_   = 0;
    uint32_t layout_serial_ = 0;
    uint32_t seen_sync_     = 0xffffffffu;
};

// A header along the top of a table, one cell per column; or down its side, one
// per row. Each is a TableView of one row or one column, synchronised to the
// table it heads along that axis.
class HorizontalHeaderView : public TableView
{
public:
    HorizontalHeaderView()
    {
        sync_direction = 1;
        use_header_handlers(true);
    }
};

class VerticalHeaderView : public TableView
{
public:
    VerticalHeaderView()
    {
        sync_direction = 2;
        use_header_handlers(false);
    }
};

} // namespace dil
