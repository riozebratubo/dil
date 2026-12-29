// DIL - Flickable, the ScrollView built on it, and the ScrollBar and
// ScrollIndicator a Flickable can carry.
//
// Flickable: content larger than the viewport, dragged and flicked, with
// what happens at the edges -- stop, drag past and spring back, or be thrown
// past and spring back -- chosen by `boundsBehavior`. Its children are placed
// as an Item places them, in the content's own coordinates, which move by
// contentX and contentY.
//
// ScrollView is one of these with DIL's own names and behaviour: one child,
// one axis, `offset` for the position, stopping at the ends, and handing a
// drag to the list around it when it is already at the end the drag heads for.
//
// What a flick coasts along is Android's, not a desktop toolkit's: the OverScroller spline
// in dil_fling.h, so a list comes to rest where a Java one would. the desktop's
// `flickDeceleration` no longer drives it, and `friction` is the way out --
// set it above zero and the axis goes back to the exponential decay DIL used
// before.
//
// Defined in dil_flick.cpp; the bars in dil_scrollbar.cpp, so a Flickable with no
// bar links none of their code.
#pragma once

#include "dil/runtime/dil_input.h"

namespace dil {

// How far a wheel notch scrolls every view of the app (Flickable, ListView,
// GridView, TableView, ScrollView) -- a desktop app's setting, not a
// property: one for the whole app, as the system's own is.
//
// By default a notch moves `scale` times the view's `wheel_step` share of
// what it shows (0.15 of the viewport). With `line_dp` > 0 a notch moves
// lines instead, as Windows' own lists do: `lines` lines
// of `line_dp` dp each; `lines` < 0 asks the system how many (on Windows the
// "lines to scroll at a time" of the mouse settings, read at each notch, so a
// change there applies at once; a page when it says one screen at a time).
struct WheelScroll
{
    float scale   = 1.0f;
    float line_dp = 0.0f;
    float lines   = -1.0f;
};
void               set_wheel_scroll(const WheelScroll& w);
const WheelScroll& wheel_scroll();

// The system's lines a notch: what WheelScroll asks when `lines` < 0. A
// desktop host installs where it reads them; without one, 3 (the usual
// default everywhere). < 0 back from it: a page a notch.
using WheelLinesHook = float (*)();
void  set_wheel_lines_hook(WheelLinesHook hook);
float system_wheel_lines();

// Pull to refresh: how a Flickable with
// `pullToRefresh` draws and measures its pull. A style's theme.dil registers
// where the look comes from (asked at each use, so a dark/light flip shows at
// once); none gives Material's.
namespace pull {
struct Look
{
    // 0: Material's -- the content stays put and a disc with a spinner comes
    // down over it, following the finger at half its speed. 1: iOS's -- the
    // content itself is pulled down and a spinner shows in the gap.
    int      mode      = 0;
    float    threshold = 80.0f;    // dp: let go past this, it refreshes
    float    max       = 120.0f;   // dp: no further than this
    float    size      = 40.0f;    // dp: the disc (mode 0)
    float    stroke    = 3.0f;     // dp: the spinner's line
    float    spinner   = 24.0f;    // dp: the spinner's width across
    uint32_t disc      = 0xFFFFFFFFu;
    uint32_t arc       = 0xFF6750A4u;
};
// Returns true, for a static initialiser.
bool set_look_source(void (*source)(Look&));
void look(Look& out);
} // namespace pull

class Flickable : public ItemContainer
{
public:
    // Its content's place is its own arrange()'s.
    bool shifts_by_frame() const override { return false; }

    // Flickable.boundsBehavior.
    enum class Bounds : uint8_t
    {
        StopAtBounds,             // the content never leaves its bounds
        DragOverBounds,           // a finger can pull it past, and it springs back
        OvershootBounds,          // a flick can carry it past, and it springs back
        DragAndOvershootBounds,   // both: default
    };

