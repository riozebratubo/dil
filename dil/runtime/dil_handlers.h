// DIL - the pointer handlers a screen writes: TapHandler, DragHandler,
// PinchHandler, WheelHandler and HoverHandler, and MouseArea.
//
// A handler is written inside the element it watches and is not part of the
// picture: it takes no room, paints nothing, and is attached to its parent's
// item rather than added to its children. MouseArea is the exception, because
// It is an Item: it has geometry, holds children, and carries a handler of
// its own.
//
// What each of them reports -- `pressed`, `active`, `scale`, `centroid.x` and
// the rest -- is written by the routing in dil_input.cpp as events arrive, so a
// binding that reads one is recomputed from a polled slot, exactly as one that
// reads a ScrollView's offset is.
//
// One translation unit per handler, so a screen that writes none of them links
// none of this.
#pragma once

#include "dil/runtime/dil_input.h"

namespace dil {

//-----------------------------------------------------------------------------
// DragHandler
//-----------------------------------------------------------------------------

// One finger moving. It watches the press passively, and takes the point for
// itself once it has travelled past the drag threshold on an axis it follows --
// which is what lets a Flickable or a ScrollView underneath take a drag that
// starts on a draggable thing, and what makes this one win once it is moving.
//
// There is no `target`: moving an item from the runtime would write an `x` that
// dilc's layout model never hears about. Bind the geometry to the translation
// instead, which is the same thing said in DIL's own terms:
//
//     Rectangle { x: 20 + chipDrag.activeTranslation.x; DragHandler { id: chipDrag } }
//
// Defined in dil_drag.cpp.
class DragHandler : public PointerHandler
{
public:
    DragHandler() : PointerHandler(Kind::Drag) {}

    bool  x_axis = true;             // xAxis.enabled
    bool  y_axis = true;             // yAxis.enabled
    float threshold = -1.0f;         // dragThreshold; < 0 means the usual 8 dp

    // `target`: the item a drag moves, from where it was
    // when the drag started by the drag's translation, within xAxis/yAxis's
    // minimum and maximum (px in its parent). After each move it says so
    // through on_target_moved, which dilc wires to what replaces the item's
    // x and y bindings, as a handler's write does.
    Item* target = nullptr;
    float x_min = -1.0e30f, x_max = 1.0e30f;
    float y_min = -1.0e30f, y_max = 1.0e30f;
    void (*on_target_moved)(void*) = nullptr;
    void*  target_moved_ctx        = nullptr;

    // `translation` carries across drags, `activeTranslation` is this
    // one, and both are px.
    bool  active() const            { return point_ >= 0 && active_; }
    float translation_x() const     { return kept_x_ + active_x_; }
    float translation_y() const     { return kept_y_ + active_y_; }
    float active_translation_x() const { return active_x_; }
    float active_translation_y() const { return active_y_; }
    // centroid.position: in the parent item's own coordinates (px), as
    // a MouseArea's x and y are -- it was the window's until 2026-11-16 (Files
    // read a row under a press as the window's point); the window's is
    // centroid.scenePosition.
    float centroid_x() const        { return local_centroid().x; }
    float centroid_y() const        { return local_centroid().y; }
    float scene_centroid_x() const  { return cx_; }
    float scene_centroid_y() const  { return cy_; }
    // centroid.pressPosition: where the point went down, in the parent
    // item's own coordinates (px) -- what a drag's onActiveChanged asks to know
    // what was pressed. Not `centroid - translation`: the centroid is by then
    // the threshold away from the press, and `translation` carries across
    // drags (Files took the wrong row by it, 2026-11-17).
    float press_x() const           { return local_of(px_, py_).x; }
    float press_y() const           { return local_of(px_, py_).y; }

    // centroid.velocity: how the point was moving, px a second, held
    // through the release so the handler that hears `active` go false can
    // still ask how fast the finger was going as it lifted. A cancelled drag
    // reads 0, so nothing settles as though it had been flicked.
    float velocity_x() const        { return vx_; }
    float velocity_y() const        { return vy_; }

    void (*on_active_changed)(void*)      = nullptr;
    void*  active_changed_ctx             = nullptr;
    void (*on_translation_changed)(void*) = nullptr;
    void*  translation_changed_ctx        = nullptr;

