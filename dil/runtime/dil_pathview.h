// DIL - PathView. Included by generated code that writes one.
//
// PathView: a model's rows placed along a path, one copy of the delegate
// each, centred on its point. A finger drags them along the path and flicks
// them; with a highlight range enforced -- the default -- they come to rest
// with a row at the range's start, and that row is the current one.
//
// Where the rows are is `offset`, in rows: with `shown` rows on the path
// (pathItemCount, or all of them), row i sits at
//
//     ((i + offset) mod count + begin * shown) mod count  /  shown
//
// of the rows' share of the way along, where `begin` is
// preferredHighlightBegin when a range or a snap is in force, and offset wraps
// at the row count. A row at 1 or beyond is off the path: kept, when the cache
// holds it, not drawn.
//
// The path is the one a Shape draws -- the same PathStep elements -- with
// PathAttribute and PathPercent marks written between them. An attribute is 0
// at the path's start unless written there, and moves linearly with distance
// between the marks that set it, back to its start value by the end unless set
// again. A percent mark says what share of the rows lies before that point;
// rows are spread evenly inside each stretch between such marks. A copy reads
// an attribute as `PathView.<name>` and hears it change through
// ViewDelegate::placed.
//
// Everything in px, from the view's top-left. Defined in dil_pathview.cpp, so a
// screen with no PathView links none of it.
#pragma once

#include "dil/runtime/dil_view.h"

namespace dil {

// PathMark, a PathAttribute or a PathPercent, is in dil_shape.h: a ShapePath
// may hold a PathPercent too, and ignores it.

// `path: Path { startX; startY; PathLine { } PathAttribute { } ... }`: where it
// starts, in px from the view's top-left, and its elements and marks in the
// order written. The constructor adds them; bindings write into each.
struct ViewPath
{
    struct Entry
    {
        PathStep* step = nullptr;
        PathMark* mark = nullptr;
    };

    float start_x = 0.0f, start_y = 0.0f;
    int   attribute_count = 0;   // how many names the PathAttributes use
    std::vector<Entry> entries;

    void add_step(PathStep* s)
    {
        Entry e;
        e.step = s;
        entries.push_back(e);
    }
    void add_mark(PathMark* m)
    {
        Entry e;
        e.mark = m;
        entries.push_back(e);
    }
};

class PathView : public ItemContainer
{
public:
    bool shifts_by_frame() const override { return false; }   // its places are its arrange()'s

    PathView();
    ~PathView() override;

    // The rows moved since they were placed (see dil::watch_placement()).
    bool placement_stale() const override;

    // ---- the path ----------------------------------------------------------------
    ViewPath* path = nullptr;

    // As the path was last built: whether it ends where it starts, and its length.
    bool  path_closed() const { return closed_; }
    float path_length() const { return length_; }

    // ---- written by generated bindings ---------------------------------------
    int   path_item_count  = -1;   // < 0: every row is on the path
    int   cache_item_count = 0;    // rows kept beyond the path's ends

    enum Range : int { NoHighlightRange = 0, ApplyRange = 1, StrictlyEnforceRange = 2 };
    int   highlight_range_mode      = StrictlyEnforceRange;
    float preferred_highlight_begin = 0.0f;   // shares of the path, 0..1
    float preferred_highlight_end   = 0.0f;

    enum Snap : int { NoSnap = 0, SnapToItem = 1, SnapOneItem = 2 };
    int snap_mode = NoSnap;

    // Which way the rows go to reach the current one: the shorter way round, or
    // always towards higher rows (offset falling), or lower ones.
    enum Movement : int { Shortest = 0, Positive = 1, Negative = 2 };
    int movement_direction = Shortest;

    bool  interactive             = true;
    float drag_margin             = 0.0f;      // px from the path a press may start a drag
    float flick_deceleration      = 100.0f;    // accepted: the fling curve decides how far a throw goes
    float maximum_flick_velocity  = 2500.0f;   // dp / s
    int   highlight_move_duration = 300;       // ms

    // An element of the generated component, drawn under the rows: at the range's
    // start when it is enforced, moving to the current row otherwise.
    Item* highlight = nullptr;

    // How many rows, as bindings read `count`.
    int rows = 0;

    ViewDelegate delegate;

    // The copy for a row, made now if it has none: a DelegateModel's create(),
    // as ListView::keep_copy. None beyond the rows. 2026-12-08.
    void* keep_copy(int row, const Ctx& c);

    // ---- where the rows are ------------------------------------------------------
    float offset() const { return offset_; }
    void  set_offset(float v);

    int  current_index() const { return current_; }
    void set_current_index(int row);
    void increment_current_index();
    void decrement_current_index();

    // Beginning, Center and End put the row at the first, middle or last place
    // shown; Visible and Contain bring one that does not show to the nearer
    // end; SnapPosition puts it at the current place.
    enum Position : int { Beginning = 0, Center = 1, End = 2, Visible = 3, Contain = 4, SnapPosition = 5 };
    void position_view_at_index(int row, int mode);

    bool moving() const { return dragging_ || motion_.kind != Motion::Still; }
    bool flicking() const { return motion_.kind == Motion::Throw; }
    bool dragging() const { return dragging_; }

    // ---- what it reports -------------------------------------------------------------

    void* copy_at(int row) const;
    Item* item_at_index(int row) const;

    // The row whose copy is under a point, px from the view's top-left; -1.
    int index_at(float x, float y) const;

    int live_count() const { return (int)live_.size(); }

    // What the copy of `row` reads: an attribute where it is on the path, and
    // whether it is on the path. 0 and false for a row off it.
    float attribute(int row, int k) const;
    bool  on_path(int row) const;

