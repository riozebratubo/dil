// DIL - TableView. See dil_table.h.

#include "dil/runtime/dil_table.h"
#if defined(DIL_HOOKS)
#include "dil/runtime/dil_reflect.h"   // counters(): what a placement cost
#endif

#include <algorithm>
#include <iterator>
#include <cmath>
#include <limits>

namespace dil {

namespace {

// However many cells a placement works out, it makes no more than this many
// rows or columns of them.
const int kMaxSpan = 512;

// What an axis counts a size it has never measured as, in dp, before it has
// measured any.
const float kFallback = 50.0f;

// A selection's end that is the whole row or the whole column.
const int kAll = std::numeric_limits<int>::max();

// How near an edge a header's press has to be to take it, in dp.
const float kEdgeSlop = 6.0f;

} // namespace

//-----------------------------------------------------------------------------
// The pointer: a tap selects, and a header's edge resizes
//-----------------------------------------------------------------------------

// A press that lifts without having travelled: the cell under it is selected, and
// edited if editTriggers says so. It hears the press passively and takes nothing,
// so a delegate's own MouseArea wins the tap and a flick still scrolls.
class TableCellTap final : public PointerHandler
{
public:
    explicit TableCellTap(TableView& t) : PointerHandler(Kind::Tap), t_(t) {}

    void handle_press(const Ctx&, EventPoint& p) override
    {
        if (point_ >= 0)
            return;
        point_ = p.id;
        grab_passive(p);
    }

    void handle_move(const Ctx& c, EventPoint& p) override
    {
        if (p.id != point_)
            return;
        const float t = drag_threshold(c);
        if (p.distance_from_press() > t)
        {
            point_ = -1;
            ungrab(p);
        }
    }

    void handle_release(const Ctx& c, EventPoint& p) override
    {
        if (p.id != point_)
            return;
        point_ = -1;
        if (p.distance_from_press() > drag_threshold(c) || !contains(p.pos))
            return;
        // Two taps close together, in one place: a double tap.
        const float slop   = drag_threshold(c) * 2.0f;
        const float dx     = p.pos.x - last_x_, dy = p.pos.y - last_y_;
        const bool  second = dx * dx + dy * dy <= slop * slop && (c.time - last_time_) <= 0.4;
        last_time_         = second ? -1.0e9 : c.time;
        last_x_            = p.pos.x;
        last_y_            = p.pos.y;
        t_.tapped(c, t_.to_local(p.pos), second);   // in the table's own coordinates
    }

    void handle_cancel(const Ctx&, EventPoint& p) override
    {
        if (p.id == point_)
            point_ = -1;
    }

private:
    TableView& t_;
    int32_t    point_     = -1;
    double     last_time_ = -1.0e9;
    float      last_x_ = 0.0f, last_y_ = 0.0f;
};

// A header's edge, dragged: the column (or row) before it is resized. Sizes it
// sets go to the table the header follows, which the header takes them back
// from; a header with no table sets its own.
class TableEdgeDrag final : public PointerHandler
{
public:
    TableEdgeDrag(TableView& t, bool horizontal) : PointerHandler(Kind::Drag), t_(t), horizontal_(horizontal)
    {
        item_like = true;
        // The header scrolls too, and once the drag has gone past its threshold
        // it would take the point: this one keeps what it grabbed, as a
        // MouseArea with preventStealing does.
        grab_permissions = CanTakeOverFromAnything;
    }

    void handle_press(const Ctx& c, EventPoint& p) override
    {
        if (point_ >= 0 || !(horizontal_ ? t_.resizable_columns : t_.resizable_rows))
            return;
        const int at = edge_at(c, p.pos);
        if (at < 0 || !grab_exclusive(c, p))
            return;
        point_ = p.id;
        index_ = at;
        start_ = horizontal_ ? t_.cols_.of(at) : t_.rows_.of(at);
        from_  = horizontal_ ? p.pos.x : p.pos.y;
        p.accepted = true;
    }

    void handle_move(const Ctx& c, EventPoint& p) override
    {
        if (p.id != point_)
            return;
        TableView& to = t_.sync_view ? *t_.sync_view : t_;
        const float w = std::max(1.0f, start_ + (horizontal_ ? p.pos.x : p.pos.y) - from_);
        if (horizontal_)
            to.set_column_width(index_, w);
        else
            to.set_row_height(index_, w);
        (void)c;
    }

    void handle_release(const Ctx&, EventPoint& p) override
    {
        if (p.id == point_)
            point_ = -1;
    }

    void handle_cancel(const Ctx&, EventPoint& p) override
    {
        if (p.id == point_)
            point_ = -1;
    }

    // The resize arrows on an edge that can be dragged, and while one is.
    int cursor_at(const Ctx& c, Vec2 at) const override
    {
        if (cursor_shape >= 0)
            return cursor_shape;
        if (!(horizontal_ ? t_.resizable_columns : t_.resizable_rows))
            return -1;
        if (point_ < 0 && edge_at(c, at) < 0)
            return -1;
        return horizontal_ ? 12 : 11;   // Dil.SplitHCursor, Dil.SplitVCursor
    }

private:
    // The column whose right edge, or the row whose bottom edge, the point is
    // on; -1 for none.
    int edge_at(const Ctx& c, Vec2 at) const
    {
        const TableView::Axis& a = horizontal_ ? t_.cols_ : t_.rows_;
        const float            n = horizontal_ ? (float)t_.columns : (float)t_.rows;
        const float pos = horizontal_ ? at.x - t_.viewport_.x + t_.h_.pos : at.y - t_.viewport_.y + t_.v_.pos;
        const float slop = kEdgeSlop * (c.scale > 0.0f ? c.scale : 1.0f);
        const int   count = (int)n;
        if (count <= 0 || a.size.size() < (size_t)count || a.start.size() < (size_t)count + 1)
            return -1;
        // The edges never go back (each entry starts where the one before
        // ended, past the spacing), so the first within reach is found by a
        // binary search, then the walk goes on only while one can be. It
        // walked from the first column (or row) every press (review
        // 2026-11-22).
        int lo = 0, hi = count;
        while (lo < hi)
        {
            const int mid = lo + (hi - lo) / 2;
            if (a.start[(size_t)mid] + a.of(mid) < pos - slop)
                lo = mid + 1;
            else
                hi = mid;
        }
        for (int k = lo; k < count; ++k)
        {
            if (a.size[(size_t)k] == 0.0f)
                continue;
            const float edge = a.start[(size_t)k] + a.of(k);
            if (std::fabs(pos - edge) <= slop)
                return k;
            if (edge > pos + slop)
                break;
        }
        return -1;
    }