    void handle_press(const Ctx& c, EventPoint& p) override;
    void handle_move(const Ctx& c, EventPoint& p) override;
    void handle_release(const Ctx& c, EventPoint& p) override;
    void handle_cancel(const Ctx& c, EventPoint& p) override;

private:
    void finish(bool keep);

    // The point in the parent item's own px, from its corner.
    Vec2 local_centroid() const { return local_of(cx_, cy_); }
    Vec2 local_of(float x, float y) const
    {
        if (!parent)
            return Vec2(x, y);
        const Vec2 l = parent->to_local(Vec2(x, y));
        return Vec2(l.x - parent->frame.x, l.y - parent->frame.y);
    }

    int32_t point_    = -1;
    float   px_       = 0.0f, py_       = 0.0f;   // where the point went down (the window's px)
    bool    active_   = false;
    float   kept_x_   = 0.0f, kept_y_   = 0.0f;   // what earlier drags left
    float   active_x_ = 0.0f, active_y_ = 0.0f;   // this drag
    float   ox_       = 0.0f, oy_       = 0.0f;   // where this drag started counting
    float   cx_       = 0.0f, cy_       = 0.0f;
    float   vx_       = 0.0f, vy_       = 0.0f;   // how the point was moving
    float   tx0_      = 0.0f, ty0_      = 0.0f;   // the target's x and y as this drag started
};

//-----------------------------------------------------------------------------
// PinchHandler
//-----------------------------------------------------------------------------

// Fingers inside it, between minimumPointCount and maximumPointCount of them
// (two and two unless it says otherwise), so that: the scale is how
// far they are from their centroid on average against where they started, the
// rotation how far they have turned about it on average, and the translation
// how far the centroid has gone. A finger landing or lifting mid-gesture keeps
// what the gesture has come to and goes on from the new set.
//
// `target` (the item it is in unless it says otherwise, here) is
// scaled and rotated with it about its transformOrigin, and moved so the point
// under the fingers stays under them.
//
// Defined in dil_pinch.cpp.
class PinchHandler : public PointerHandler
{
public:
    static constexpr int kMaxPoints = 10;

    PinchHandler() : PointerHandler(Kind::Pinch)
    {
        for (int32_t& id : points_)
            id = -1;
    }

    float minimum_scale    = 0.0001f;
    float maximum_scale    = 1.0e6f;
    float minimum_rotation = -1.0e6f;   // degrees
    float maximum_rotation = 1.0e6f;

    int   minimum_point_count = 2;
    int   maximum_point_count = 2;

    Item* target = nullptr;
    bool  x_axis = true, y_axis = true;   // which ways the target is moved
    float x_min = -1.0e30f, x_max = 1.0e30f;
    float y_min = -1.0e30f, y_max = 1.0e30f;
    void (*on_target_moved)(void*) = nullptr;
    void*  target_moved_ctx        = nullptr;

    bool  active() const          { return active_; }
    float scale() const           { return kept_scale_ * active_scale_; }
    float active_scale() const    { return active_scale_; }
    float rotation() const        { return kept_rotation_ + active_rotation_; }
    float active_rotation() const { return active_rotation_; }
    float translation_x() const   { return tx_; }
    float translation_y() const   { return ty_; }
    float centroid_x() const      { return cx_; }
    float centroid_y() const      { return cy_; }
    int   point_count() const     { return count_; }

    void (*on_active_changed)(void*) = nullptr;
    void*  active_changed_ctx        = nullptr;
    void (*on_updated)(void*)        = nullptr;
    void*  updated_ctx               = nullptr;

    void handle_press(const Ctx& c, EventPoint& p) override;
    void handle_move(const Ctx& c, EventPoint& p) override;
    void handle_release(const Ctx& c, EventPoint& p) override;
    void handle_cancel(const Ctx& c, EventPoint& p) override;

private:
    bool wants_active() const { return count_ >= minimum_point_count && count_ <= maximum_point_count; }
    void begin(const Ctx& c);
    void restart();
    void update(const Ctx& c);
    void end();
    void move_target();
    // The points' centroid, their mean distance from it, and each one's angle
    // about it (degrees). False once one of them has gone.
    bool measure(float& span, float* angles, float& cx, float& cy) const;