    // The point, and an attribute, where `percent` (0..1) of the rows lies
    // before.
    Vec2  point_at(float percent) const;
    float attribute_at(int k, float percent) const;

    // A copy's own content changed: placed again in the next tick -- touched
    // up where it is, when nothing else moved (touch_up()).
    void copies_changed()
    {
        copies_stale_ = true;
        want_next_frame();
    }

    // ---- the model -----------------------------------------------------------------
    void model_ops(const ModelOp* ops, size_t n, int now);
    void set_count(int now);

    void arrange(const Ctx& c, Rect final_rect) override;
    void tick(const Ctx& c) override;
    void paint(const Ctx& c) override;

protected:
    // A window onto a path: it takes the room it is given.
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }

private:
    // One point of a piecewise linear curve: `y` at `x`, x never falling.
    struct Knot
    {
        float x = 0.0f, y = 0.0f;
    };
    using Curve = std::vector<Knot>;

    // A row's copy, and where it was when last placed.
    struct Live
    {
        int   row  = 0;
        void* copy = nullptr;
        float at   = -1.0f;   // share of the rows; < 0: not placed yet
    };

    // The finger.
    class Grip : public PointerHandler
    {
    public:
        explicit Grip(PathView& v);

        void handle_press(const Ctx& c, EventPoint& p) override;
        void handle_move(const Ctx& c, EventPoint& p) override;
        void handle_release(const Ctx& c, EventPoint& p) override;
        void handle_cancel(const Ctx& c, EventPoint& p) override;
        bool approves_takeover(const PointerHandler& by) const override;

    private:
        Vec2 local(Vec2 screen) const;

        PathView& v_;
        int32_t   point_ = -1;
        Vec2      start_{};        // the press, from the view's corner
        float     last_  = 0.0f;   // where on the path the finger was
    };

    // Motion the view makes on its own: eased to a place, or thrown.
    struct Motion
    {
        enum Kind : uint8_t { Still, Glide, Throw };
        Kind   kind    = Still;
        float  from    = 0.0f;   // offset at the start
        float  by      = 0.0f;   // rows to go; the offset wraps as it goes
        float  t       = 0.0f;
        float  dur     = 0.0f;   // s
        double clock   = 0.0;    // the frame clock at t = 0, once stepped
        bool   clocked = false;
    };

    // What a placement depends on: the same again, and only copies whose own
    // content changed are arranged.
    struct Basis
    {
        Rect     frame{};
        float    offset = 0.0f, highlight = 0.0f, begin = 0.0f, end = 0.0f;
        int      rows = -1, current = -1, items = 0, cache = 0, range = 0, snap = 0;
        uint32_t layout = 0, path = 0;
        bool     mirror = false, inherit = false;
    };

    bool  build_path(const Ctx& c);
    static float along(const Curve& c, float x);
    static float inverse(const Curve& c, float y);
    Vec2  point_at_length(float len) const;
    float nearest(Vec2 p, float* dist) const;
    float px_per_share(float percent) const;
    Vec2  tangent(float percent) const;

    int   shown() const;
    bool  have_range() const;
    bool  strict() const;
    bool  rests_on_rows() const { return strict() || snap_mode != NoSnap; }
    float begin_share() const;
    float slot(int row) const;
    int   row_at_start() const;

    void  put_offset(float v);
    void  move_by_model(float offset);
    void  bring_in(int was);
    void  glide_to(float offset, int tie);
    void  settle();
    void  throw_by(const Ctx& c, float px_per_second, float percent);
    void  stop_motion();
    void  step_motion(const Ctx& c);

    void  restart(int now);
    int   live_index(int row) const;
    void* make_copy(int row, const Ctx& c);
    void  release(size_t at);
    Item* item_of(const Live& l) const;
    void  centre(const Ctx& c, Item* it, float percent) const;
    Basis basis() const;
    bool  touch_up(const Ctx& c);
    void  place_or_touch_up(const Ctx& c);
    void  place(const Ctx& c);

    // The path, flattened, in px from the view's corner, and what its marks say.
    std::vector<Vec2>  pts_;
    std::vector<float> lens_;       // how far along each point is
    std::vector<Curve> values_;     // per attribute: value over length
    Curve              spread_;     // share of the rows -> length
    float              length_ = 0.0f;
    bool               closed_ = false;
    // What it was built from.
    std::vector<PathStep> built_steps_;
    std::vector<Knot>     built_marks_;   // (attribute, value), in order
    float                 built_scale_ = -1.0f, built_x_ = 0.0f, built_y_ = 0.0f;
    uint32_t              path_gen_ = 0;

    std::vector<Live> live_;        // sorted by row
    float  offset_         = 0.0f;
    int    current_        = -1;
    int    pending_current_ = -1;   // written while there were no rows to take it
    bool   offset_written_ = false;
    bool   counted_        = false;
    bool   stale_          = true;
    bool   copies_stale_   = false;   // a copy's own content changed since the last placement
    bool   retell_         = false;   // every copy hears `placed` at the next placement
    bool   placed_once_    = false;
    bool   dragging_       = false;
    bool   to_current_     = false;   // gliding to the current row, which stays it
    Motion motion_;
    int    wanted_position_row_ = -1, wanted_position_mode_ = 0;   // asked before the rows were counted
    // The highlight, in shares of the rows: where it is, and the move to the
    // current row when no range is enforced.
    float  hl_at_   = 0.0f;
    float  hl_from_ = 0.0f;
    float  hl_t_    = 1.0f;
    int    hl_row_  = -1;
    Basis  placed_;

    Grip grip_{ *this };
};

} // namespace dil