    // Flickable.flickableDirection.
    enum class Direction : uint8_t
    {
        Auto,                     // along each axis where the content is not the viewport's size
        Horizontal,
        Vertical,
        HorizontalAndVertical,
        // AutoFlickIfNeeded: along each axis where the content is
        // bigger than the viewport. On a ScrollView it keeps its axis and
        // takes a drag only while the content runs past the viewport (a
        // menu whose rows all fit is not pulled about).
        AutoIfNeeded,
    };

    Flickable();
    ~Flickable() override;

    // The position moved since the content was placed (see dil::watch_placement()).
    bool placement_stale() const override;

    Flickable* as_flickable() override { return this; }

    // Whether a ScrollBar (or ScrollIndicator) is attached along this axis.
    bool has_bar(bool vertical) const { return (vertical ? bar_v_ : bar_h_) != nullptr; }
    Item* bar(bool vertical) const { return vertical ? bar_v_ : bar_h_; }   // ...and which

    // contentWidth and contentHeight as written, in px; < 0 is not written, and
    // then the content is as big as the children's extent.
    float content_width  = -1.0f;
    float content_height = -1.0f;

    Bounds    bounds_behavior     = Bounds::DragAndOvershootBounds;
    // Set on a view that hands a drag towards an end it is at to whatever
    // holding it scrolls along that axis too, rather than pulling itself past
    // (Android's nested scrolling): a TextArea's own text, so it never traps
    // a scrolling form. Off, an elastic view keeps the drag and
    // bounces -- a zoomed graph inside a SwipeView does not turn the page.
    bool      nested_hand_off     = false;
    // Set by a control that takes a pull down at the top for itself
    // (LargeTopAppBar growing back, BottomSheet lowering; review 2026-11-23):
    // a drag down at the start is this view's and goes past it even when it
    // stops at its bounds, so contentY goes below 0 for the control to take.
    // The control puts back whatever of it it does not take (shift_y).
    // A count, as more than one such control can watch one view.
    int       nested_pull_top     = 0;
    // How much of a wheel turned back at the start such a control still takes,
    // in dp (LargeTopAppBar: what it has shrunk by): contentY goes below 0 by no
    // more than that, for the control to put back in the same frame. 0: a wheel
    // at the start is whatever holds this view's (review 2026-12-22).
    float     nested_wheel_top    = 0.0f;
    // Counts the vertical wheel notches taken: a wheel leaves no motion behind,
    // so this is how such a control tells one from the app scrolling the view.
    int       wheels_y            = 0;

    // Controls that hold this view by pointer (`property element`) hear when
    // it goes, and let go of it: on_gone() adds one, forget_gone() takes the
    // ones with that ctx off again (call it from the control's own end).
    using GoneFn = void (*)(void* ctx);
    void on_gone(GoneFn fn, void* ctx);
    void forget_gone(void* ctx);

    // The other half: controls that look for a view inside them (BottomSheet,
    // PullToRefresh) hear when any Flickable is made, and look again then --
    // a view in an `if` or a Loader that comes later -- rather than polling
    // (review 2026-11-23b: a sheet with no list woke the app 4 times a
    // second). Called from the new view's constructor, before it is in a
    // tree: look later (Dil.callLater), not from inside the call.
    static void on_born(GoneFn fn, void* ctx);
    static void forget_born(void* ctx);

    // The list a control built round one follows (BottomSheet, PullToRefresh):
    // the first view under `box`, depth first, that is shown, is laid out
    // with what holds it (not a popup's content written there: a ComboBox's
    // list), may scroll up and down, and is not an editor's own text
    // (nested_hand_off: a TextArea). The first Flickable of any kind used to
    // be taken -- a TabBar's row, a TextArea, a popup's list written above
    // the real one (controls review 2026-12-25). Null when there is none.
    static Flickable* first_list_in(Item& box);

    // Set on a view that brings a caret into sight sideways too (reveal()):
    // a TextArea's own, whose lines do not wrap. Off, reveal() only ever
    // scrolls up and down -- a pager's row must not be nudged across by a
    // field on one of its pages taking the focus.
    bool      reveal_h            = false;