    int32_t points_[kMaxPoints];
    int     count_         = 0;
    bool    active_        = false;
    // Where the current set of points started: a finger landing or lifting
    // starts these again, with what the gesture had come to kept in base_.
    float   start_span_    = 0.0f;
    float   start_angles_[kMaxPoints] = {};   // as of the last update: the next turn is from here
    float   turn_          = 0.0f;            // the turn since the points last changed, summed
    float   start_cx_      = 0.0f, start_cy_ = 0.0f;
    float   base_scale_    = 1.0f, base_rotation_ = 0.0f, base_tx_ = 0.0f, base_ty_ = 0.0f;
    float   kept_scale_    = 1.0f;
    float   kept_rotation_ = 0.0f;
    float   active_scale_    = 1.0f;
    float   active_rotation_ = 0.0f;
    float   tx_ = 0.0f, ty_ = 0.0f;
    float   cx_ = 0.0f, cy_ = 0.0f;
    // The target as the gesture began: where, how big and turned how far, and
    // the point it turns about.
    float   t_x0_ = 0.0f, t_y0_ = 0.0f, t_s0_ = 1.0f, t_r0_ = 0.0f;
    Vec2    t_pivot0_;
};

//-----------------------------------------------------------------------------
// WheelHandler
//-----------------------------------------------------------------------------

// Wheel notches over its element, : `rotation` accumulates
// degrees, fifteen to a notch, and `onWheel` carries the notches themselves.
// Nothing on a touch screen produces one; the preview's mouse does, and so does
// a mouse or a trackpad plugged into the phone.
//
// Defined in dil_wheel.cpp.
class WheelHandler : public PointerHandler
{
public:
    WheelHandler() : PointerHandler(Kind::Wheel) { devices = (uint8_t)PointerDevice::Mouse; }

    bool  vertical   = true;    // orientation: Dil.Vertical
    bool  invertible = true;
    bool  accepts    = true;    // false lets what is underneath scroll as well
    // acceptedModifiers: the keys that must be held, exactly, for a turn to be
    // this handler's; anything else passes to what is underneath.
    // keys::KeyboardModifierMask, the default, takes a turn whatever is held.
    int   accepted_modifiers = (int)0xfe000000;

    float rotation() const { return rotation_; }

    // deltaX, deltaY (notches), x, y (dp, from the corner of the item it is on)
    void (*on_wheel)(void*, float, float, float, float) = nullptr;
    void*  wheel_ctx                                    = nullptr;

    bool handle_wheel(const Ctx& c, const InputEvent& e) override;

private:
    float rotation_ = 0.0f;
};

//-----------------------------------------------------------------------------
// HoverHandler
//-----------------------------------------------------------------------------

// A pointer over its element with nothing pressed. Only something that hovers
// produces this -- a mouse or a stylus -- so on a phone with neither `hovered`
// is simply always false, and a screen that highlights on hover is correct on
// both.
//
// Defined in dil_hover.cpp.
class HoverHandler : public PointerHandler
{
public:
    HoverHandler();

    bool  hovered() const { return hovered_; }
    // Where the pointer is, from the corner of the item it is on (px).
    float point_x() const { return px_; }
    float point_y() const { return py_; }

    void (*on_hovered_changed)(void*) = nullptr;
    void*  hovered_changed_ctx        = nullptr;

    // Called by the routing for every hover-watching handler, whether or not
    // the pointer is over it.
    void handle_hover(const Ctx& c, Vec2 p, bool inside) override;

private:
    bool  hovered_ = false;
    float px_ = 0.0f, py_ = 0.0f;
    float raw_x_ = 0.0f, raw_y_ = 0.0f;   // the pointer px_, py_ were worked out from, as it came in
};

//-----------------------------------------------------------------------------
// MouseArea
//-----------------------------------------------------------------------------

// MouseArea, which is an Item: it has geometry, it holds children the way
// an Item does, and a pointer inside it is its own. Everything reported is
// here -- what is pressed, where, with which buttons, whether the pointer is
// inside -- along with its signals, and it is the one pointer element that reads
// as a rectangle rather than as a handler.
//
// `mouse.accepted` has no event object to live on, so it is a property:
// `accepted` is true again before each press, and setting it false inside
// `onPressed` lets the press through to whatever is underneath.
//
// Defined in dil_mousearea.cpp.
class MouseArea : public ItemContainer
{
public:
    MouseArea();

