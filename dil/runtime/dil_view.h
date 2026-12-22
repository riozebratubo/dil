// DIL - ListView: a Flickable whose content is the rows of a model,
// with an element only for the rows in view.
//
// A view does not know what its delegate is. The generated code hands it a
// ViewDelegate: how many rows there are, and how to make, drop, re-point and
// tell a copy of the delegate block that its row changed. The view decides which
// rows have a copy -- those within cacheBuffer of what shows -- and where each one
// goes. A row's size along the view is measured the first time it has a copy and
// remembered; rows never measured count as the average of those that were, so
// the content's size is an estimate until every row has been seen.
// When a row's measured size turns out different from that estimate, the row the
// view is showing keeps its place on screen and the content moves around it.
//
// Defined in dil_view.cpp, so an app without a view links none of it.
#pragma once

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_model.h"

namespace dil {

// What a ListView plays its transitions through: dil::ViewTransitioner, which
// only a view that has transitions links. Positions are content px, along and
// across the view as x and y are for a vertical one.
class ListTransitions
{
public:
    enum Kind : int
    {
        Add = 0, Move = 1, Populate = 2, Remove = 3,
        Displaced = 4, AddDisplaced = 5, RemoveDisplaced = 6, MoveDisplaced = 7,
    };

    virtual ~ListTransitions() {}

    // Whether a transition of that kind was written.
    virtual bool has(int kind) const = 0;

    // A run for `it`, from `from` to `dest`, replacing any it has; `from` is
    // ignored for an item that is already on its way, which starts from where
    // it is shown.
    virtual void start(Item* it, int kind, int index, Vec2 from, Vec2 dest, float scale) = 0;

    // Where `it`, placed at `dest`, is shown now: false when it is not on its
    // way. Plays the run up to now.
    virtual bool shown(Item* it, Vec2 dest, Vec2& at) = 0;

    virtual bool running(const Item* it) const = 0;
    virtual void forget(const Item* it) = 0;

    // Time moves on; true while anything is on its way.
    virtual bool advance(float dt) = 0;

    // Around painting and taps: the opacity, scale and rotation runs show.
    virtual void swap_shown() = 0;
};

// What generated code gives a view for the copies of its delegate block. `scope`
// is the component, or the copy, holding the block; a `copy` is one copy of it.
struct ViewDelegate
{
    void* scope = nullptr;

    // How many rows the model has now.
    int (*count)(void* scope) = nullptr;

    // A copy for `row`, attached to the frame and computed once, so it can be
    // measured.
    void* (*make)(void* scope, int row, const Ctx* c) = nullptr;

    // A copy that is no longer needed: destroyed, its memory kept for the next.
    void (*drop)(void* scope, void* copy) = nullptr;

    // The item a copy puts in the view.
    Item* (*item)(void* copy) = nullptr;

    // A copy now shows `row` (its index moved), and a copy whose row changed.
    void (*index)(void* copy, int row) = nullptr;
    void (*changed)(void* copy, uint64_t fields) = nullptr;

    // reuseItems: a copy set aside for a later row, and taken back for one.
    // Null when the view never pools, and then a copy leaving is dropped.
    void (*pooled)(void* scope, void* copy) = nullptr;
    void (*reused)(void* scope, void* copy, int row, const Ctx* c) = nullptr;

    // Sections: the label of the section a row is in, when the view has
    // sections; and the copies of the section delegate, made with a label and
    // told when it changes.
    std::string (*section)(void* scope, int row) = nullptr;
    void* (*make_section)(void* scope, const std::string& text, const Ctx* c) = nullptr;
    void  (*drop_section)(void* scope, void* copy) = nullptr;
    Item* (*section_item)(void* copy) = nullptr;
    void  (*section_text)(void* copy, const std::string& text) = nullptr;

    // ListView.onAdd and onRemove: a copy made for an inserted row, and a copy
    // whose row went, told once the recompute is over. Null without handlers.
    void (*added)(void* copy) = nullptr;
    void (*removing)(void* copy) = nullptr;

    // A DelegateModel's persistedItems: a row whose copy is
    // kept when it leaves the window, as one is kept. Null for no such rows.
    bool (*persisted)(void* scope, int row) = nullptr;