    // ---- pull to refresh ------------------------------
    //
    // On, a drag down at the top end pulls (pull::Look says how); let go past
    // the threshold and refresh_count() moves on -- what `onRefresh` hears --
    // and the indicator holds at the threshold for as long as `refreshing`
    // (the app's) says, then goes. `pull_paints` off leaves the drawing to a
    // PullToRefresh around the view, which reads pull_px().
    bool      pull_refresh        = false;
    bool      refreshing          = false;
    bool      pull_paints         = true;
    float     pull_px() const { return pull_; }
    int       refresh_count() const { return (int)refresh_count_; }
    Direction flickable_direction = Direction::Auto;
    bool      interactive         = true;
    // acceptedButtons: the mouse buttons a drag scrolls it
    // with, as bits; Dil.NoButton leaves a mouse drag to what is inside (a
    // file list's rows dragged out). A finger and the wheel scroll it whatever
    // this says.
    int       accepted_buttons    = 1;   // Dil.LeftButton

    // In dp per second squared and dp per second, turned into pixels by the
    // display density where they are used. The velocities are Android's, from
    // ViewConfiguration: a lift slower than the minimum throws nothing, and
    // anything above the maximum is clamped to it. The earlier numbers were 1500 and
    // 2500, and the deceleration is only read now by whatever opts out of the
    // Android curve -- see `friction` -- and by a view working out which row a
    // flick would land on.
    float flick_deceleration     = 1500.0f;
    float maximum_flick_velocity = 8000.0f;
    float minimum_flick_velocity = 50.0f;

    // > 0: the axis leaves Android's fling curve and slows by this share of its
    // speed each second instead, which is how a ScrollView used to coast.
    float friction = 0.0f;

    // A wheel notch moves the content this share of the viewport (times the
    // app's WheelScroll::scale), unless the app asked for lines (WheelScroll).
    float wheel_step = 0.15f;

    // ---- where the content is -------------------------------------------------
    //
    // px from the content's start; negative, or past the end, while it is pulled
    // or thrown beyond its bounds. Setting one stops whatever motion there was;
    // the next frame keeps it inside the bounds.
    float content_x() const { return flip_x ? -h_.pos - viewport_.w : h_.pos; }
    float content_y() const { return v_.pos; }
    void  set_content_x(float px);
    void  set_content_y(float px);

    // How far the pull has gone, 0..1 of the threshold (more past it), and the
    // spinner's turn while refreshing, in turns: for a PullToRefresh drawing
    // its own.
    float pull_progress(const Ctx& c) const;
    float pull_spin() const { return spin_; }

    // Moves the content by `px` along y WITHOUT stopping what moves it: a
    // finger dragging it goes on from the new place, a fling or a glide runs
    // on shifted by the same amount. What something that takes part of a
    // scroll for itself uses -- a collapsing app bar that shrinks before the
    // list scrolls, a bottom sheet that rises before its list does (Android's
    // nested scrolling, done after the fact within the frame).
    void  shift_y(float px);

    // The horizontal axis runs right to left on screen (a ListView laid out
    // Dil.RightToLeft sets it): the content starts at the right, a finger
    // dragging right moves on towards its end, and contentX reads 
    // does there -- the content's start is x 0 and it runs into negative x, so
    // contentX starts at minus the view's width and originX is minus the
    // content's width; atXBeginning and atXEnd are the left and right ends,
    // and the visible area is measured from the left. Inside,
    // h_.pos still counts from the content's start.
    bool  flip_x = false;
    // h_.pos, from the content's start, whichever way it runs (ScrollBar).
    void  set_scroll_x(float px);
    float origin_x() const { return flip_x ? -content_.w : 0.0f; }

    // What a `contentX: ...` or `contentY: ...` binding writes: a
    // move to there, which a finger then moves on from without undoing the
    // binding -- it moves the content again only when what it reads changes.
    struct ContentTo
    {
        Flickable* f;
        bool       y;
        // (Any number: a state puts back a double.)
        template <class N>
        ContentTo& operator=(N px)
        {
            if (y)
                f->set_content_y((float)px);
            else
                f->set_content_x((float)px);
            return *this;
        }
        // Read, it is where the content is: what an alias of contentY gives,
        // where a Behavior on it starts from and what a state puts back.
        operator float() const { return y ? f->content_y() : f->content_x(); }
    };
    ContentTo content_x_to{ this, false };
    ContentTo content_y_to{ this, true };