    TableView& t_;
    bool       horizontal_;
    int32_t    point_ = -1;
    int        index_ = -1;
    float      start_ = 0.0f, from_ = 0.0f;
};

//-----------------------------------------------------------------------------
// One axis: columns across, or rows down
//-----------------------------------------------------------------------------

void TableView::Axis::resize(int n)
{
    dirty = true;
    n = std::max(n, 0);
    while ((int)size.size() > n)
    {
        set((int)size.size() - 1, -1.0f);
        size.pop_back();
    }
    size.resize((size_t)n, -1.0f);
    fixed.resize((size_t)n, -1.0f);
    implicit.resize((size_t)n, -1.0f);
    start.resize((size_t)n + 1, 0.0f);
}

void TableView::Axis::insert(int at, int k)
{
    dirty = true;
    size.insert(size.begin() + at, (size_t)k, -1.0f);
    fixed.insert(fixed.begin() + at, (size_t)k, -1.0f);
    implicit.insert(implicit.begin() + at, (size_t)k, -1.0f);
    start.resize(size.size() + 1, 0.0f);
}

void TableView::Axis::erase(int first, int last)
{
    dirty = true;
    for (int i = first; i <= last; ++i)
        set(i, -1.0f);
    size.erase(size.begin() + first, size.begin() + last + 1);
    fixed.erase(fixed.begin() + first, fixed.begin() + last + 1);
    implicit.erase(implicit.begin() + first, implicit.begin() + last + 1);
    start.resize(size.size() + 1, 0.0f);
}

float TableView::Axis::estimate() const
{
    return known_n > 0 ? (float)(known_sum / known_n) : kFallback * fallback_scale;
}

void TableView::Axis::set(int i, float px)
{
    float& s = size[(size_t)i];
    if (s != px)
        dirty = true;
    if (s >= 0.0f)
    {
        known_sum -= s;
        --known_n;
    }
    s = px;
    if (s >= 0.0f)
    {
        known_sum += s;
        ++known_n;
    }
}

void TableView::Axis::rebuild(float spacing)
{
    const size_t n   = size.size();
    const float  est = estimate();
    if (!dirty && spacing == built_spacing && est == built_est && start.size() == n + 1)
        return;
    dirty         = false;
    built_spacing = spacing;
    built_est     = est;
    start.resize(n + 1);
    float at = 0.0f;
    for (size_t i = 0; i < n; ++i)
    {
        start[i] = at;
        const float s = size[i] >= 0.0f ? size[i] : est;
        if (s > 0.0f)
            at += s + spacing;
    }
    start[n] = n > 0 ? std::max(0.0f, at - spacing) : 0.0f;
}

int TableView::Axis::at(float pos) const
{
    const int n = (int)size.size();
    if (n == 0)
        return 0;
    const auto it = std::upper_bound(start.begin(), start.begin() + n, pos);
    const int  i  = (int)(it - start.begin()) - 1;
    return i < 0 ? 0 : (i >= n ? n - 1 : i);
}

int TableView::Axis::before(float end) const
{
    const int n = (int)size.size();
    if (n == 0)
        return -1;
    const auto it = std::lower_bound(start.begin(), start.begin() + n, end);
    const int  i  = (int)(it - start.begin()) - 1;
    return i < 0 ? 0 : (i >= n ? n - 1 : i);
}

//-----------------------------------------------------------------------------
// Copies
//-----------------------------------------------------------------------------

TableView::TableView()
{
    flickable_direction = Direction::Auto;
    tap_.reset(new TableCellTap(*this));
    tap_->attach(*this);
}

TableView::~TableView() = default;

void TableView::use_header_handlers(bool horizontal)
{
    tap_.reset();
    edge_.reset(new TableEdgeDrag(*this, horizontal));
    edge_->attach(*this);
}

int TableView::live_index(int row, int column) const
{
    const auto it = std::lower_bound(live_.begin(), live_.end(), std::make_pair(row, column),
                                     [](const Live& l, const std::pair<int, int>& k) {
                                         return l.row < k.first || (l.row == k.first && l.column < k.second);
                                     });
    return (it != live_.end() && it->row == row && it->column == column) ? (int)(it - live_.begin()) : -1;
}

void* TableView::obtain(int row, int column, const Ctx& c)
{
    void* copy = nullptr;
    if (!pool_.empty() && delegate.reused)
    {
        copy = pool_.back();
        pool_.pop_back();
        AnimSnapScope snap;   // its controls take the new row's look at once (dil_view.cpp's obtain)
        delegate.reused(delegate.scope, copy, row, column, &c);
    }
    else if (delegate.make)
    {
        copy = delegate.make(delegate.scope, row, column, &c);
    }
    if (!copy)
        return nullptr;
    Live l;
    l.row    = row;
    l.column = column;
    l.copy   = copy;
    const auto it = std::lower_bound(live_.begin(), live_.end(), l, [](const Live& a, const Live& b) {
        return a.row < b.row || (a.row == b.row && a.column < b.column);
    });
    live_.insert(it, l);

    // What it would like to be: the column and the row it is in are at least
    // that, if they are sized by their cells.
    if (delegate.item)
    {
        const Size s = delegate.item(copy)->measure(c, Constraints{});
        float& w = cols_.implicit[(size_t)column];
        float& h = rows_.implicit[(size_t)row];
        w = std::max(w, s.w);
        h = std::max(h, s.h);
    }
    return copy;
}

void* TableView::keep_copy(int row, const Ctx& c)
{
    if (row < 0 || row >= rows || columns <= 0 || (size_t)row >= rows_.implicit.size() || cols_.implicit.empty())
        return nullptr;
    if (void* have = copy_at(row, 0))
        return have;
    void* copy = obtain(row, 0, c);
    stale_ = true;   // placed with the others in the next tick
    want_next_frame();
    return copy;
}

void TableView::release(size_t at, bool may_pool)
{
    void* copy = live_[at].copy;
    live_.erase(live_.begin() + (long)at);
    if (delegate.item)
    {
        const Item* it = delegate.item(copy);
        for (size_t i = children.size(); i-- > 0;)
            if (children[i] == it)
            {
                repaint(this);   // a delegate let go (P1)
                children.erase(children.begin() + (long)i);
            }
    }
    if (may_pool && reuse_items && delegate.pooled && delegate.reused)
    {
        delegate.pooled(delegate.scope, copy);
        pool_.push_back(copy);
    }
    else if (delegate.drop)
    {
        delegate.drop(delegate.scope, copy);
    }
}

void TableView::release_all()
{
    while (!live_.empty())
        release(live_.size() - 1, true);
}

void* TableView::copy_at(int row, int column) const
{
    const int at = live_index(row, column);
    return at >= 0 ? live_[(size_t)at].copy : nullptr;
}

Item* TableView::item_at_cell(int column, int row) const
{
    const void* const copy = copy_at(row, column);
    return (copy && delegate.item) ? delegate.item(const_cast<void*>(copy)) : nullptr;
}

bool TableView::cell_at_position(float px, float py, int& column, int& row) const
{
    column = row = -1;
    if (rows <= 0 || columns <= 0)
        return false;
    const float cx = px + h_.pos, cy = py + v_.pos;
    if (cx < 0.0f || cy < 0.0f || cx >= cols_.start[(size_t)columns] || cy >= rows_.start[(size_t)rows])
        return false;
    const int c = cols_.at(cx), r = rows_.at(cy);
    // In the spacing after a cell is in no cell.
    if (cx >= cols_.start[(size_t)c] + cols_.of(c) || cy >= rows_.start[(size_t)r] + rows_.of(r))
        return false;
    column = c;
    row    = r;
    return true;
}

//-----------------------------------------------------------------------------
// Sizes
//-----------------------------------------------------------------------------

float TableView::column_width(int column) const
{
    return column >= 0 && column < columns && cols_.size[(size_t)column] >= 0.0f ? cols_.size[(size_t)column] : -1.0f;
}

float TableView::row_height(int row) const
{
    return row >= 0 && row < rows && rows_.size[(size_t)row] >= 0.0f ? rows_.size[(size_t)row] : -1.0f;
}

void TableView::set_column_width(int column, float px)
{
    if (column < 0 || column >= columns)
        return;
    cols_.fixed[(size_t)column] = px < 0.0f ? -1.0f : px;
    cols_.set(column, -1.0f);
    stale_ = true;
    want_next_frame();
}

void TableView::set_row_height(int row, float px)
{
    if (row < 0 || row >= rows)
        return;
    rows_.fixed[(size_t)row] = px < 0.0f ? -1.0f : px;
    rows_.set(row, -1.0f);
    stale_ = true;
    want_next_frame();
}

void TableView::clear_column_widths()
{
    for (int i = 0; i < columns; ++i)
        set_column_width(i, -1.0f);
}

void TableView::clear_row_heights()
{
    for (int i = 0; i < rows; ++i)
        set_row_height(i, -1.0f);
}

float TableView::explicit_column_width(int column) const
{
    return column >= 0 && column < columns ? cols_.fixed[(size_t)column] : -1.0f;
}

float TableView::explicit_row_height(int row) const
{
    return row >= 0 && row < rows ? rows_.fixed[(size_t)row] : -1.0f;
}

float TableView::implicit_column_width(int column) const
{
    return column >= 0 && column < columns ? cols_.implicit[(size_t)column] : -1.0f;
}

float TableView::implicit_row_height(int row) const
{
    return row >= 0 && row < rows ? rows_.implicit[(size_t)row] : -1.0f;
}

bool TableView::is_column_loaded(int column) const
{
    for (const Live& l : live_)
        if (l.column == column)
            return true;
    return false;
}

bool TableView::is_row_loaded(int row) const
{
    return std::any_of(live_.begin(), live_.end(), [row](const Live& l) { return l.row == row; });
}

void TableView::force_layout()
{
    for (Axis* a : { &cols_, &rows_ })
    {
        for (size_t i = 0; i < a->size.size(); ++i)
            a->set((int)i, -1.0f);
        std::fill(a->implicit.begin(), a->implicit.end(), -1.0f);
    }
    remeasure_ = true;
    stale_     = true;
    ++layout_serial_;
    // What forceLayout() is for: something the cells' sizes depend on changed
    // where no binding saw it, so none of them keeps what it measured to.
    for (Item* it : children)
        relayout(it);
    // ...and a pass to do it in: a mark alone starts none (a StackLayout's
    // page, review 2026-11-14d), and a handler that calls forceLayout() need
    // not change anything a layout binding reads.
    request_layout();
}

// The size a rule gives: the synchronised view's, setColumnWidth's, or the
// provider's. False when the cells have to say.
bool TableView::size_from_rules(bool column, int i, const Ctx& c)
{
    Axis& a = column ? cols_ : rows_;
    if (sync_view && (sync_direction & (column ? 1 : 2)))
    {
        const Axis& o = column ? sync_view->cols_ : sync_view->rows_;
        if ((size_t)i < o.size.size() && o.size[(size_t)i] >= 0.0f)
        {
            a.set(i, o.size[(size_t)i]);
            return true;
        }
        // Not sized there yet (a table with no rows has laid out no column):
        // what the other view's own rules give it -- setColumnWidth, then its
        // provider -- before this view's cells. A header over an empty table
        // sized its titles by their text, and with a provider that hides
        // columns they lay on top of each other (an app review 23).
        if ((size_t)i < o.fixed.size() && o.fixed[(size_t)i] >= 0.0f)
        {
            a.set(i, o.fixed[(size_t)i]);
            return true;
        }
        const auto ofn = column ? sync_view->delegate.column_width : sync_view->delegate.row_height;
        if (ofn)
        {
            const float v = ofn(sync_view->delegate.scope, i, &c);
            if (v >= 0.0f)
            {
                a.set(i, v);
                return true;
            }
        }
        return false;
    }
    if (a.fixed[(size_t)i] >= 0.0f)
    {
        a.set(i, a.fixed[(size_t)i]);
        return true;
    }
    const auto fn = column ? delegate.column_width : delegate.row_height;
    if (fn)
    {
        const float v = fn(delegate.scope, i, &c);
        if (v >= 0.0f)
        {
            a.set(i, v);
            return true;
        }
    }
    return false;
}

void TableView::size_from_cells(bool column, int i)
{
    Axis& a = column ? cols_ : rows_;
    a.set(i, a.implicit[(size_t)i] >= 0.0f ? a.implicit[(size_t)i] : a.estimate());
}

//-----------------------------------------------------------------------------
// The model
//-----------------------------------------------------------------------------

void TableView::restart_rows(int now)
{
    release_all();
    rows = now < 0 ? 0 : now;
    rows_.size.clear();
    rows_.fixed.clear();
    rows_.implicit.clear();
    rows_.known_sum = 0.0;
    rows_.known_n   = 0;
    rows_.resize(rows);
    // ...and the columns are sized by the new rows' cells, not the old ones'.
    for (size_t i = 0; i < cols_.size.size(); ++i)
        cols_.set((int)i, -1.0f);
    std::fill(cols_.implicit.begin(), cols_.implicit.end(), -1.0f);
    counted_ = true;
    stale_   = true;
    ++layout_serial_;
    // What the rows were is gone, and so is what pointed at them.
    sel_clear_all();
}

void TableView::model_ops(const ModelOp* ops, size_t n, int now)
{
    ++model_serial_;
    take_model_ops(ops, n, now);
    // What the app asked to be selected once its notices were taken
    // (select_rows_after_model): now, in the rows as they have become.
    if (after_on_)
    {
        after_on_ = false;
        std::vector<std::pair<int, int>> runs;
        runs.swap(after_runs_);
        select_row_ranges(runs);
        if (after_cur_ >= -1)
            set_current_cell(after_cur_, after_cur_ < 0 ? -1 : std::max(cur_c_, 0));
    }
}

void TableView::select_rows_after_model(const std::vector<std::pair<int, int>>& runs, int current_row)
{
    after_on_   = true;
    after_runs_ = runs;
    after_cur_  = current_row;
    want_next_frame();
}

void TableView::forget_select_after_model()
{
    after_on_ = false;
    after_runs_.clear();
}

void TableView::take_model_ops(const ModelOp* ops, size_t n, int now)
{
    if (!counted_)
    {
        stale_ = true;
        return;   // the first placement counts everything
    }
    bool rows_changed = false;
    for (size_t i = 0; i < n; ++i)
    {
        const ModelOp& op = ops[i];
        const int      k  = op.last - op.first + 1;
        rows_changed = rows_changed || op.kind != ModelOp::Change;
        switch (op.kind)
        {
        case ModelOp::Insert:
            if (op.first < 0 || op.first > rows || k <= 0)
            {
                restart_rows(now);
                return;
            }
            for (Live& l : live_)
                if (l.row >= op.first)
                {
                    l.row += k;
                    if (delegate.index)
                        delegate.index(l.copy, l.row, l.column);
                }
            rows_.insert(op.first, k);
            rows += k;
            sel_rows_inserted(op.first, k);
            break;

        case ModelOp::Remove:
            if (op.first < 0 || op.last >= rows || k <= 0)
            {
                restart_rows(now);
                return;
            }
            for (size_t at = live_.size(); at-- > 0;)
            {
                Live& l = live_[at];
                if (l.row >= op.first && l.row <= op.last)
                    release(at, true);
                else if (l.row > op.last)
                {
                    l.row -= k;
                    if (delegate.index)
                        delegate.index(l.copy, l.row, l.column);
                }
            }
            rows_.erase(op.first, op.last);
            rows -= k;
            sel_rows_removed(op.first, op.last);
            break;

        case ModelOp::Move:
        {
            if (op.first < 0 || op.last >= rows || k <= 0 || op.to < 0 || op.to + k > rows)
            {
                restart_rows(now);
                return;
            }
            for (Live& l : live_)
            {
                int r = l.row;
                if (r >= op.first && r <= op.last)
                    r = op.to + (r - op.first);
                else
                {
                    if (r > op.last)
                        r -= k;
                    if (r >= op.to)
                        r += k;
                }
                if (r != l.row)
                {
                    l.row = r;
                    if (delegate.index)
                        delegate.index(l.copy, l.row, l.column);
                }
            }
            std::sort(live_.begin(), live_.end(), [](const Live& a, const Live& b) {
                return a.row < b.row || (a.row == b.row && a.column < b.column);
            });
            auto move = [&](std::vector<float>& v) {
                std::vector<float> part(v.begin() + op.first, v.begin() + op.last + 1);
                v.erase(v.begin() + op.first, v.begin() + op.last + 1);
                v.insert(v.begin() + op.to, part.begin(), part.end());
            };
            move(rows_.size);
            move(rows_.fixed);
            move(rows_.implicit);
            rows_.dirty = true;
            // Where rows went is not worth following through a selection's
            // ranges: it is let go, and the current cell goes with its row.
            {
                const int wr = cur_r_, wc = cur_c_;
                const bool had = !sel_.empty();
                sel_.clear();
                anc_r_ = anc_c_ = -1;
                auto to = [&](int r) {
                    if (r >= op.first && r <= op.last)
                        return op.to + (r - op.first);
                    if (r > op.last)
                        r -= k;
                    if (r >= op.to)
                        r += k;
                    return r;
                };
                if (cur_r_ >= 0)
                    cur_r_ = to(cur_r_);
                if (edit_r_ >= 0)
                    edit_r_ = to(edit_r_);
                if (had)
                    selection_changed();
                if (cur_r_ != wr)
                    current_changed(wr, wc);
            }
            break;
        }

        case ModelOp::Change:
            for (Live& l : live_)
                if (l.row >= op.first && l.row <= op.last && delegate.changed)
                    delegate.changed(l.copy, op.fields);
            break;

        case ModelOp::Reset:
        default:
            restart_rows(now);
            return;
        }
    }
    if (rows != now)
        restart_rows(now);
    // Rows came, went or moved: the columns their cells size are sized again
    // by the cells on show, as after a model change. A
    // column kept the width of the rows it first showed, so a row appended
    // with a longer text was cut off in it (and the same rows given to a new
    // table were not), until forceLayout().
    if (rows_changed)
    {
        for (size_t i = 0; i < cols_.size.size(); ++i)
            cols_.set((int)i, -1.0f);
        std::fill(cols_.implicit.begin(), cols_.implicit.end(), -1.0f);
        remeasure_ = true;
    }
    stale_ = true;
    ++layout_serial_;
    want_next_frame();
}

void TableView::set_rows(int now)
{
    now = std::max(now, 0);
    if (!counted_)
    {
        stale_ = true;
        return;
    }
    if (now == rows)
        return;
    ModelOp op;
    op.kind  = now > rows ? ModelOp::Insert : ModelOp::Remove;
    op.first = now > rows ? rows : now;
    op.last  = now > rows ? now - 1 : rows - 1;
    model_ops(&op, 1, now);
}

void TableView::set_columns(int now)
{
    now = std::max(now, 0);
    if (!counted_)
    {
        stale_ = true;
        return;
    }
    if (now == columns)
        return;
    for (size_t at = live_.size(); at-- > 0;)
        if (live_[at].column >= now)
            release(at, true);
    cols_.resize(now);
    columns = now;
    // Columns it has no longer: the current cell, the one being edited and where
    // a selection would extend from were in one.
    if (cur_c_ >= now)
        set_current_cell(-1, -1);
    if (anc_c_ >= now)
        anc_r_ = anc_c_ = -1;
    if (edit_c_ >= now)
        finish_edit(false);
    stale_  = true;
    ++layout_serial_;
    want_next_frame();
}

//-----------------------------------------------------------------------------
// Positioning
//-----------------------------------------------------------------------------

void TableView::position_view_at_cell(int column, int row, int mode)
{
    pending_column_ = column;
    pending_row_    = row;
    pending_mode_   = mode;
    stale_          = true;
    want_next_frame();
}

void TableView::position_view_at_row(int row, int mode)
{
    position_view_at_cell(-1, row, mode & ~(AlignLeft | AlignRight | AlignHCenter));
}

void TableView::position_view_at_column(int column, int mode)
{
    position_view_at_cell(column, -1, mode & ~(AlignTop | AlignBottom | AlignVCenter));
}

// Where the content goes along one axis so entry i shows as `mode` says.
float TableView::target_along(const Axis& a, int i, float extent, float spacing, int mode, bool horizontal,
                              float now) const
{
    (void)spacing;
    const float start = a.start[(size_t)i];
    const float size  = a.of(i);
    const int   lead  = horizontal ? AlignLeft : AlignTop;
    const int   tail  = horizontal ? AlignRight : AlignBottom;
    const int   mid   = horizontal ? AlignHCenter : AlignVCenter;
    if (mode & lead)
        return start;
    if (mode & tail)
        return start + size - extent;
    if (mode & mid)
        return start + size * 0.5f - extent * 0.5f;
    if (mode & (Visible | Contain))
    {
        const bool shows = start < now + extent && start + size > now;
        if ((mode & Visible) && shows)
            return now;
        if (start < now)
            return start;
        if (start + size > now + extent)
            return start + size - extent;
    }
    return now;
}

//-----------------------------------------------------------------------------
// Placing
//-----------------------------------------------------------------------------

// Placed again with nothing about the placement changed -- the viewport, the
// position, the rows and columns, the spacing, the layout generation, nothing
// written to the view itself -- only the cells whose content changed are
// arranged again, in the rectangles they had: a cell keeps its column's and
// row's size whatever its content does (copies_changed()), so nothing else
// can have moved. As ListView::touch_up(), for a layout pass reaching the
// table through every mark under it.
bool TableView::touch_up(const Ctx& c)
{
    const bool own = take_relayout_self();   // asked every time: a full placement clears it as well
    if (own || stale_ || remeasure_ || !counted_ || pending_row_ >= 0 || pending_column_ >= 0 ||
        placed_layout_gen_ == 0 || !incremental_layout() || layout_generation() != placed_layout_gen_ ||
        !(viewport_ == placed_vp_) || h_.pos != h_.placed || v_.pos != v_.placed ||
        content_width != placed_cw_ || content_height != placed_ch_ || rows != placed_rows_ ||
        columns != placed_columns_ || column_spacing != placed_cs_ || row_spacing != placed_rs_ ||
        pass_mirror_ != placed_mirror_ || pass_inherit_ != placed_inherit_)
        return false;
    const Rect vp = viewport_;
    for (const Live& l : live_)
    {
        Item* const it = delegate.item ? delegate.item(l.copy) : nullptr;
        if (!it || !it->layout_marked() || !it->laid_out())
            continue;
        const float w = cols_.of(l.column), h = rows_.of(l.row);
        Constraints con;
        con.max_w = w;
        con.max_h = h;
        it->measure(c, con);
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange_to(c, Rect{ vp.x + cols_.start[(size_t)l.column] - roundf(h_.pos),
                             vp.y + rows_.start[(size_t)l.row] - roundf(v_.pos), w, h });
    }
    copies_stale_ = false;
#if defined(DIL_HOOKS)
    ++counters().view_touch_ups;
#endif
    return true;
}

void TableView::place_content(const Ctx& c)
{
    if (touch_up(c))
        return;
#if defined(DIL_HOOKS)
    ++counters().view_places;
#endif
    copies_stale_ = false;
    ChildrenWatch watch(this, children);   // cells made and let go: drawn anew (P1)
    const float dp = c.scale > 0.0f ? c.scale : 1.0f;
    cols_.fallback_scale = dp;
    rows_.fallback_scale = dp;
    if (!counted_)
    {
        counted_ = true;
        rows     = delegate.row_count ? std::max(delegate.row_count(delegate.scope), 0) : 0;
        columns  = delegate.column_count ? std::max(delegate.column_count(delegate.scope), 0) : 0;
        rows_.resize(rows);
        cols_.resize(columns);
        ++layout_serial_;
    }
    stale_ = false;

    // The sizes are pixels. At another display scale (the window on another
    // monitor) the ones the app gave are brought along and the measured ones
    // measured again: the columns stayed as wide as the old scale's cells
    // (review 2026-11-14).
    if (sizes_scale_ != dp)
    {
        if (sizes_scale_ > 0.0f)
        {
            const float k = dp / sizes_scale_;
            for (float& v : cols_.fixed)
                if (v >= 0.0f)
                    v *= k;
            for (float& v : rows_.fixed)
                if (v >= 0.0f)
                    v *= k;
            for (size_t i = 0; i < cols_.size.size(); ++i)
                cols_.set((int)i, -1.0f);
            for (size_t i = 0; i < rows_.size.size(); ++i)
                rows_.set((int)i, -1.0f);
            std::fill(cols_.implicit.begin(), cols_.implicit.end(), -1.0f);
            std::fill(rows_.implicit.begin(), rows_.implicit.end(), -1.0f);
            remeasure_ = true;
        }
        sizes_scale_ = dp;
    }

    const Rect vp = viewport_;

    // Cells measured again after forceLayout().
    if (remeasure_ && delegate.item)
    {
        remeasure_ = false;
        for (const Live& l : live_)
        {
            const Size s = delegate.item(l.copy)->measure(c, Constraints{});
            cols_.implicit[(size_t)l.column] = std::max(cols_.implicit[(size_t)l.column], s.w);
            rows_.implicit[(size_t)l.row]    = std::max(rows_.implicit[(size_t)l.row], s.h);
        }
    }

    bool resized = false;
    int  c0 = 0, c1 = -1, r0 = 0, r1 = -1;
    for (int pass = 0; pass < 8; ++pass)
    {
        cols_.rebuild(column_spacing);
        rows_.rebuild(row_spacing);

        // A position asked for, against the sizes known so far.
        if (pending_column_ >= 0 && pending_column_ < columns)
            h_.pos = target_along(cols_, pending_column_, vp.w, column_spacing, pending_mode_, true, h_.pos);
        if (pending_row_ >= 0 && pending_row_ < rows)
            v_.pos = target_along(rows_, pending_row_, vp.h, row_spacing, pending_mode_, false, v_.pos);
        if (pending_column_ >= 0 || pending_row_ >= 0)
        {
            h_.pos = std::max(0.0f, std::min(h_.pos, cols_.start[(size_t)columns] - vp.w));
            v_.pos = std::max(0.0f, std::min(v_.pos, rows_.start[(size_t)rows] - vp.h));
            // halt(), not only the velocity and a glide: a fling left on went
            // on along its curve and took the table back from the cell.
            h_.halt();
            v_.halt();
        }

        const float px = h_.pos, py = v_.pos;
        c0 = columns > 0 ? cols_.at(std::max(px, 0.0f)) : 0;
        c1 = columns > 0 ? cols_.before(px + vp.w) : -1;
        r0 = rows > 0 ? rows_.at(std::max(py, 0.0f)) : 0;
        r1 = rows > 0 ? rows_.before(py + vp.h) : -1;
        c1 = std::min(c1, c0 + kMaxSpan - 1);
        r1 = std::min(r1, r0 + kMaxSpan - 1);
        if (columns == 0 || rows == 0)
        {
            c1 = -1;
            r1 = -1;
        }

        // What left the view goes first, so the cells coming in can have it; so
        // do the cells of a column or a row that is hidden now.
        for (size_t i = live_.size(); i-- > 0;)
        {
            const Live& l = live_[i];
            // (a persisted row's cells stay when they leave the view)
            const bool outside = l.row < r0 || l.row > r1 || l.column < c0 || l.column > c1;
            if ((outside && !(delegate.persisted && delegate.persisted(delegate.scope, l.row))) ||
                cols_.size[(size_t)l.column] == 0.0f || rows_.size[(size_t)l.row] == 0.0f)
                release(i, true);
        }

        bool changed = false;
        for (int ci = c0; ci <= c1; ++ci)
            if (cols_.size[(size_t)ci] < 0.0f && size_from_rules(true, ci, c))
                changed = true;
        for (int ri = r0; ri <= r1; ++ri)
            if (rows_.size[(size_t)ri] < 0.0f && size_from_rules(false, ri, c))
                changed = true;
        if (changed)
        {
            resized = true;
            continue;
        }

        for (int ri = r0; ri <= r1; ++ri)
        {
            if (rows_.size[(size_t)ri] == 0.0f)
                continue;   // hidden
            for (int ci = c0; ci <= c1; ++ci)
                if (cols_.size[(size_t)ci] != 0.0f && live_index(ri, ci) < 0)
                    obtain(ri, ci, c);
        }
        for (int ci = c0; ci <= c1; ++ci)
            if (cols_.size[(size_t)ci] < 0.0f)
            {
                size_from_cells(true, ci);
                changed = true;
            }
        for (int ri = r0; ri <= r1; ++ri)
            if (rows_.size[(size_t)ri] < 0.0f)
            {
                size_from_cells(false, ri);
                changed = true;
            }
        if (!changed)
            break;
        resized = true;
    }
    pending_row_    = -1;
    pending_column_ = -1;
    if (resized)
    {
        ++layout_serial_;
        cols_.rebuild(column_spacing);
        rows_.rebuild(row_spacing);
    }

    children.clear();
    for (const Live& l : live_)
    {
        Item* const it = delegate.item ? delegate.item(l.copy) : nullptr;
        if (!it)
            continue;
        it->parent = this;
        children.push_back(it);
        if (!it->laid_out())
            continue;
        const float w = cols_.of(l.column), h = rows_.of(l.row);
        Constraints con;
        con.max_w = w;
        con.max_h = h;
        it->measure(c, con);
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        // At whole pixels of scroll (P1).
        it->arrange_to(c, Rect{ vp.x + cols_.start[(size_t)l.column] - roundf(h_.pos),
                             vp.y + rows_.start[(size_t)l.row] - roundf(v_.pos), w, h });
    }

    const float cw = columns > 0 ? cols_.start[(size_t)columns] : 0.0f;
    const float ch = rows > 0 ? rows_.start[(size_t)rows] : 0.0f;
    if (content_.w != cw || content_.h != ch)
        bump_serial();
    content_.w = content_width >= 0.0f ? content_width : cw;
    content_.h = content_height >= 0.0f ? content_height : ch;
    placed_cw_ = content_width;
    placed_ch_ = content_height;
    placed_vp_ = viewport_;
    placed_layout_gen_ = layout_generation();
    placed_rows_ = rows;
    placed_columns_ = columns;
    placed_cs_ = column_spacing;
    placed_rs_ = row_spacing;
    placed_mirror_ = pass_mirror_;
    placed_inherit_ = pass_inherit_;
    note_placed();
}

// A synchronised view follows the other's sizes, and whichever of the two a
// finger or a flick moves leads the other.
void TableView::follow_sync(const Ctx&)
{
    if (!sync_view || sync_view == this)
        return;
    TableView& o = *sync_view;

    // Spacing follows along each axis synchronised.
    if ((sync_direction & 1) && column_spacing != o.column_spacing)
    {
        column_spacing = o.column_spacing;
        stale_         = true;
    }
    if ((sync_direction & 2) && row_spacing != o.row_spacing)
    {
        row_spacing = o.row_spacing;
        stale_      = true;
    }
    if (o.layout_serial_ != seen_sync_)
    {
        seen_sync_ = o.layout_serial_;
        for (int axis = 0; axis < 2; ++axis)
        {
            if (!(sync_direction & (axis == 0 ? 1 : 2)))
                continue;
            Axis&       a = axis == 0 ? cols_ : rows_;
            const Axis& b = axis == 0 ? o.cols_ : o.rows_;
            const size_t n = std::min(a.size.size(), b.size.size());
            for (size_t i = 0; i < n; ++i)
                if (b.size[i] >= 0.0f && a.size[i] != b.size[i])
                {
                    a.set((int)i, b.size[i]);
                    stale_ = true;
                }
                else if (b.size[i] < 0.0f && a.size[i] >= 0.0f)
                {
                    // Laid out again with no size there (its rows reset, its
                    // provider's inputs changed -- force_layout()): asked
                    // again (size_from_rules), or the size taken while it had
                    // none stayed until it had rows.
                    a.set((int)i, -1.0f);
                    stale_ = true;
                }
        }
    }
    auto follow = [&](Motion& mine, Motion& theirs) {
        const bool me   = mine.dragging || mine.vel != 0.0f || mine.gliding || mine.flinging;
        const bool them = theirs.dragging || theirs.vel != 0.0f || theirs.gliding || theirs.flinging;
        if (me && !them)
        {
            theirs.pos = mine.pos;
        }
        else if (mine.pos != theirs.pos)
        {
            // Stopped whole: a fling left on (only its velocity zeroed) put
            // the position back on its own curve the next step, and the two
            // views pulled each other back and forth every frame.
            mine.pos = theirs.pos;
            mine.halt();
        }
    };
    if (sync_direction & 1)
        follow(h_, o.h_);
    if (sync_direction & 2)
        follow(v_, o.v_);
}

//-----------------------------------------------------------------------------
// The current cell and the selection
//-----------------------------------------------------------------------------

void TableView::selection_changed()
{
    ++sel_rev_;
    want_next_frame();
    if (on_selection_changed)
        on_selection_changed(selection_changed_ctx);
}

void TableView::current_changed(int was_row, int was_col)
{
    ++sel_rev_;
    want_next_frame();
    if (on_current_changed)
        on_current_changed(current_changed_ctx, cur_r_, cur_c_, was_row, was_col);
}

// What a cell stands for, by what is selected: itself, its row, or its column.
void TableView::sel_ranges_for(int row, int column, int& r0, int& r1, int& c0, int& c1) const
{
    switch (selection_behavior)
    {
    case SelectRows:
        r0 = r1 = row;
        c0      = 0;
        c1      = kAll;
        break;
    case SelectColumns:
        r0 = 0;
        r1 = kAll;
        c0 = c1 = column;
        break;
    default:
        r0 = r1 = row;
        c0 = c1 = column;
        break;
    }
}

bool TableView::is_selected_slow_(int row, int column) const
{
    // The last range to say anything about the cell has the say.
    for (size_t i = sel_.size(); i-- > 0;)
    {
        const SelOp& o = sel_[i];
        if (row >= o.r0 && row <= o.r1 && column >= o.c0 && column <= o.c1)
            return o.add;
    }
    return false;
}

// The runs of whole selected rows (runs_), worked out again if the selection
// changed since. True when they answer for every cell: every range takes
// whole rows. Between two rows where some range starts or ends every row is
// selected alike, so one row of each stretch is asked.
bool TableView::runs_fresh_() const
{
    if (runs_ok_ && runs_rev_ == sel_rev_ && runs_n_ == sel_.size() && runs_rows_ == rows && runs_cols_ == columns)
        return runs_whole_;
    runs_ok_   = true;
    runs_rev_  = sel_rev_;
    runs_n_    = sel_.size();
    runs_rows_ = rows;
    runs_cols_ = columns;
    runs_.clear();
    runs_whole_ = true;
    std::vector<int> cuts;
    cuts.reserve(sel_.size() * 2);
    for (const SelOp& o : sel_)
    {
        const int a = std::max(o.r0, 0), b = std::min(o.r1, rows - 1);
        if (a > b || std::max(o.c0, 0) > std::min(o.c1, columns - 1))
            continue;
        if (o.c0 > 0 || o.c1 < columns - 1)
        {
            runs_whole_ = false;
            runs_.clear();
            return false;
        }
        cuts.push_back(a);
        cuts.push_back(b + 1);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    for (size_t i = 0; i + 1 < cuts.size(); ++i)
    {
        const int a = cuts[i], b = cuts[i + 1] - 1;
        if (!is_selected_slow_(a, 0))
            continue;
        if (!runs_.empty() && runs_.back().second + 1 == a)
            runs_.back().second = b;
        else
            runs_.push_back({ a, b });
    }
    return true;
}

bool TableView::is_selected(int row, int column) const
{
    if (row < 0 || row >= rows || column < 0 || column >= columns)
        return false;
    // A few ranges are quicker asked one by one.
    if (sel_.size() <= 8 || !runs_fresh_())
        return is_selected_slow_(row, column);
    auto it = std::upper_bound(runs_.begin(), runs_.end(), row,
                               [](int r, const std::pair<int, int>& run) { return r < run.first; });
    return it != runs_.begin() && row <= std::prev(it)->second;
}

// Only the ranges that cross the line can say anything about its cells, and
// between two places where one of them starts or ends every cell of it is
// selected alike: one cell of each stretch is asked. It asked every cell,
// each against the ranges -- a header bound to isColumnSelected walked the
// whole table every poll (review 2026-11-22).
bool TableView::line_selected_(bool column, int line) const
{
    const int n = column ? rows : columns;
    if (n <= 0 || sel_.empty())
        return false;
    std::vector<int> cuts;
    cuts.reserve(sel_.size() * 2 + 1);
    cuts.push_back(0);
    for (const SelOp& o : sel_)
    {
        const int lo = column ? o.c0 : o.r0, hi = column ? o.c1 : o.r1;
        if (line < lo || line > hi)
            continue;
        const int a = std::max(column ? o.r0 : o.c0, 0), b = std::min(column ? o.r1 : o.c1, n - 1);
        if (a > b)
            continue;
        cuts.push_back(a);
        cuts.push_back(b + 1);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    for (const int a : cuts)
    {
        if (a >= n)
            break;
        if (!(column ? is_selected(a, line) : is_selected(line, a)))
            return false;
    }
    return true;
}

bool TableView::is_row_selected(int row) const
{
    if (row < 0 || row >= rows || columns <= 0)
        return false;
    return line_selected_(false, row);
}

bool TableView::is_column_selected(int column) const
{
    if (column < 0 || column >= columns || rows <= 0)
        return false;
    return line_selected_(true, column);
}

int TableView::selection_count() const
{
    // A polled binding (selectionCount): kept until the selection or the
    // table's size moves, instead of worked out from every range each poll
    // -- quadratic in the ranges, which scattered Ctrl+clicks pile up
    // (review 2026-11-22).
    if (count_ok_ && count_rev_ == sel_rev_ && count_n_ == sel_.size() && count_rows_ == rows &&
        count_cols_ == columns)
        return count_;
    count_ok_   = true;
    count_rev_  = sel_rev_;
    count_n_    = sel_.size();
    count_rows_ = rows;
    count_cols_ = columns;
    if (sel_.empty() || rows <= 0 || columns <= 0)
        return count_ = 0;
    // Whole rows: their runs, already sorted and disjoint.
    if (runs_fresh_())
    {
        long long k = 0;
        for (const std::pair<int, int>& run : runs_)
            k += (long long)(run.second - run.first + 1);
        k *= (long long)columns;
        return count_ = k > 2147483647LL ? 2147483647 : (int)k;
    }

    // The ops in order, kept as disjoint selected rectangles: an add cuts
    // itself out of what is there and then lands whole, a remove only cuts --
    // the same "last to say anything wins" as is_selected(). The count is a
    // sum of areas, never a walk of the cells, which for a select-all on a
    // big model was the whole table.
    struct R { int r0, r1, c0, c1; };
    std::vector<R> rects, next;
    for (const SelOp& o : sel_)
    {
        const R op{ std::max(o.r0, 0), std::min(o.r1, rows - 1),
                    std::max(o.c0, 0), std::min(o.c1, columns - 1) };
        if (op.r0 > op.r1 || op.c0 > op.c1)
            continue;
        next.clear();
        for (const R& rc : rects)
        {
            if (rc.r0 > op.r1 || rc.r1 < op.r0 || rc.c0 > op.c1 || rc.c1 < op.c0)
            {
                next.push_back(rc);
                continue;
            }
            // What is left of x around op: above, below, then left and right
            // of the overlapping rows.
            if (rc.r0 < op.r0)
                next.push_back({ rc.r0, op.r0 - 1, rc.c0, rc.c1 });
            if (rc.r1 > op.r1)
                next.push_back({ op.r1 + 1, rc.r1, rc.c0, rc.c1 });
            const int m0 = std::max(rc.r0, op.r0), m1 = std::min(rc.r1, op.r1);
            if (rc.c0 < op.c0)
                next.push_back({ m0, m1, rc.c0, op.c0 - 1 });
            if (rc.c1 > op.c1)
                next.push_back({ m0, m1, op.c1 + 1, rc.c1 });
        }
        rects.swap(next);
        if (o.add)
            rects.push_back(op);
    }
    long long n = 0;
    for (const R& rc : rects)
        n += (long long)(rc.r1 - rc.r0 + 1) * (long long)(rc.c1 - rc.c0 + 1);
    return count_ = n > 2147483647LL ? 2147483647 : (int)n;
}

void TableView::selected_row_ranges(std::vector<std::pair<int, int>>& out) const
{
    out.clear();
    if (rows <= 0 || columns <= 0 || sel_.empty())
        return;
    if (runs_fresh_())
    {
        out = runs_;
        return;
    }
    // Between two rows where some range starts or ends, every row is selected
    // alike: one row of each stretch is asked.
    std::vector<int> cuts;
    cuts.reserve(sel_.size() * 2);
    bool whole = true;   // every range takes whole rows: one column answers for all
    for (const SelOp& o : sel_)
    {
        const int a = std::max(o.r0, 0), b = std::min(o.r1, rows - 1);
        if (a > b)
            continue;
        cuts.push_back(a);
        cuts.push_back(b + 1);
        whole = whole && o.c0 <= 0 && o.c1 >= columns - 1;
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    for (size_t i = 0; i + 1 < cuts.size(); ++i)
    {
        const int a = cuts[i], b = cuts[i + 1] - 1;
        if (!(whole ? is_selected(a, 0) : is_row_selected(a)))
            continue;
        if (!out.empty() && out.back().second + 1 == a)
            out.back().second = b;
        else
            out.push_back({ a, b });
    }
}

void TableView::select_row_ranges(const std::vector<std::pair<int, int>>& runs)
{
    if (selection_behavior == SelectionDisabled)
        return;
    if (sel_.empty() && runs.empty())
        return;
    sel_.clear();
    for (const std::pair<int, int>& r : runs)
    {
        const int a = std::max(r.first, 0), b = std::min(r.second, rows - 1);
        if (a <= b)
            sel_.push_back({ a, b, 0, kAll, true });
    }
    selection_changed();
}

void TableView::set_current_cell(int row, int column)
{
    if (row < 0 || row >= rows || column < 0 || column >= columns)
        row = column = -1;
    if (row == cur_r_ && column == cur_c_)
        return;
    const int wr = cur_r_, wc = cur_c_;
    cur_r_ = row;
    cur_c_ = column;
    current_changed(wr, wc);
}

void TableView::select_cell(int row, int column, int how)
{
    if (row < 0 || row >= rows || column < 0 || column >= columns)
        return;
    if (selection_behavior == SelectionDisabled)
    {
        set_current_cell(row, column);
        return;
    }
    // What the mode allows: one cell, a run of them, or any.
    if (selection_mode == SingleSelection)
        how = Replace;
    else if (selection_mode == ContiguousSelection && how == Toggle)
        how = Replace;
    else if (selection_mode == ContiguousSelection && how == ExtendAdd)
        how = Extend;

    SelOp op{};
    op.add = true;
    sel_ranges_for(row, column, op.r0, op.r1, op.c0, op.c1);
    switch (how)
    {
    case Toggle:
        op.add = !is_selected(row, column);
        sel_.push_back(op);
        anc_r_ = row;
        anc_c_ = column;
        break;
    case Extend:
    case ExtendAdd:
    {
        const int ar = anc_r_ >= 0 ? anc_r_ : (cur_r_ >= 0 ? cur_r_ : row);
        const int ac = anc_c_ >= 0 ? anc_c_ : (cur_c_ >= 0 ? cur_c_ : column);
        int       a0, a1, b0, b1;
        sel_ranges_for(ar, ac, a0, a1, b0, b1);
        op.r0 = std::min(op.r0, a0);
        op.r1 = std::max(op.r1, a1);
        op.c0 = std::min(op.c0, b0);
        op.c1 = std::max(op.c1, b1);
        if (how == Extend)
            sel_.clear();
        sel_.push_back(op);
        if (anc_r_ < 0)
        {
            anc_r_ = ar;
            anc_c_ = ac;
        }
        break;
    }
    default:
        sel_.clear();
        sel_.push_back(op);
        anc_r_ = row;
        anc_c_ = column;
        break;
    }
    runs_ok_ = false;   // a range was added: the runs are worked out again
    // Many toggles (Ctrl+click after Ctrl+click) are many ranges, each asked
    // about every cell drawn: whole rows are written again as their runs.
    if (selection_behavior == SelectRows && sel_.size() > 64)
    {
        std::vector<std::pair<int, int>> runs;
        selected_row_ranges(runs);
        if (runs.size() < sel_.size())
        {
            sel_.clear();
            for (const std::pair<int, int>& r : runs)
                sel_.push_back({ r.first, r.second, 0, kAll, true });
        }
    }
    const int wr = cur_r_, wc = cur_c_;
    cur_r_ = row;
    cur_c_ = column;
    selection_changed();
    if (wr != row || wc != column)
        current_changed(wr, wc);
}

void TableView::select_range(int row0, int column0, int row1, int column1, bool add)
{
    if (selection_behavior == SelectionDisabled || rows <= 0 || columns <= 0)
        return;
    const auto clamp = [](int v, int n) { return std::max(0, std::min(v, n - 1)); };
    const int  ra = clamp(std::min(row0, row1), rows), rb = clamp(std::max(row0, row1), rows);
    const int  ca = clamp(std::min(column0, column1), columns), cb = clamp(std::max(column0, column1), columns);
    SelOp op{};
    op.add = true;
    int a0, a1, a2, a3, b0, b1, b2, b3;
    sel_ranges_for(ra, ca, a0, a1, a2, a3);
    sel_ranges_for(rb, cb, b0, b1, b2, b3);
    op.r0 = std::min(a0, b0);
    op.r1 = std::max(a1, b1);
    op.c0 = std::min(a2, b2);
    op.c1 = std::max(a3, b3);
    if (!add)
        sel_.clear();
    sel_.push_back(op);
    anc_r_ = ra;
    anc_c_ = ca;
    selection_changed();
}

void TableView::clear_selection()
{
    if (sel_.empty())
        return;
    sel_.clear();
    selection_changed();
}

void TableView::select_all()
{
    if (selection_behavior == SelectionDisabled || rows <= 0 || columns <= 0)
        return;
    sel_.clear();
    sel_.push_back({ 0, kAll, 0, kAll, true });
    selection_changed();
}

void TableView::sel_clear_all()
{
    const int  wr = cur_r_, wc = cur_c_;
    const bool had = !sel_.empty();
    sel_.clear();
    cur_r_ = cur_c_ = anc_r_ = anc_c_ = -1;
    if (edit_r_ >= 0)
        finish_edit(false);
    if (had)
        selection_changed();
    if (wr >= 0 || wc >= 0)
        current_changed(wr, wc);
}

// Rows came in: ranges and cells at or after them move down, and a range that
// has them inside grows.
void TableView::sel_rows_inserted(int first, int k)
{
    for (SelOp& o : sel_)
        if (o.r1 != kAll)
        {
            if (o.r0 >= first)
            {
                o.r0 += k;
                o.r1 += k;
            }
            else if (o.r1 >= first)
            {
                o.r1 += k;
            }
        }
    if (cur_r_ >= first)
        cur_r_ += k;
    if (anc_r_ >= first)
        anc_r_ += k;
    if (edit_r_ >= first)
        edit_r_ += k;
    ++sel_rev_;   // `row` of a cell is the same, what it is selected as is not
}

void TableView::sel_rows_removed(int first, int last)
{
    const int k = last - first + 1;
    for (size_t i = sel_.size(); i-- > 0;)
    {
        SelOp& o = sel_[i];
        if (o.r1 == kAll)
            continue;
        const int r0 = o.r0 > last ? o.r0 - k : (o.r0 >= first ? first : o.r0);
        const int r1 = o.r1 > last ? o.r1 - k : (o.r1 >= first ? first - 1 : o.r1);
        o.r0 = r0;
        o.r1 = r1;
        if (r0 > r1)
            sel_.erase(sel_.begin() + (long)i);
    }
    if (anc_r_ >= first)
    {
        if (anc_r_ <= last)
            anc_r_ = anc_c_ = -1;
        else
            anc_r_ -= k;
    }
    if (edit_r_ >= first)
    {
        if (edit_r_ <= last)
            finish_edit(false);
        else
            edit_r_ -= k;
    }
    ++sel_rev_;
    if (cur_r_ >= first)
    {
        const int wr = cur_r_, wc = cur_c_;
        if (cur_r_ <= last)
        {
            // Its row went: the row before the ones removed is current, or
            // the one after them, or none is left -- the selection model's
            // rowsAboutToBeRemoved, which a TableView's current follows
            // (review 2026-11-02g; it was cleared).
            cur_r_ = first > 0 ? first - 1 : (rows > 0 ? 0 : -1);
            if (cur_r_ < 0)
                cur_c_ = -1;
            current_changed(wr, wc);
        }
        else
        {
            cur_r_ -= k;
        }
    }
}

//-----------------------------------------------------------------------------
// Tapping and keys
//-----------------------------------------------------------------------------

bool TableView::tapped(const Ctx& c, Vec2 p, bool second)
{
    int column = -1, row = -1;
    const bool on_cell = cell_at_position(p.x - viewport_.x, p.y - viewport_.y, column, row);

    // A tap anywhere but the cell being edited ends the edit.
    if (edit_r_ >= 0 && !(on_cell && is_editing(row, column)))
        commit_edit();
    if (!on_cell || is_editing(row, column))
        return false;

    const int  mods         = input::held_modifiers(c.session);
    const bool was_selected = is_selected(row, column);
    int        how          = Replace;
    if (mods & keys::ShiftModifier)
        how = (mods & keys::ControlModifier) ? ExtendAdd : Extend;
    else if (mods & keys::ControlModifier)
        how = Toggle;
    select_cell(row, column, how);

    // A table holds the keys once it has been tapped, as a list in a window does.
    force_active_focus();

    if ((edit_triggers & SingleTapped) || ((edit_triggers & DoubleTapped) && second) ||
        ((edit_triggers & SelectedTapped) && was_selected && how == Replace))
        edit(row, column);
    if (on_cell_tapped)
        on_cell_tapped(cell_tapped_ctx, row, column, was_selected && how == Replace && !second);
    // The second tap of two, on a cell that did not start an edit: activated.
    if (second && edit_r_ < 0 && on_activated && how == Replace)
        on_activated(activated_ctx, row, column);
    return true;
}

bool TableView::shown_(bool column, int i, const Ctx& c)
{
    Axis&     a = column ? cols_ : rows_;
    const int n = column ? columns : rows;
    if (i < 0 || i >= n)
        return false;
    if ((size_t)i >= a.size.size())
        return true;   // not counted yet: nothing hides it
    // Not sized yet (out of view): what its rules give, as a placement asks
    // them first -- a provider's 0 hides a column wherever it is.
    if (a.size[(size_t)i] < 0.0f && size_from_rules(column, i, c))
    {
        stale_ = true;
        want_next_frame();
    }
    return a.size[(size_t)i] != 0.0f;
}

int TableView::next_shown_(bool column, int from, int dir, const Ctx& c)
{
    const int n = column ? columns : rows;
    for (int i = from; i >= 0 && i < n; i += dir)
        if (shown_(column, i, c))
            return i;
    return -1;
}

bool TableView::move_current(const Ctx& c, const KeyEvent& ev)
{
    const int mods = ev.modifiers & ~keys::KeypadModifier;
    if (mods & (keys::AltModifier | keys::MetaModifier))
        return false;
    const bool shift = (mods & keys::ShiftModifier) != 0;
    const bool ctrl  = (mods & keys::ControlModifier) != 0;
    const bool rtl   = mirrored();

    // A tree: Left closes the current row, or goes to its parent; Right opens it,
    // or goes to its first child. What there is no row to go to leaves the key to
    // the columns, as it is in any table.
    if (tree.ctx && cur_r_ >= 0 && !shift && !ctrl && (ev.key == keys::Key_Left || ev.key == keys::Key_Right))
    {
        const bool forward = (ev.key == keys::Key_Right) != rtl;
        const int  r       = cur_r_;
        int        to      = -1;
        if (forward)
        {
            if (tree.has_children(tree.ctx, r))
            {
                if (!tree.expanded(tree.ctx, r))
                {
                    tree.open(tree.ctx, r);
                    return true;
                }
                // Its first child that shows (a row sized to 0 is hidden).
                const int n1 = next_shown_(false, r + 1, 1, c);
                to = n1 >= 0 && tree.depth(tree.ctx, n1) > tree.depth(tree.ctx, r) ? n1 : -1;
            }
        }
        else
        {
            if (tree.expanded(tree.ctx, r))
            {
                tree.close(tree.ctx, r);
                return true;
            }
            const int d = tree.depth(tree.ctx, r);
            for (int p = r - 1; d > 0 && p >= 0 && to < 0; --p)
                if (tree.depth(tree.ctx, p) == d - 1)
                    to = p;
        }
        if (to >= 0)
        {
            select_cell(to, cur_c_, Replace);
            position_view_at_cell(cur_c_, to, Contain);
            return true;
        }
    }

    // A page is the rows in view.
    int page = 1;
    {
        int first = rows, last = -1;
        for (const Live& l : live_)
        {
            first = std::min(first, l.row);
            last  = std::max(last, l.row);
        }
        page = std::max(1, last - first);
    }

    int dr = 0, dc = 0;
    int home_r = -1, home_c = -1;   // Home and End go to an end
    const bool by_rows = selection_behavior == SelectRows;
    switch (ev.key)
    {
    // The columns run left to right whatever the direction (a TableView's
    // are never mirrored), so Left is the column before
    // either way: swapped right to left it went to the one on its right
    // (review 2026-11-22). A tree's open and close above stay mirrored --
    // its rows are drawn mirrored.
    case keys::Key_Left:     dc = -1; break;
    case keys::Key_Right:    dc = 1; break;
    case keys::Key_Up:       dr = -1; break;
    case keys::Key_Down:     dr = 1; break;
    case keys::Key_PageUp:   dr = -page; break;
    case keys::Key_PageDown: dr = page; break;
    // Where whole rows are selected a column is nowhere to go: Home and End are
    // the first and the last row, as a list's are (a file list, 2026-11-16).
    case keys::Key_Home:     home_c = 0; home_r = (ctrl || by_rows) ? 0 : -1; break;
    case keys::Key_End:      home_c = columns - 1; home_r = (ctrl || by_rows) ? rows - 1 : -1; break;
    default:                 return false;
    }
    if (rows <= 0 || columns <= 0)
        return false;

    // Only rows and columns that show are gone to: one sized to 0 (a
    // provider hiding a column) is stepped over
    // nextVisibleEdgeIndex() does. Stepped onto, the current cell vanished
    // and the key seemed to do nothing (review 2026-11-22).
    const int first_r = next_shown_(false, 0, 1, c), first_c = next_shown_(true, 0, 1, c);
    if (first_r < 0 || first_c < 0)
        return false;   // nothing shows
    const int last_r = next_shown_(false, rows - 1, -1, c), last_c = next_shown_(true, columns - 1, -1, c);

    // `by` along an axis from `at`: one step is to the next that shows that
    // way (none: it stays); a page goes as far, then on to one that shows,
    // or back towards where it was.
    const auto step = [&](bool column, int at, int by) {
        if (by == 0)
            return at;
        const int dir = by > 0 ? 1 : -1;
        if (by == dir)
        {
            const int to = next_shown_(column, at + dir, dir, c);
            return to >= 0 ? to : at;
        }
        const int n  = column ? columns : rows;
        const int t  = std::max(0, std::min(n - 1, at + by));
        int       to = next_shown_(column, t, dir, c);
        if (to < 0)
            to = next_shown_(column, t, -dir, c);
        return to >= 0 ? to : at;
    };

    int r = cur_r_, col = cur_c_;
    if (r < 0 || col < 0)
    {
        // The first key lands on the first cell -- but a page key pages from
        // it, and Home and End go where they go: with no current cell (a model
        // just given) Page Down did nothing to see.
        r   = first_r;
        col = first_c;
        if (home_r >= 0)
            r = home_r == 0 ? first_r : last_r;
        else if (ev.key == keys::Key_PageUp || ev.key == keys::Key_PageDown)
            r = step(false, first_r, dr);
    }
    else if (home_c >= 0)
    {
        col = home_c == 0 ? first_c : last_c;
        if (home_r >= 0)
            r = home_r == 0 ? first_r : last_r;
    }
    else
    {
        r   = step(false, r, dr);
        col = step(true, col, dc);
    }

    // Ctrl moves the current cell and leaves what is selected; Shift extends it.
    if (ctrl && !shift)
        set_current_cell(r, col);
    else
        select_cell(r, col, shift ? Extend : Replace);
    position_view_at_cell(col, r, Contain);
    return true;
}

bool TableView::key_press(const Ctx& c, KeyEvent& ev)
{
    if (move_current(c, ev))
        return true;

    const int mods = ev.modifiers & ~keys::KeypadModifier;
    const bool none = (mods & ~keys::ShiftModifier) == 0;
    if (ev.key == 'A' && mods == keys::ControlModifier && selection_mode == ExtendedSelection &&
        selection_behavior != SelectionDisabled)
    {
        select_all();
        return true;
    }
    if (cur_r_ < 0)
        return false;
    if (ev.key == keys::Key_Space && selection_behavior != SelectionDisabled &&
        (none || mods == keys::ControlModifier))
    {
        select_cell(cur_r_, cur_c_, mods == keys::ControlModifier ? Toggle : Replace);
        return true;
    }
    if ((edit_triggers & EditKeyPressed) && none &&
        (ev.key == keys::Key_Return || ev.key == keys::Key_Enter || ev.key == keys::Key_F2) &&
        editable(cur_r_, cur_c_))
    {
        edit(cur_r_, cur_c_);
        return true;
    }
    if (on_activated && none && (ev.key == keys::Key_Return || ev.key == keys::Key_Enter))
    {
        on_activated(activated_ctx, cur_r_, cur_c_);
        return true;
    }
    // As a byte, not a char: on x86 a char is signed, so the first byte of
    // any letter past ASCII ("é", "ç", every other script) read as less than
    // a space and the key edited nothing; on arm it did (review 2026-11-14c).
    if ((edit_triggers & AnyKeyPressed) && none && !ev.text.empty() && (unsigned char)ev.text[0] >= 0x20 &&
        ev.text[0] != 0x7f && editable(cur_r_, cur_c_))
    {
        edit(cur_r_, cur_c_);
        return true;
    }
    return false;
}

// Return commits and Escape gives up an edit, whichever item inside the cell has
// the key: an editor's own Return would only say `accepted`.
bool TableView::pre_key(const Ctx&, KeyEvent& ev)
{
    if (edit_r_ < 0 || (ev.modifiers & ~keys::KeypadModifier) != 0)
        return false;
    if (ev.key == keys::Key_Return || ev.key == keys::Key_Enter)
    {
        commit_edit();
        return true;
    }
    if (ev.key == keys::Key_Escape)
    {
        close_editor();
        return true;
    }
    return false;
}

//-----------------------------------------------------------------------------
// Editing
//-----------------------------------------------------------------------------

bool TableView::editable(int row, int column) const
{
    return row >= 0 && row < rows && column >= 0 && column < columns && delegate.editor_focus;
}

void TableView::edit(int row, int column)
{
    if (!editable(row, column) || is_editing(row, column))
        return;
    if (edit_r_ >= 0)
        commit_edit();
    edit_r_            = row;
    edit_c_            = column;
    edit_focus_tries_  = 24;
    edit_had_focus_    = false;
    set_current_cell(row, column);
    ++sel_rev_;
    position_view_at_cell(column, row, Contain);
    want_next_frame();
    if (on_edit_started)
        on_edit_started(edit_started_ctx, row, column);
}

void TableView::finish_edit(bool committed)
{
    if (edit_r_ < 0)
        return;
    const int row = edit_r_, column = edit_c_;
    const bool had = edit_had_focus_;
    edit_r_ = edit_c_ = -1;
    edit_had_focus_   = false;
    ++sel_rev_;
    want_next_frame();
    if (on_edit_finished)
        on_edit_finished(edit_finished_ctx, row, column, committed);
    // The keys go back to the table, so the arrows go on from where they were.
    if (had)
        force_active_focus();
}

void TableView::commit_edit()
{
    if (edit_r_ < 0)
        return;
    if (void* const copy = copy_at(edit_r_, edit_c_))
        if (delegate.editor_commit)
            delegate.editor_commit(copy);
    finish_edit(true);
}

void TableView::close_editor()
{
    finish_edit(false);
}

void TableView::paint(const Ctx& c)
{
    // Rows changed after this frame's tick: placed before they are painted.
    if (visible && (stale_ || copies_stale_) && (viewport_.w > 0.0f || viewport_.h > 0.0f))
        replace_now(c);
    Flickable::paint(c);
}

void TableView::tick(const Ctx& c)
{
    follow_sync(c);

    // A cell being edited shows its editor, which takes focus once it shows --
    // a frame or two after `editing` was read, so it keeps asking a while. An
    // editor that had focus and has lost it commits.
    if (edit_r_ >= 0 && delegate.editor_focus)
        if (void* const copy = copy_at(edit_r_, edit_c_))
        {
            if (!edit_had_focus_)
            {
                const int f = delegate.editor_focus(copy, edit_focus_tries_ > 0);
                if (f == 1)
                {
                    edit_had_focus_ = true;
                }
                else if (f < 0)
                {
                    finish_edit(false);   // a cell with no editor to show
                }
                else if (edit_focus_tries_ > 0)
                {
                    --edit_focus_tries_;
                    want_next_frame();
                }
            }
            else if (delegate.editor_focus(copy, false) == 0)
            {
                commit_edit();
            }
        }

    if (visible && (stale_ || copies_stale_ || pending_row_ >= 0 || pending_column_ >= 0) &&
        (viewport_.w > 0.0f || viewport_.h > 0.0f))
        replace_now(c);
    Flickable::tick(c);
}

} // namespace dil