    // A PathView's: the copy's place on the path moved, so what it reads of
    // PathView.* -- its attributes, onPath -- is computed again, now. Null when
    // the delegate reads none of them.
    void (*placed)(void* copy, const Ctx* c) = nullptr;
};

class ListView : public Flickable
{
public:
    ListView();
    ~ListView() override;

    // ...or the rows changed since they were placed.
    bool placement_stale() const override { return Flickable::placement_stale() || stale_ || copies_stale_; }

    // ---- written by generated bindings --------------------------------------
    //
    // A field a placement reads goes into place_key() (dil_view.cpp) as well:
    // a touch-up only places what changed when everything in that key is as the
    // last full placement left it, and a field written from C++ with no
    // relayout() is caught only there. placement_dtest.cpp's `fields_written_from_cpp`
    // writes each one and expects a full placement.
    bool  vertical     = true;     // orientation: false for ListView.Horizontal
    // layoutDirection: Dil.RightToLeft, turned over again when the view is
    // mirrored (LayoutMirroring). A horizontal list then starts at the right
    // and runs leftwards, and a GridView fills each line from the right, as
    // they do; a vertical ListView's rows stay where they are.
    bool  right_to_left = false;
    float spacing      = 0.0f;     // px between rows
    float cache_buffer = 320.0f;   // px beyond each end of the viewport that keep copies
    bool  reuse_items  = false;

    // End reached: once the content's end comes within `end_reached_threshold`
    // px of the viewport's, on_end_reached runs, in the next tick -- again only
    // after the rows changed or the end went out of reach and came back, so a
    // handler that loads nothing more is not run every frame. < 0: never.
    float end_reached_threshold = -1.0f;
    void (*on_end_reached)(void*) = nullptr;
    void* end_reached_ctx         = nullptr;

    // topMargin and its three: room before the first row and after the
    // last, the top and bottom of a vertical view, the left and right of a
    // horizontal one. The other two do nothing, as they do nothing for
    // a content that cannot move that way. px.
    float margin_top    = 0.0f;
    float margin_bottom = 0.0f;
    float margin_left   = 0.0f;
    float margin_right  = 0.0f;
    float margin_lead() const { return vertical ? margin_top : margin_left; }
    float margin_tail() const { return vertical ? margin_bottom : margin_right; }

    // px along the view every row takes, when dilc knows the delegate's size
    // does not vary; < 0 when rows are measured.
    float fixed_size = -1.0f;

    // How many rows, as bindings read `count`.
    int rows = 0;

    ViewDelegate delegate;

    // ---- the current row -----------------------------------------------------------
    //
    // currentIndex: -1 for none. A view with rows and no currentIndex written
    // makes the first one current. It follows its row when rows
    // are inserted, removed or moved; changing it moves the view, gently, until
    // the row shows -- or sits in the highlight range, when there is one.
    int  current_index() const { return current_; }
    void set_current_index(int row);
    void increment_current_index();
    void decrement_current_index();

    bool key_navigation_enabled = true;
    bool key_navigation_wraps   = false;
    bool key_press(const Ctx& c, KeyEvent& ev) override;

    // The highlight: an element of the generated component, placed under the
    // current row and as big as it, moving to it at `highlight_move_velocity`
    // dp a second, or over `highlight_move_duration` ms when that is >= 0.
    Item* highlight                      = nullptr;
    bool  highlight_follows_current_item = true;
    float highlight_move_velocity        = 400.0f;
    int   highlight_move_duration        = -1;
    // And its size along the view on the way to the current row's, at
    // `highlight_resize_velocity` dp a second, or over
    // `highlight_resize_duration` ms when that is >= 0 (0: at once).
    float highlight_resize_velocity      = 400.0f;
    int   highlight_resize_duration      = -1;

    // highlightRangeMode: NoHighlightRange; ApplyRange, where a row made
    // current is moved into [begin, end] of the viewport; and
    // StrictlyEnforceRange, where the row at `begin` is always the current one
    // and a flick comes to rest with a row there.
    enum Range : int { NoHighlightRange = 0, ApplyRange = 1, StrictlyEnforceRange = 2 };
    int   highlight_range_mode      = NoHighlightRange;
    float preferred_highlight_begin = 0.0f;   // px
    float preferred_highlight_end   = 0.0f;