    // How big the content is, as of the last time it was placed, in px.
    Size content_size() const { return content_; }

    // The rectangle the content is seen through: the frame, less a ScrollView's
    // padding.
    Rect viewport() const { return viewport_; }

    // Children are placed in the content, moved by where it was last placed.
    Vec2 child_origin() const override
    {
        return Vec2(viewport_.x - h_.placed, viewport_.y - v_.placed);
    }

    float max_x() const;
    float max_y() const;

    // ---- what it reports ------------------------------------------------------
    bool at_x_beginning() const;
    bool at_x_end() const;
    bool at_y_beginning() const;
    bool at_y_end() const;

    bool moving() const { return moving_h() || moving_v(); }
    bool moving_h() const;
    bool moving_v() const;
    bool flicking() const { return flicking_h() || flicking_v(); }
    bool flicking_h() const { return !h_.dragging && h_.vel != 0.0f; }
    bool flicking_v() const { return !v_.dragging && v_.vel != 0.0f; }
    bool dragging() const { return h_.dragging || v_.dragging; }
    bool dragging_h() const { return h_.dragging; }
    bool dragging_v() const { return v_.dragging; }

    // originX and originY: where the content starts. Here that is always
    // 0, since contentX and contentY count from it.
    float origin() const { return 0.0f; }

    float horizontal_velocity() const { return h_.vel; }   // px per second
    float vertical_velocity() const { return v_.vel; }

    // visibleArea: where the viewport is over the content, and how much of it
    // shows, each as a share of the content.
    float visible_x_position() const;
    float visible_width_ratio() const;
    float visible_y_position() const;
    float visible_height_ratio() const;

    // Different after every frame the content moved in: what generated code
    // polls, as it polls a ScrollView's offset.
    float scroll_serial() const { return serial_; }

    // Whether the content can move along an axis now.
    virtual bool can_flick_h() const;
    virtual bool can_flick_v() const;
    // Something holding this one scrolls along that axis now (a SwipeView
    // across a page that scrolls passes the plain wheel on to it).
    bool ancestor_scrolls(bool vertical) const;

    // An editor inside wants `r` in view above the keyboard: the content moves
    // if it can, and this says whether it did.
    bool reveal(Rect r, float margin) override;

    void arrange(const Ctx& c, Rect final_rect) override;
    void paint(const Ctx& c) override;
    void tick(const Ctx& c) override;
    void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;

protected:
    // A ScrollView's offset was written since the last tick: tick() puts it
    // inside the content rather than springing it back.
    bool written_x_ = false;
    bool written_y_ = false;
    // contentX or contentY was written (a handler, a binding, a ScrollBar's
    // grip): a ListView on its way to the current row stops going there.
    bool content_written_ = false;

    // The display scale the positions are in the pixels of: when it changes
    // (a window on another monitor) they are brought along, so the content
    // keeps showing what it showed (review 2026-11-14).
    float pos_scale_ = 0.0f;
    // ...and what a view keeps in pixels beside them: `k` is the new scale
    // over the old one.
    virtual void scale_changed(float k) { (void)k; }
    void follow_scale(float scale);
    void before_write();

    // A viewport takes whatever room it is given: 0 x 0 on its own.
    Size measure_content(const Ctx& c, Constraints con) override;

    // The viewport inside a given frame.
    virtual Rect inner_rect(Rect r) const { return r; }

    // Measures what is inside, sets content_, and arranges it at the current
    // position. The frame is put back afterwards by whoever calls it.
    virtual void place_content(const Ctx& c);

    // Places the content again now, outside a layout pass, and says so to what
    // polls scroll_serial(): a view whose rows changed.
    void replace_now(const Ctx& c);

    // What bindings reading the content see has changed without it moving.
    void bump_serial();