    bool    hover_enabled   = false;
    uint8_t accepted_buttons = kLeftButton;
    bool    prevent_stealing = false;   // no Flickable may take a press from it
    // DIL's `keepAxis` (Drag.XAxis 1, YAxis 2, XAndYAxis 3; 0 none): a press
    // that goes past the drag threshold along it stays this area's, even on
    // the move that crosses it -- what a Slider, a Dial or a Switch's knob
    // needs on a page that scrolls the same way (keepTouchGrab /
    // keepMouseGrab), as drag.axis does for an area with a drag.target.
    int     keep_axis = 0;
    bool    propagate_composed_events = false;   // clicks fall through to the next one
    bool    scroll_gesture_enabled = true;
    float   press_and_hold_interval = 400.0f;   // ms; half the common 800, which felt slow on a phone
    float   double_click_interval   = 400.0f;   // ms

    // drag group: the item a press moves, along which axes (1 x, 2 y,
    // 3 both), within which bounds (px in the target's parent) and after how
    // far (px; below 0 the platform's). Active once past the threshold.
    Item* drag_target    = nullptr;
    int   drag_axis      = 3;
    float drag_min_x     = -1.0e30f, drag_max_x = 1.0e30f;
    float drag_min_y     = -1.0e30f, drag_max_y = 1.0e30f;
    float drag_threshold_px = -1.0f;
    bool  drag_active() const { return drag_active_; }
    // drag.smoothed (default): the target moves from where it is once the
    // drag starts, rather than jumping by the threshold the finger went first.
    bool  drag_smoothed = true;
    // drag.filterChildren: a press a MouseArea inside this one took is watched
    // too, and becomes this area's drag once it passes the threshold.
    bool& drag_filter_children();
    // Read where nothing may be changed: an alias's getter (`property alias
    // f: area.drag.filterChildren` did not compile, C2662).
    bool  drag_filter_children() const;
    // After each move of the target, as a DragHandler's.
    void (*on_target_moved)(void*) = nullptr;
    void*  target_moved_ctx        = nullptr;

    // DIL's spelling of `mouse.accepted`, read once onPressed returns.
    bool    accepted = true;

    // cursorShape: Dil.CursorShape's number, -1 for none (the arrow, or what is
    // beneath). Shown over the area whether or not hoverEnabled.
    int     cursor_shape = -1;

    bool  pressed() const         { return point_ >= 0; }
    bool  contains_mouse() const  { return contains_mouse_; }
    // DIL's own: containsMouse when a mouse (or a hovering stylus) put it
    // there, never for a finger's press. containsMouse is true for any press,
    // as it is and as `pressed` needs; a control's `hovered` read it, and a
    // finger's tap flashed the whole hover veil (review 2026-11-24c).
    bool  hovered() const         { return contains_mouse_ && by_mouse_; }
    bool  contains_press() const  { return point_ >= 0 && inside_; }
    // DIL's own: the press that is down (or the last one there was) came
    // from a mouse, not a finger or a pen. What a Slider reads to move on
    // the press itself, as a desktop's does, where a finger's press waits to
    // see whether it is the page's scroll (controls review 2026-12-25c).
    bool  pressed_by_mouse() const { return press_mouse_; }
    int   pressed_buttons() const { return point_ >= 0 ? (int)button_ : 0; }

    // Where the pointer is, in the area's own pixels, and 0,0 until one has been
    // over it -- they start there rather than somewhere off the screen.
    float mouse_x() const         { return seen_ ? mx_ - frame.x : 0.0f; }
    float mouse_y() const         { return seen_ ? my_ - frame.y : 0.0f; }

    // How fast it was moving, in pixels a second, as the point last
    // reported -- what a drag is thrown with when it lets go. Zero once it has
    // rested. There is no such thing on a MouseArea; a drawer that flings open
    // needs it, and so does anything else settling by how a finger left.
    float velocity_x() const      { return vx_; }
    float velocity_y() const      { return vy_; }

    // x, y (px inside the item), button
    using MouseFn = void (*)(void*, float, float, int);
    using PlainFn = void (*)(void*);
    using WheelFn = void (*)(void*, float, float, float, float);