    // snapMode: a flick comes to rest with a row at the start of the
    // viewport (SnapToItem), or moves at most one row (SnapOneItem).
    enum Snap : int { NoSnap = 0, SnapToItem = 1, SnapOneItem = 2 };
    int snap_mode = NoSnap;

    // Header and footer: elements of the generated component, before the first
    // row and after the last. Inline scrolls with the rows, Overlay stays at the
    // viewport's edge, PullBack goes as the rows move on and comes back as they
    // move back.
    enum Place : int { Inline = 0, Overlay = 1, PullBack = 2 };

    // section.labelPositioning, as flags: a label before each section's
    // first row, the current section's label held at the viewport's start
    // until the next one pushes it off, and the next section's at its end.
    enum Labels : int { InlineLabels = 1, CurrentLabelAtStart = 2, NextLabelAtEnd = 4 };
    int section_labels = InlineLabels;

    // The label of row `row`'s section; "" beyond the rows or without sections.
    std::string section_of(int row) const;

    int section_count() const { return (int)heads_.size() + (sticky_ ? 1 : 0) + (next_label_ ? 1 : 0); }

    // ---- transitions ------------------------------------------------------------
    //
    // A row inserted plays `add`, a row removed `remove` before its copy goes,
    // a moved row `move`, the rows an insert, removal or move pushes along
    // `addDisplaced`, `removeDisplaced` or `moveDisplaced` -- or `displaced`
    // when the one for that change is not written -- and the rows first shown
    // `populate`. A copy whose row went stays, out of the rows, while its
    // `remove` plays and while ListView.delayRemove holds it.
    ListTransitions* transitions = nullptr;

    void set_delay_remove(void* copy, bool on);
    bool delay_remove(void* copy) const;

    // A copy's own content changed size or place: the rows are placed again in
    // the next tick, without the screen being laid out -- touched up, when no
    // row's size changed (touch_up()).
    void copies_changed()
    {
        copies_stale_ = true;
        want_next_frame();
    }

    // Runs ListView.onAdd and onRemove for what the last recompute changed.
    // True when any ran.
    bool run_events();

    int dying_count() const { return (int)dying_.size(); }

    void paint(const Ctx& c) override;
    void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;
    Item* header             = nullptr;
    Item* footer             = nullptr;
    int   header_positioning = Inline;
    int   footer_positioning = Inline;

    // ---- the model -------------------------------------------------------------

    // What changed, in order, since the last time; `now` is how many rows the
    // model has after all of it. Copies follow their rows: an inserted or
    // removed row shifts the copies after it, a moved one takes its copy along.
    void model_ops(const ModelOp* ops, size_t n, int now);

    // A count on its own -- `model: 20` -- growing or shrinking at the end.
    void set_count(int now);

    // ---- what it reports -----------------------------------------------------------

    // The copy showing `row`, or null when the row has none now.
    void* copy_at(int row) const;
    Item* item_at_index(int row) const;

    // The copy for `row`, made now if the row has none (DelegateModel.create()):
    // kept while the row is persisted, as any other copy
    // otherwise. Null beyond the rows.
    void* keep_copy(int row, const Ctx& c);

    // The row under a point in the content, in px; -1 for none.
    int index_at(float x, float y) const;

    // How many copies exist: those in view and in the cache.
    int live_count() const { return (int)live_.size(); }
    int pooled_count() const { return (int)pool_.size(); }

    // Where a row starts along the view and how big it is, in px, as the last
    // placement knew it: measured, or estimated.
    float row_start(int row) const;
    float row_size(int row) const;

    // ---- positioning --------------------------------------------------------------

    // ListView.PositionMode.
    enum Position : int { Beginning = 0, Center = 1, End = 2, Visible = 3, Contain = 4, SnapPosition = 5 };

    // Takes effect when the content is next placed, which is this frame's layout
    // or tick, once the rows around it are measured.
    void position_view_at_index(int row, int mode);
    void position_view_at_beginning();
    void position_view_at_end();

    void tick(const Ctx& c) override;

protected:
    void place_content(const Ctx& c) override;

    // GridView: every row is a cell `cell_main_` along the view and
    // `cell_cross_` across it, `cols_` cells to a line.
    bool  grid_       = false;
    float cell_main_  = 0.0f;
    float cell_cross_ = 0.0f;
    int   cols_       = 1;