    // Records the position as placed; one that moved since the last placing
    // moves the serial too, whoever placed it (the layout pass, or tick()).
    void note_placed();

    // A finger, a stylus or a mouse dragging the content, and the throw it
    // leaves; a wheel never goes past the ends (handle_wheel clamps), but for
    // what nested_wheel_top asks.
    bool allows_drag_over() const
    {
        return bounds_behavior == Bounds::DragOverBounds ||
               bounds_behavior == Bounds::DragAndOvershootBounds;
    }
    bool allows_overshoot() const
    {
        return bounds_behavior == Bounds::OvershootBounds ||
               bounds_behavior == Bounds::DragAndOvershootBounds;
    }


    // One axis of motion.
    struct Motion
    {
        float pos      = 0.0f;   // px
        float vel      = 0.0f;   // px per second, positive towards the content's end
        float placed   = 0.0f;   // where the content was last arranged
        bool  dragging = false;

        // On its way to a position of its choosing -- a view snapping to a
        // row, or showing its current one -- easing out over `dur` seconds.
        bool  gliding  = false;
        float from     = 0.0f;
        float to       = 0.0f;
        float t        = 0.0f;
        float dur      = 0.0f;

        // Coasting along Android's fling curve: where the throw started, how
        // far and how long it runs, and how far into it the axis is.
        bool  flinging = false;
        float f_from   = 0.0f;
        float f_dist   = 0.0f;   // signed
        float f_t      = 0.0f;
        float f_dur    = 0.0f;

        // The frame time a glide's or a fling's time counts from, once its
        // first step has been taken (see motion_time() in dil_flick.cpp).
        double clock   = 0.0;
        bool   clocked = false;

        // The end the last step() worked against (-1: none yet): an end that
        // came nearer under an axis at rest puts it there at once (step()).
        float seen_max = -1.0f;

        // Whatever was moving it, stopped where it stands.
        void halt()
        {
            vel      = 0.0f;
            gliding  = false;
            flinging = false;
        }
    };

    // Moves an axis to `to` over `seconds`, stopping whatever motion it had; a
    // finger on the content stops it.
    static void glide(Motion& m, float to, float seconds);

    // A finger has lifted at `v` px per second along the axis: clamped to the
    // velocities above, dropped when it is too slow to be a throw, and
    // otherwise handed to Android's fling curve.
    void start_fling(const Ctx& c, Motion& m, float v);

    Motion h_, v_;
    Size   content_{};
    Rect   viewport_{};

    // contentWidth and contentHeight as they were when the content was last
    // placed: a binding that changes either re-places it, without a layout pass.
    float  placed_cw_ = -1.0f;
    float  placed_ch_ = -1.0f;

private:
    // The finger: a filter, so it hears presses its children take, and takes the
    // gesture over once it is a drag along an axis the content can move on.
    class Flick : public PointerHandler
    {
    public:
        explicit Flick(Flickable& f);

        void handle_press(const Ctx& c, EventPoint& p) override;
        void handle_move(const Ctx& c, EventPoint& p) override;
        void handle_release(const Ctx& c, EventPoint& p) override;
        void handle_cancel(const Ctx& c, EventPoint& p) override;
        bool handle_wheel(const Ctx& c, const InputEvent& e) override;
        bool approves_takeover(const PointerHandler& by) const override;

    private:
        void stop(EventPoint* p);

        Flickable& f_;
        int32_t    point_    = -1;
        bool       dragging_ = false;
        bool       multi_    = false;   // a second finger came down before a drag began
        Vec2     last_{};
    };

    void replace(const Ctx& c);
    void step(const Ctx& c, Motion& m, float max, bool can);
    void drag_by(const Ctx& c, Motion& m, float delta, float max);