    MouseFn on_pressed  = nullptr;  void* pressed_ctx  = nullptr;
    MouseFn on_released = nullptr;  void* released_ctx = nullptr;
    MouseFn on_clicked  = nullptr;  void* clicked_ctx  = nullptr;
    MouseFn on_double_clicked = nullptr;  void* double_clicked_ctx = nullptr;
    MouseFn on_press_and_hold = nullptr;  void* press_and_hold_ctx = nullptr;
    MouseFn on_position_changed = nullptr;  void* position_changed_ctx = nullptr;
    PlainFn on_entered  = nullptr;  void* entered_ctx  = nullptr;
    PlainFn on_exited   = nullptr;  void* exited_ctx   = nullptr;
    PlainFn on_canceled = nullptr;  void* canceled_ctx = nullptr;
    WheelFn on_wheel    = nullptr;  void* wheel_ctx    = nullptr;

private:
    // The handler that hears the pointer for the area. A class of its own
    // because a MouseArea is an Item, and an Item is not a handler.
    class Area : public PointerHandler
    {
    public:
        explicit Area(MouseArea& a);

        void handle_press(const Ctx& c, EventPoint& p) override;
        void handle_move(const Ctx& c, EventPoint& p) override;
        void handle_release(const Ctx& c, EventPoint& p) override;
        void handle_cancel(const Ctx& c, EventPoint& p) override;
        void handle_hold(const Ctx& c, EventPoint& p) override;
        void handle_hover(const Ctx& c, Vec2 p, bool inside) override;
        bool handle_wheel(const Ctx& c, const InputEvent& e) override;
        bool approves_takeover(const PointerHandler& by) const override;
        bool yields_point(const PointerHandler& by, const Ctx& c, const EventPoint& p) const override;
        bool blocks_hover() const override;
        int  cursor() const override { return a_.cursor_shape; }

    private:
        // propagateComposedEvents: a click, double click or hold this area did
        // not keep, offered to the other areas under the point. True when one
        // of them kept it.
        bool propagate(const Ctx& c, const EventPoint& p, MouseFn MouseArea::*fn, void* MouseArea::*fn_ctx);

        MouseArea& a_;
    };

    void set_contains_mouse(bool in);
    void set_contains_mouse(bool in, PointerDevice by);

    Area    area_{ *this };
    bool    drag_active_ = false;
    bool    filtering_   = false;   // watching a press a child took (drag.filterChildren)
    float   drag_from_x_ = 0.0f, drag_from_y_ = 0.0f;   // the target's x and y at the press
    float   drag_press_x_ = 0.0f, drag_press_y_ = 0.0f;
    int32_t point_  = -1;
    uint8_t button_ = kLeftButton;
    bool    inside_ = false;          // the pressed point is inside the rect
    bool    contains_mouse_ = false;
    bool    by_mouse_ = false;        // ...and a mouse, not a finger, is what is in it
    bool    press_mouse_ = false;     // the press down now, or the last, was a mouse's
    bool    held_   = false;          // pressAndHold has already fired
    bool    hold_told_ = false;       // ...or was offered and let go on (propagateComposedEvents)
    bool    seen_   = false;          // a pointer has been over it at least once
    float   mx_ = 0.0f, my_ = 0.0f;   // where the pointer is, in the px its frame is in (to_local())
    float   vx_ = 0.0f, vy_ = 0.0f;   // how fast it was moving, px/s
    double  last_click_ = -1.0e9;     // when the last click was, for a double one
    float   last_click_x_ = 0.0f, last_click_y_ = 0.0f;
    uint8_t last_click_button_ = 0;   // ...and its button: a double click is two of the same 
};

//-----------------------------------------------------------------------------
// Drag and drop
//-----------------------------------------------------------------------------

// What `Drag.*` puts beside an element: whether it is being dragged, what it
// carries, and where on it the drag is held. The component holds one of these
// for each element that writes any of them, as it does for anchors.
struct DragAttached
{
    bool                     active = false;
    std::vector<std::string> keys;
    float                    hot_x = 0.0f, hot_y = 0.0f;

    // Drag.dragType, numbered: Drag.None (0) and
    // Drag.Internal (2) keep the drag in the app; Drag.Automatic (1) hands it
    // to the platform as it starts, carrying mime_data and urls out of it (see
    // DragOut in dil.h).
    int                                drag_type = 0;
    std::map<std::string, std::string> mime_data;
    std::vector<std::string>           urls;