    // Where a row's cell is across the view, from its start: 0 in a list.
    float cross_of(int row) const;

    // MasonryView: `cols_` columns `cell_cross_` px wide, `cross_gap_` px
    // apart; each row goes to the column that is shortest when its turn comes,
    // so a row never starts above the one before it and starts_ stays sorted.
    // Rows are measured at the column's width, all of them up to the window
    // (measure_ahead), so the columns the rows above went to do not change as
    // the view scrolls back over them.
    bool               masonry_        = false;
    float              cross_gap_      = 0.0f;
    std::vector<int>   col_of_;               // per row: its column
    float              tallest_        = 0.0f;   // px, the tallest row as starts_ last knew
    float              measured_cross_ = -1.0f;  // the column width sizes_ were measured at
    void               measure_ahead(const Ctx& c, int upto, const Constraints& cell);

private:
    struct Live
    {
        int   row    = 0;
        void* copy   = nullptr;
        Rect  at{};             // where the last placement arranged it
        bool  placed = false;   // ...if one did
    };

    int    live_index(int row) const;   // -1 when none
    bool   persisted(int row) const { return delegate.persisted && delegate.persisted(delegate.scope, row); }
    void*  obtain(int row, const Ctx& c);
    void   release(size_t at, bool may_pool);
    void   release_all();
    void   restart(int now);
    float  estimate() const;
    void   set_size(int row, float px);
    void   rebuild_starts();
    int    row_at(float pos) const;
    int    row_before(float end) const;
    bool   across() const { return !vertical; }
    // The placement runs right to left (see right_to_left): every rectangle
    // placed is turned over about the middle of the viewport. Worked out at
    // each placement.
    bool   reflect_ = false;
    bool   reflects() const { return (right_to_left != mirrored()) && (across() || grid_ || masonry_); }
    Rect   turned(Rect r) const
    {
        if (reflect_)
            r.x = 2.0f * viewport_.x + viewport_.w - r.x - r.w;
        return r;
    }
    // A row: in a GridView its cell is what is turned over, and the delegate
    // keeps its place at the cell's left.
    Rect   turned_row(Rect r) const
    {
        if (reflect_)
        {
            const float slot = grid_ ? (across() ? cell_main_ : cell_cross_) : r.w;
            r.x = 2.0f * viewport_.x + viewport_.w - r.x - slot;
        }
        return r;
    }
    float  axis_pos() const;
    void   set_axis_pos(float px);
    float  pending_target(float extent) const;
    float  content_end() const;
    float  range_begin(float extent) const;
    float  aligned(int row, float extent) const;
    float  track_target(float extent) const;
    int    nearest_row(float pos, float extent) const;
    void   release_flick(const Ctx& c);
    void   place_extras(const Ctx& c, float pos);
    void   follow_rows_changed(const ModelOp& op);
    bool   starts_section(int row) const;
    int    head_index(int row) const;
    void   drop_heads();
    void   shift_heads(const ModelOp& op);
    void*  label_copy(void*& copy, std::string& shown, const std::string& text, const Ctx& c);
    void   place_labels(const Ctx& c, float pos);
    float  content_pos(int row) const;
    void   note_positions(const ModelOp& op);
    void   retire(size_t at);
    void   place_dying(const Ctx& c, float pos);
    void   row_constraints(Constraints& con, Constraints& cell) const;
    bool   touch_up_ok();
    // What a placement reads besides the rows and the position: the view's own
    // fields as the last full placement saw them. Written from C++ with no
    // relayout() (a test's `section_labels`), a touch-up must not miss them.
    struct PlaceKey
    {
        float  f[16] = {};
        int    i[12] = {};
        void*  p[6]  = {};
        bool operator==(const PlaceKey& o) const
        {
            for (int k = 0; k < 16; ++k)
                if (f[k] != o.f[k])
                    return false;
            for (int k = 0; k < 12; ++k)
                if (i[k] != o.i[k])
                    return false;
            for (int k = 0; k < 6; ++k)
                if (p[k] != o.p[k])
                    return false;
            return true;
        }
    };
    PlaceKey place_key() const;
    PlaceKey placed_key_;
    bool   touch_up(const Ctx& c);
    bool   touch_up_end(const Ctx& c, Item* it, float placed_len, Rect& at, const Constraints& con);
    void   place_highlight(const Ctx& c, float pos);