    Flick  flick_{ *this };
    Item*  bar_v_  = nullptr;   // a ScrollBar or a ScrollIndicator, which attach themselves
    static bool standalone_bar(const Item* bar);
    Item*  bar_h_  = nullptr;
    float  serial_ = 0.0f;
    // Pull to refresh: how far pulled (px), whether a refresh was just asked
    // for and the app has not said `refreshing` yet (and for how long), how
    // many were asked for, the spinner's turn.
    float    pull_          = 0.0f;
    bool     pull_pending_  = false;
    float    pull_wait_     = 0.0f;
    uint32_t refresh_count_ = 0;
    float    spin_          = 0.0f;
    struct Gone
    {
        GoneFn fn;
        void*  ctx;
    };
    std::vector<Gone> gone_;
    // The pull's share of a vertical drag (drag_by), its settling (tick) and
    // its picture (paint).
    bool  pull_drag(const Ctx& c, float delta, float max);
    bool  pull_tick(const Ctx& c);   // true: it moved the content itself (held open)
    void  pull_paint(const Ctx& c) const;

    // Counts wheel notches taken. A notch jumps the content without making it
    // move, so the bars watch this to show for a wheel as they do for a drag (there a
    // wheel scrolls through a flick, and the flick is movement).
    uint32_t wheel_serial_ = 0;

    friend class ScrollBar;
};

// A clipping viewport over one oversized child, along one axis: DIL's own names
// on a Flickable. `offset` is contentY, or contentX when horizontal.
class ScrollView : public Flickable
{
public:
    Axis  axis    = Axis::Vertical;
    float padding = 0.0f;

    ScrollView();

    // In device px. An assigned offset takes effect on the next tick(), which
    // re-places the content and keeps it inside what the content allows.
    float offset() const { return axis == Axis::Vertical ? content_y() : content_x(); }
    void  set_offset(float v)
    {
        if (axis == Axis::Vertical)
        {
            set_content_y(v);
            written_y_ = true;
        }
        else
        {
            set_content_x(v);
            written_x_ = true;
        }
    }

    float max_offset() const { return axis == Axis::Vertical ? max_y() : max_x(); }

    // Its one axis, always -- or, written Flickable.AutoFlickIfNeeded, only
    // while the content runs past the viewport along it.
    bool can_flick_h() const override
    {
        return axis == Axis::Horizontal &&
               (flickable_direction != Direction::AutoIfNeeded || Flickable::can_flick_h());
    }
    bool can_flick_v() const override
    {
        return axis == Axis::Vertical &&
               (flickable_direction != Direction::AutoIfNeeded || Flickable::can_flick_v());
    }

    bool view_rect(Rect& out) const override
    {
        out = viewport_;
        return true;
    }

protected:
    Size measure_content(const Ctx& c, Constraints con) override;
    Rect inner_rect(Rect r) const override { return r.deflate(padding); }
    void place_content(const Ctx& c) override;
};

//-----------------------------------------------------------------------------
// ScrollBar and ScrollIndicator
//-----------------------------------------------------------------------------

// ScrollBar, attached to a Flickable or a ScrollView as
// `ScrollBar.vertical: ScrollBar { }`. It sits along the viewport's right or
// bottom edge, over the content, shows where the viewport is, and can be
// dragged. With the AsNeeded policy it shows while the content moves or the bar
// is held, then fades.
class ScrollBar : public Item
{
public:
    bool shifts_by_frame() const override { return false; }

    enum class Policy : uint8_t { AsNeeded, AlwaysOff, AlwaysOn };

    ScrollBar();
    // Each lets go of the other as it goes: a bar attached to a Flickable in a
    // Loader outlived it, kept pointing at it (and called it its parent), and
    // read it on its next paint (review 2026-11-02g).
    ~ScrollBar() override;
    uint64_t paint_sig() const override;

    Policy policy      = Policy::AsNeeded;
    bool   interactive = true;

    Color color         = Color::rgba(255, 255, 255, 110);   // the handle
    Color pressed_color = Color::rgba(255, 255, 255, 200);   // the handle while held
    Color track_color{};                                     // behind it; none by default

    float minimum_size = 0.1f;    // the handle's least length, as a share of the track
    float padding      = -1.0f;   // px between the bar and the viewport's edges; < 0: 2 dp