    // What the drag may do where it lands (Drag.supportedActions and
    // Drag.proposedAction, numbered: Dil.CopyAction 1, Dil.MoveAction 2,
    // Dil.LinkAction 4). Over a DropArea the action is the proposed one, or
    // what the keys held say -- Ctrl copy, Shift move, Ctrl+Shift or Alt
    // link -- when the drag allows it; the area may accept another.
    int supported_actions = 1 | 2 | 4;
    int proposed_action   = 2;
    // Drag.onDragFinished(dropAction): once the drag has ended, with what was
    // done where it landed (Dil.IgnoreAction, 0, when nothing took it).
    // says it for an Automatic drag; DIL for an Internal one's Drag.drop() too.
    void (*on_drag_finished)(void*, int) = nullptr;
    void* drag_finished_ctx              = nullptr;

    // Where an Automatic drag is: 0 none, 1 waiting for the next frame to be
    // handed over, 2 the platform has it. While it is not 0, the drag is the
    // platform's to end: Drag.drop() and a write of `active` change nothing.
    uint8_t out = 0;
};

class DropArea;
struct WindowState;   // dil_window.h

// The drag in progress, if there is one. Defined in dil_drop.cpp, so a screen
// that drags nothing links none of it.
bool   drag_active();
Vec2 drag_position();          // the source's corner plus its hot spot, screen px
Item*  drag_source();
const std::vector<std::string>& drag_keys();

void drag_set_active(Item& it, DragAttached& d, bool on);
void drag_drop(Item& it, DragAttached& d);
void drag_cancel(Item& it, DragAttached& d);

// Lands a drop asked for earlier in the frame, once the layout has put the
// dragged thing where the screen shows it. The DropAreas call it as they tick.
void drag_land();

// A drag from another app, as the host's drop target hears it
// -- IDropTarget, NSDraggingDestination, XDND, the Wayland data device -- on
// the frame thread, `at` in screen px. Only a DropArea with no `keys` takes
// one. external_drag_over() is whether a DropArea would take it at `at`, for
// the host's cursor; the drop lands at the next tick, as Drag.drop() does,
// and external_drag_drop() says whether anything was there to take it.
//
// `window` is the one it is over: a Window element's window
// takes drops too, `at` then in its own px; null is the app's own. While an
// Automatic drag of this app's is out (DragOut), a pass over its own windows
// is that drag: it lands as the app's own, on a DropArea whose keys name one
// of the MIME types it carries -- the rule for a drag that is not internal.
void external_drag_enter(Vec2 at, const WindowState* window = nullptr);
void external_drag_move(Vec2 at, const WindowState* window = nullptr);
void external_drag_leave();
bool external_drag_over(Vec2 at, const WindowState* window = nullptr);
bool external_drag_drop(Vec2 at, const std::vector<std::string>& files, const std::string& text,
                        const WindowState* window = nullptr);
bool external_drag_active();

// Drop actions : what a drop does with what it carries.
enum DropAction : int { IgnoreAction = 0, CopyAction = 1, MoveAction = 2, LinkAction = 4 };

// The action a drag allowing `supported` proposes, with the keys `modifiers`
// (dil::keys) held: Ctrl copies, Shift moves, Ctrl+Shift or Alt links;
// none, `proposed`. One the drag does not allow falls back to the proposed
// one, then to copy, move, link. IgnoreAction when it allows none.
int drag_action_for(int supported, int proposed, int modifiers);

// Another app's drag (or ours out on the platform): what it allows and which
// keys are held, as the host's drop target hears them -- set before the
// external_drag_* call they go with. The action the area under it took is
// what external_drag_action() says after external_drag_over() or
// external_drag_drop(): IgnoreAction for none.
void external_drag_actions(int supported, int modifiers);
int  external_drag_action();

// The files another app's drag carries, for a host that can read them before
// the drop (Wayland): told once it is over a window, forgotten as it leaves or
// lands. What lets an app say, while the drag is still over it, what a drop
// would do -- a file manager moves within a volume and copies across -- so the
// pointer and the other app are told the truth (a DropArea's handler accepting
// that action). Empty where the host cannot tell, and for a drag of text. For
// an Automatic drag of the app's own out on the platform: its own files.
void                     external_drag_carries(const std::vector<std::string>& files);
std::vector<std::string> external_drag_files();

// The drop of ours that ended -- the action it was taken with. A host's
// DragOut::ended passes it on (Drag.onDragFinished).
void drag_finished(Item* it, DragAttached& d, int action);

// Somewhere a dragged thing can be let go of. An Item, : it is
// placed and sized like one and holds children like one.
class DropArea : public ItemContainer
{
public:
    DropArea();
    ~DropArea() override;