    std::vector<Live>  live_;     // sorted by row
    std::vector<void*> pool_;     // reuseItems: copies set aside
    std::vector<float> sizes_;    // per row, px; < 0 never measured
    void scale_changed(float k) override;   // ...brought to a new display scale (Flickable)
    // A grid's and a masonry's: rows + 1 entries, where each row starts, and
    // the end. A list's starts are worked out when asked (row_start), from
    // the Fenwick trees below: a list summed every row again each time one was
    // measured, O(rows) a frame while a long list scrolled (review 2026-11-22b).
    std::vector<float> starts_;
    // A list whose rows are not all one fixed size: start(r) = lead + the
    // measured sizes before r + est x the rows before r not measured yet +
    // r x spacing; a measured row after unmeasured ones on a whole pixel.
    bool tree_starts() const { return !grid_ && !masonry_ && fixed_size < 0.0f; }
    bool list_starts() const { return !grid_ && !masonry_; }
    // Fenwick trees over sizes_: the measured sizes and how many are measured.
    // Built again (O(rows)) after a model op or a new scale; one O(log rows)
    // step per size set_size() writes in between.
    mutable std::vector<double> fw_sum_;
    mutable std::vector<int>    fw_n_;
    mutable bool                fw_valid_ = false;
    void fw_build() const;
    void fw_add(int row, double sum, int n);
    void fw_prefix(int r, double& sum, int& n) const;   // rows [0, r)
    // The first row in [0, rows] whose start is past `v` (upper) or at or
    // past it (lower): std::upper_bound / lower_bound over the starts.
    int start_bound(float v, bool upper) const;

    // What starts_ was last summed from; sizes_changed_ is set by whatever
    // changes sizes_.
    struct StartsKey
    {
        int   rows = -1, cols = 0;
        float lead = 0.0f, spacing = 0.0f, fixed = 0.0f, est = 0.0f, cell = 0.0f;
        bool  grid = false, masonry = false;
        bool operator==(const StartsKey& o) const
        {
            return rows == o.rows && cols == o.cols && lead == o.lead && spacing == o.spacing &&
                   fixed == o.fixed && est == o.est && cell == o.cell && grid == o.grid &&
                   masonry == o.masonry;
        }
    };
    StartsKey starts_key_;
    bool      sizes_changed_ = true;
    double known_sum_ = 0.0;
    int    known_n_   = 0;
    bool   counted_   = false;    // `rows` has been read from the delegate
    bool   stale_     = false;    // the rows changed since the content was placed
    bool   copies_stale_ = false; // a copy's own content changed since (copies_changed())
    Rect     placed_vp_{};            // the viewport the content was last placed in
    uint32_t placed_layout_gen_ = 0;  // ...and the layout generation then
    float    window_pos_     = 0.0f;   // the position its window of rows was worked out at
    bool     window_settled_ = false;  // ...and whether another placement would make the same one
    float    placed_head_ = 0.0f, placed_foot_ = 0.0f;   // the header's and footer's lengths placed with
    Rect     head_at_{ 0.0f, 0.0f, -1.0f, -1.0f };      // ...and where they went (w < 0: nowhere)
    Rect     foot_at_{ 0.0f, 0.0f, -1.0f, -1.0f };
    bool   changed_   = false;    // ...and the position may be past the end now
    int    pending_row_  = -1;    // positionViewAtIndex, waiting for a placement
    int    pending_mode_ = 0;
    int    pending_edge_ = 0;     // -1 the very beginning, 1 the very end