    // With AsNeeded: how long the bar stays once the content stops, then how
    // long it takes to fade, in ms. The style's (Theme.scrollBarLinger and
    // scrollBarFade, written by dilc), else the plain style's.
    float linger_ms = 450.0f;
    float fade_ms   = 200.0f;

    // px between the bar's edges and a contentItem drawn as its handle:
    // `padding` on a ScrollBar (the Material style's 1). The background
    // still covers the whole bar.
    float part_padding = 0.0f;

    bool  vertical() const { return vertical_; }
    bool  pressed() const { return grab_.pressed(); }
    bool  hovered() const { return hovered_; }   // a mouse over it, with hoverEnabled
    bool  active() const;         // held, or the content is moving
    float size() const;           // how much of the content shows, 0..1
    float position() const;       // where the viewport is over it, 0..1
    float shown() const { return alpha_; }   // how visible it is now (its fade), 0..1

    // Puts the bar on `f`'s right edge, or its bottom one.
    void attach_to(Flickable& f, bool vertical);

    // Scrolls `f` from wherever its own container puts it: ScrollBar
    // written as an element, `ScrollBar.vertical: bar` on the Flickable.
    void attach_standalone(Flickable& f, bool vertical);
    bool standalone() const { return standalone_; }

    // Leaves the flickable it was attached to and goes on `f`'s edge instead,
    // along the same axis: a TextArea written as the one child of a bare
    // ScrollView hands that view the bar it made for its own text, since the
    // view is what scrolls then.
    void move_to(Flickable& f);

    // background and contentItem: drawn over the track and the handle,
    // at the bar's fade, instead of its own colours.
    Item* background_item = nullptr;
    Item* content_item    = nullptr;

    // writable `active` (`active: hovered || pressed`), or'ed with
    // what the bar knows; `hoverEnabled`, and Dil.Vertical (2) or
    // Dil.Horizontal (1), which a standalone bar takes its axis from.
    bool active_override = false;
    bool hover_enabled   = false;
    int  orientation     = 2;

    // Its track along the edge of the flickable whose frame this is.
    void arrange(const Ctx& c, Rect flick_frame) override;
    void paint(const Ctx& c) override;
    void tick(const Ctx& c) override;
    void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

    float default_thickness = 6.0f;   // dp, when no width (or height) was given

private:
    class Grab : public PointerHandler
    {
    public:
        explicit Grab(ScrollBar& b);

        bool pressed() const { return point_ >= 0; }

        void handle_press(const Ctx& c, EventPoint& p) override;
        void handle_move(const Ctx& c, EventPoint& p) override;
        void handle_release(const Ctx& c, EventPoint& p) override;
        void handle_cancel(const Ctx& c, EventPoint& p) override;
        bool approves_takeover(const PointerHandler& by) const override;
        void handle_hover(const Ctx& c, Vec2 p, bool inside) override;

    private:
        ScrollBar& b_;
        int32_t    point_ = -1;
        float      grip_  = 0.0f;   // where on the handle it was taken, px
    };

    Rect  track() const;
    Rect  handle_rect() const;
    void  arrange_parts(const Ctx& c);
    float along(Vec2 p) const { return vertical_ ? p.y : p.x; }
    void  scroll_to_handle(float start);

    Flickable* flick_    = nullptr;
    bool       vertical_ = true;
    float      alpha_    = 0.0f;   // how visible it is now, 0..1
    float      idle_     = 0.0f;   // seconds since it was last active
    double     active_at_ = -1.0;  // the frame time it was last active; < 0: not ticked yet
    float      pad_      = 0.0f;   // padding in px, resolved in arrange()
    uint32_t   wheel_seen_ = 0;    // the flickable's wheel_serial_ when last looked at
    bool       standalone_ = false;
    bool       hovered_    = false;
    Grab       grab_{ *this };

    friend class Flickable;
};

// A ScrollBar that only shows: thinner, and nothing can take hold of it.
class ScrollIndicator : public ScrollBar
{
public:
    ScrollIndicator()
    {
        interactive       = false;
        default_thickness = 4.0f;
    }
};

} // namespace dil