    // What it takes. Empty means anything. Not called `keys`: that is every
    // Item's Keys.* (a KeysAttached*), which this hid -- `Keys.onPressed` or
    // `Keys.enabled` on a DropArea was written to the list of strings and did
    // not compile (review 2026-11-14).
    std::vector<std::string> accept_keys;

    bool contains_drag() const { return contains_drag_; }

    // It refused the drag over it as it entered (onEntered's `drag.accepted =
    // false`): passed over until the drag leaves it, as for a refused
    // DragEnter to what is beneath.
    bool refused() const { return refused_; }

    // The drag over it, as DragEvent has it in a handler written
    // `(drag) => ...` or `(drop) => ...`: what it allows, what it proposes
    // (with the keys held), and the action it is taken with -- `action`,
    // proposed until a handler says otherwise, and `accepted`, true until a
    // handler says otherwise. Not accepted, the drag is not taken here (the
    // pointer says so) and a drop does nothing.
    int  drop_action   = CopyAction;
    bool drop_accepted = true;
    // `preferredAction`: what this area would do with a drag from outside the
    // app when no key is held -- a drag that proposes nothing of its own, so
    // that a copy is proposed. Set (a file manager's folder: MoveAction for
    // files of the same volume), it is what is proposed here, and Ctrl and
    // Shift still say otherwise. It may change while the drag is over the area
    // (the handlers hear the new proposal). 0: none, a copy.
    int  preferred_action = 0;
    int  supported_actions() const { return supported_; }
    int  proposed_action() const { return proposed_; }
    void accept_action(int action)
    {
        drop_action   = action;
        drop_accepted = true;
    }
    void accept_proposed() { accept_action(proposed_); }

    // Asked as the drag enters or moves, or lands: the area's verdict, the
    // handler having run. Called by the drag machinery (dil_drop.cpp).
    void offer(int supported, int proposed)
    {
        supported_     = supported;
        proposed_      = proposed;
        drop_action    = proposed;
        drop_accepted  = proposed != IgnoreAction;
    }
    int verdict() const { return drop_accepted && (drop_action & supported_) ? drop_action : IgnoreAction; }

    // x, y: where the drag is, in dp from the area's corner.
    using DragFn  = void (*)(void*, float, float);
    using PlainFn = void (*)(void*);
    using FilesFn = void (*)(void*, const std::vector<std::string>&);
    using TextFn  = void (*)(void*, const std::string&);

    DragFn  on_entered          = nullptr;  void* entered_ctx          = nullptr;
    PlainFn on_exited           = nullptr;  void* exited_ctx           = nullptr;
    DragFn  on_position_changed = nullptr;  void* position_changed_ctx = nullptr;
    DragFn  on_dropped          = nullptr;  void* dropped_ctx          = nullptr;
    // Another app's drop (external_drag_drop): files as local paths, or text.
    FilesFn on_dropped_files    = nullptr;  void* dropped_files_ctx    = nullptr;
    TextFn  on_dropped_text     = nullptr;  void* dropped_text_ctx     = nullptr;

    void tick(const Ctx& c) override;

    // Called by drag_drop() on the area the drag ended over, with what the
    // drag allows and proposes; the action it was taken with (IgnoreAction:
    // refused).
    int take_drop(Vec2 at, int supported, int proposed);
    int take_external_drop(Vec2 at, const std::vector<std::string>& files, const std::string& text,
                           int supported, int proposed);

private:
    bool  contains_drag_ = false;
    bool  refused_       = false;
    int   supported_     = CopyAction | MoveAction | LinkAction;
    int   proposed_      = CopyAction;
    int   last_proposed_ = -1;
    float last_x_ = 0.0f, last_y_ = 0.0f;
    float scale_  = 1.0f;   // px per dp, as its last tick had it: a drop lands outside one
};

} // namespace dil