    int    current_         = -1;
    // currentIndexCleared: the last write of currentIndex was -1, so
    // none stays none when rows come; any other write leaves the view to
    // start new rows at row 0,  (review 2026-11-02g -- it was
    // "ever written", and a list emptied and refilled kept -1).
    bool   current_cleared_ = false;
    bool   track_           = false;   // the current row changed: move the view to it
    bool   placed_once_     = false;
    // Painted at least once: until then a current row the view goes to is
    // gone to at once, however many placements it takes -- the first ones can
    // come before the rows and the highlight range have their sizes (bindings
    // that read the view's own height), and the jump made then lands nowhere.
    bool   painted_once_    = false;
    // The current row was made current before the first placement: the row
    // the view opens on, gone to at once until painted (above). One made
    // current later glides, painted or not.
    bool   opening_         = false;
    float  lead_            = 0.0f;    // px before the first row: header, range
    float  tail_            = 0.0f;    // px after the last row: footer, range
    float  hl_pos_          = 0.0f;    // where the highlight is along the view, content px
    float  hl_size_         = -1.0f;   // how long it is along the view, px; below 0 not yet
    bool   hl_placed_       = false;
    float  pull_head_       = 0.0f;    // PullBack header: how far it is pulled back, <= 0
    float  pull_foot_       = 0.0f;    // PullBack footer: >= 0
    float  last_pos_        = 0.0f;
    bool   was_dragging_    = false;
    int    drag_row_        = -1;      // the row aligned when a drag began

    // Section labels: one before each section's first row in the window, and
    // the ones held at the viewport's ends.
    struct Head
    {
        int   row  = 0;
        void* copy = nullptr;
        float size = 0.0f;
    };
    std::vector<Head> heads_;
    void*       sticky_     = nullptr;
    std::string sticky_text_;
    void*       next_label_ = nullptr;
    std::string next_text_;
    // The last two rows' section texts, within one placement (place_content()
    // forgets them at its top): walking the rows, starts_section() asked the
    // delegate for row r and for r - 1 afresh at every row, and a labelled row
    // asked a third time (review 2026-12-11 A6).
    mutable int         sec_row_[2] = { -1, -1 };
    mutable std::string sec_text_[2];
    const std::string&  section_kept(int row) const;

    // Transitions: where each copy was before the rows changed, and which run
    // it is due; copies made for inserted rows; copies whose rows went.
    struct Was
    {
        void* copy = nullptr;
        float at    = 0.0f;   // content px along the view
        float cross = 0.0f;   // and across it
        int   kind  = 0;
    };
    std::vector<Was>   was_;
    std::vector<int>   added_rows_;
    std::vector<void*> to_announce_;   // onAdd, next run_events()
    struct Dying
    {
        void* copy    = nullptr;
        float at      = 0.0f;
        float cross   = 0.0f;
        float size    = 0.0f;
        bool  delay   = false;
        bool  told    = false;         // onRemove has run
        bool  started = false;         // its remove transition has begun

        // What a transition may animate, as it was when the row went: put back
        // before the copy is set aside for reuse.
        float opacity  = 1.0f;
        float scale    = 1.0f;
        float rotation = 0.0f;
    };
    std::vector<Dying> dying_;
    bool               populated_ = false;

    // End reached: whether the end was within reach at the last placement, the
    // row count the handler last ran for, and a run due in the next tick.
    bool near_end_   = false;
    bool fire_end_   = false;
    int  fired_rows_ = -1;
    void check_end(float pos, float extent);
};

// GridView: a ListView of cells. FlowLeftToRight fills lines across a
// vertical view; FlowTopToBottom fills columns down a horizontal one. Cells are
// `cell_width` by `cell_height` px, 100 dp each when not written. No sections;
// keys move a cell along a line and a line across them.
class GridView : public ListView
{
public:
    enum Flow : int { FlowLeftToRight = 0, FlowTopToBottom = 1 };

    GridView();

    float cell_width  = -1.0f;
    float cell_height = -1.0f;
    int   flow        = FlowLeftToRight;

    // How many cells a line holds, as the last placement worked it out.
    int columns() const { return cols_; }

protected:
    void place_content(const Ctx& c) override;
};

// A masonry of cards, as a staggered grid: `columns` columns of equal width,
// `column_spacing` px apart, each row placed under the column that is shortest
// when its turn comes, its height its own. Vertical only. The delegate is
// given the column's width. No sections; the keys move a row at a time.
class MasonryView : public ListView
{
public:
    MasonryView();

    int   columns        = 2;
    float column_spacing = 0.0f;   // px

    // px, as the last placement worked it out.
    float column_width() const { return cell_cross_; }

    // ...or the columns were changed since.
    bool placement_stale() const override
    {
        return ListView::placement_stale() || columns != placed_columns_ ||
               column_spacing != placed_spacing_;
    }

protected:
    void place_content(const Ctx& c) override;

private:
    int   placed_columns_ = -1;
    float placed_spacing_ = -1.0f;
};

} // namespace dil
