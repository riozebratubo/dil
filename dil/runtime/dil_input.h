// DIL - input: the events a host feeds DIL, and how they reach the handlers.
//
// A host pushes raw events as they arrive: touches from Android's AInputEvent,
// the mouse and the wheel from the desktop preview. The frame helpers in dil.h
// hand each frame's events to its Ctx, and a component's build() routes them
// through its element tree before it recomputes anything, so whatever a handler
// changes is on screen in that same frame.
//
// Routing: A press is offered to the pointer handlers under it, top
// down. Each may take a passive grab -- it hears the point's moves and its
// release alongside others -- or an exclusive one, which makes the point its
// own. A handler that accepts the press keeps it from the items beneath, except
// for handlers that filter what they hold, as a ScrollView does: those hear
// every press inside them, so they can take the gesture over once it turns into
// a drag.
//
// DIL reads the platform's input itself; nothing here goes through another
// toolkit. See the plan for how it got here.
#pragma once

#include <stdint.h>

#include <vector>

#include "dil/render/dil_draw.h"

namespace dil {

struct Ctx;
class Item;
class PointerHandler;

//-----------------------------------------------------------------------------
// Raw events
//-----------------------------------------------------------------------------

// What produced a pointer event. Bits, so a handler can hear several.
enum class PointerDevice : uint8_t { Touch = 1, Mouse = 2, Stylus = 4 };

enum class InputKind : uint8_t
{
    Press,     // a finger lands, or a mouse button goes down
    Move,      // a pressed point moves
    Release,   // it lifts
    Cancel,    // the platform took the gesture away: every point is gone
    Hover,     // a mouse or a stylus moves with nothing pressed
    Leave,     // ...and has left the surface
    Wheel,     // wheel notches, or a touchpad's scroll
    KeyPress,  // a key goes down, or repeats while held
    KeyRelease,
    Adjust,    // a screen reader's "adjust" on a slider: `key` +1, -1 or 0 (focus only), `target` the item
};

// Mouse buttons, numbered: Dil.LeftButton is 1.
constexpr uint8_t kLeftButton   = 1;
constexpr uint8_t kRightButton  = 2;
constexpr uint8_t kMiddleButton = 4;

struct InputEvent
{
    InputKind     kind     = InputKind::Move;
    PointerDevice device   = PointerDevice::Touch;
    uint8_t       button   = kLeftButton;   // Press and Release: the button that changed
    int32_t       id       = 0;             // the pointer, the same from press to release
    float         x        = 0.0f;          // surface px, the space every frame is in
    float         y        = 0.0f;
    float         pressure = 1.0f;
    float         wheel_x  = 0.0f;          // notches, positive to the right
    float         wheel_y  = 0.0f;          // notches, positive away from the user
    int           key      = 0;             // KeyPress and KeyRelease: the key code (dil_keycodes.h)
    int           modifiers = 0;            // ...and the modifier bits
    char          text[8]  = {};            // ...and what it types, UTF-8, if anything
    bool          auto_repeat = false;
    uint32_t      serial   = 0;             // ...and what input::key() returned for it
    double        time     = 0.0;           // seconds, on the host's clock
    const void*   target   = nullptr;       // Adjust: the item, compared, never followed blindly
};

// What a host calls. Events wait here until the next frame helper takes them.
namespace input {

// A host's queue and key bookkeeping: which events are waiting for the next
// frame helper to take them, and what the frame routed last answered about
// its keys. An ordinary screen never names one -- every function below
// defaults to the single implicit Session (default_session()), which is
// today's behaviour, at no extra cost.
//
// A host that keeps two component trees alive at once -- the desktop
// preview, its own panel beside whatever screen it is showing -- makes one
// Session per tree with new_session(), and threads it through: explicitly on
// the push side (it has no Ctx yet to carry one), and through Ctx::session on
// the routed side (dil.h), so a component's build() drains the right queue
// and answers wants_keys() for the tree it belongs to, not the other one.
// Pointer grabs, hovering and focus are not part of a Session: hit testing
// already scopes them to whichever root a call names.
class Session;

Session& default_session();
Session* new_session();          // owned by the caller
void     delete_session(Session*);

void push(const InputEvent& e, Session* session = nullptr);

void press(int id, float x, float y, double time,
           PointerDevice device = PointerDevice::Touch, uint8_t button = kLeftButton,
           float pressure = 1.0f, Session* session = nullptr);
void move(int id, float x, float y, double time,
          PointerDevice device = PointerDevice::Touch, float pressure = 1.0f,
          Session* session = nullptr);
void release(int id, float x, float y, double time,
             PointerDevice device = PointerDevice::Touch, uint8_t button = kLeftButton,
             Session* session = nullptr);
void cancel(double time, Session* session = nullptr);
void wheel(float x, float y, float dx, float dy, double time, Session* session = nullptr);

// A pointer that hovers -- a mouse, a stylus -- moving with nothing pressed,
// and leaving the surface. A touch screen produces neither.
void hover(float x, float y, double time, PointerDevice device = PointerDevice::Mouse,
           Session* session = nullptr);
void leave(double time, Session* session = nullptr);

// The pointer's shape (Dil.CursorShape's numbers; 0, the arrow, by default) as
// the last hover pass of the session's frames found it: the cursorShape of the
// topmost MouseArea or HoverHandler under the pointer that names one. Kept
// while a button is held, so a resize grip dragged past its edge keeps its
// shape. A desktop host shows it; a phone has no pointer to shape.
int cursor_shape(Session* session = nullptr);

// A key from a keyboard, hardware or soft, numbered (dil_keycodes.h):
// down or up, with the modifiers held, the text it types if any, and whether
// it is the keyboard repeating a held key. Returns the key's serial, which
// key_results() reports it by.
uint32_t key(bool down, int key, int modifiers, const char* text, bool auto_repeat, double time,
             Session* session = nullptr);

// A screen reader's "adjust" (TalkBack's swipe up or down, VoiceOver's
// increment) on the slider-like item `target` -- an accessibility node's item,
// which the frame checks is still in the tree before it acts: `dir` +1 to
// increase, -1 to decrease; 0 only gives it the keyboard focus (Narrator
// moving onto it). Routed only when an accessibility host has
// installed the handler (set_adjust_handler, dil::a11y::enable_adjust()), so
// an app built without accessibility carries none of it.
void adjust(const void* target, int dir, double time, Session* session = nullptr);
void set_adjust_handler(void (*handler)(const Ctx& c, Item& root, const InputEvent& e));

// The modifier keys held as of the last key a host handed over, as bits: what
// a click that Shift or Ctrl changes (a table's selection) asks, since a pointer
// event carries none.
int held_modifiers(Session* session = nullptr);

// What the window system says is held as a mouse button goes down (Windows'
// MK_SHIFT/MK_CONTROL, an NSEvent's modifierFlags, X11's state, Wayland's xkb
// state), as bits: a host calls it before that press. The keys alone go stale
// when one is let go while another window has the keyboard (Shift up in the
// screenshot tool Win+Shift+S opened, Ctrl up in the browser a Ctrl+click
// opened): the next plain click then extended a selection. Review 2026-11-14.
void set_held_modifiers(int modifiers, Session* session = nullptr);

// The modifier keys held, whichever window of the app heard of them last (each
// window has a session of its own, and held_modifiers() is one session's):
// what code that is no window's asks -- a file manager deciding whether a drop
// copies or moves. While another app's drag is over a window of the app, or
// has just been let go there, it is the drop target's word instead
// (set_drag_modifiers(), by dil::external_drag_actions()): the app has not the
// keyboard then, and no key reaches it.
int  held_modifiers_app();
void set_drag_modifiers(int modifiers);   // -1: no drag says

// The root of the tree the last pointer press went to, of any session: what
// tells which window is in use. Compared, never followed.
const Item* last_press_root();

// A debug build's live inspector picking an element: asked
// with every press, the tree's root and where (screen px); true takes the
// press, which then reaches nothing.
void set_press_filter(bool (*filter)(const Item& root, float x, float y));

// Drops whatever is queued and forgets every point still down, telling the
// handlers that held one. For a host that stops showing DIL mid-gesture.
//
// Null root (every existing caller): every point and hoverer, everywhere --
// correct when there is only ever the one live tree. A host with two (the
// preview, its panel beside whatever it is previewing) names the root going
// away, so the other tree's points and hover state are left alone.
void reset(Item* root = nullptr, Session* session = nullptr);

// The frame helpers' half: hand the queue to a frame, and let it go after.
// begin_frame reads Ctx::session to know which one; end_frame is given back
// the same session explicitly, since the Ctx it went with may be gone by then.
void begin_frame(Ctx& c);
void end_frame(Session* session = nullptr);

// What the last routed frame did with its keys, in the order it routed them:
// for a host that hands a key nobody accepted back to its system -- Android's
// Back and volume keys, the preview's Escape. And whether a key could reach
// anything at all: an item with active focus, or an enabled Shortcut.
struct KeyResult
{
    uint32_t serial;
    int      key;
    bool     press;
    bool     accepted;
};
const std::vector<KeyResult>& key_results(Session* session = nullptr);
bool                          wants_keys(Session* session = nullptr);

// Whether a pointer's press, move or release is being routed now: what an
// item taking the focus asks (Item::set_focus), to tell a focus the pointer
// gave -- a click on a ComboBox, a tap on a field -- from one a key or the
// app's own code gave.
bool in_pointer_dispatch();

// Routing's half: what happened to one key.
void note_key(const InputEvent& e, bool accepted, Session* session = nullptr);

// Where the mouse is in the window these frames are drawn in, in its pixels;
// false when there is none over it (a touch screen, the pointer elsewhere).
// What a menu popped up "at the cursor" asks.
bool mouse_at(const Ctx& c, Vec2& at);

} // namespace input

//-----------------------------------------------------------------------------
// Points
//-----------------------------------------------------------------------------

// One point from its press to its release, as the handlers that grab it see it.
struct EventPoint
{
    static constexpr int kMaxPassive = 8;

    int32_t       id     = -1;          // -1: this slot tracks nothing
    PointerDevice device = PointerDevice::Touch;
    uint8_t       button = kLeftButton;

    Vec2 pos{};          // where it is now
    Vec2 last_pos{};     // where it was before the latest event
    Vec2 press_pos{};    // where it went down
    float  pressure = 1.0f;

    double time        = 0.0;   // host clock, of the latest event
    double press_time  = 0.0;   // host clock, of the press
    double press_frame = 0.0;   // Ctx::time of the frame the press was routed in

    // Pixels per second, fitted through the last tenth of a second of
    // movement the way Android's VelocityTracker fits it: what a flick is
    // thrown with when the point lifts. Zero once it has rested.
    Vec2 velocity{};

    // Set by a handler that took the press, so items beneath it do not hear it.
    bool accepted = false;
    // Taken by a MouseArea that already holds another point: nobody's, and
    // kept from what lies beneath -- but for a pinch there, whose second
    // finger this may be (PinchHandler::handle_press gathers the first).
    bool covered = false;

    // The root it went down in: only that root's route_input() tells its
    // handlers it is being held (a host may route more than one root a frame).
    const Item* root = nullptr;

    PointerHandler* exclusive = nullptr;
    PointerHandler* passive[kMaxPassive] = {};
    int             passive_count = 0;

    bool  grabbed_by(const PointerHandler* h) const;
    float distance_from_press() const;   // px

    // A short history, for the velocity: Android keeps 20 and fits the ones
    // inside its horizon, which at 120 Hz is a dozen.
    static constexpr int kSamples = 16;

    struct Sample
    {
        float  x, y;
        double t;
    };
    Sample samples[kSamples] = {};
    int    sample_count = 0;
    int    sample_next  = 0;
};

// How far a point may travel before it is a drag rather than a tap: 8 dp,
// Android's touch slop.
float drag_threshold(const Ctx& c);

// A point that is down right now, or null. What a handler watching two of them
// -- a pinch -- reaches the other one through.
EventPoint* point_by_id(int32_t id);

// The points down right now, up to `max` of them into `out`; says how many.
// What a pinch reaches for when its second finger lands: a handler gets
// every point of the touch, so a finger an item above took is still its.
int points_down(EventPoint** out, int max);

// Routes the frame's events through the tree under `root`. Every generated
// build() calls it first, before anything recomputes.
void route_input(const Ctx& c, Item& root);

// Whether a pointer resting over the frame just built is over what its hover
// pass told (the pass looks at the frame before); asks for the next frame when
// it is not. end() calls it.
void hover_follows(const Ctx& c);

//-----------------------------------------------------------------------------
// Pointer handlers
//-----------------------------------------------------------------------------

// The base of everything that reacts to a pointer: the pointer handlers,
// the tap behind `onClicked`, and what a ScrollView drags with. A handler is
// attached to an item, and that item's rectangle, grown by `margin`, is where
// it hears presses.
class PointerHandler
{
public:
    // PointerHandler.grabPermissions, with its values.
    enum : uint16_t
    {
        TakeOverForbidden                         = 0x00,
        CanTakeOverFromHandlersOfSameType         = 0x01,
        CanTakeOverFromHandlersOfDifferentType    = 0x02,
        CanTakeOverFromItems                      = 0x04,
        CanTakeOverFromAnything                   = 0x0F,
        ApprovesTakeOverByHandlersOfSameType      = 0x10,
        ApprovesTakeOverByHandlersOfDifferentType = 0x20,
        ApprovesTakeOverByItems                   = 0x40,
        ApprovesCancellation                      = 0x80,
        ApprovesTakeOverByAnything                = 0xF0,
    };

    // Which family a handler belongs to, for permissions that ask about type.
    enum class Kind : uint8_t { Tap, Drag, Pinch, Wheel, Hover, MouseArea, Flick, Drop };

    explicit PointerHandler(Kind k) : kind(k) {}
    virtual ~PointerHandler();

    PointerHandler(const PointerHandler&)            = delete;
    PointerHandler& operator=(const PointerHandler&) = delete;

    Item*           parent  = nullptr;
    PointerHandler* next    = nullptr;   // the next handler on the same item
    Kind            kind;
    bool            enabled = true;

    // Hears every press inside its item, even one an item above it accepted,
    // so it can take the gesture over once it is a drag: what a ScrollView is.
    bool filters = false;

    // Grabs as items do (MouseArea, Flickable) rather than as a handler.
    bool item_like = false;

    // A MouseArea's own handler (MouseArea::Area), and nothing else's. The
    // kind does not say so: a text editor's press and a MultiPointTouchArea's
    // are of Kind::MouseArea too, for the permissions that ask about type.
    bool mouse_area = false;

    // Hears where a hovering pointer is, every frame it moves. Set before the
    // handler is attached: attach() is what puts it on the list.
    bool wants_hover = false;

    // cursorShape (Dil.CursorShape's numbers), -1 for none: the pointer
    // takes the shape of the topmost handler under it that names one.
    // MouseArea's own handler answers with the area's.
    int cursor_shape = -1;
    virtual int cursor() const { return cursor_shape; }
    // The same, asked with where the pointer is (the frame's pixels), for a
    // handler whose shape depends on it: a text's hand over a link, a table
    // header's resize arrows on a column's edge. What the hover pass asks.
    virtual int cursor_at(const Ctx&, Vec2) const { return cursor(); }
    // The hover pass's own: where this handler stood among those hovered the
    // last time (-1: it was not), and a scratch mark while a pass sorts them.
    int  hover_rank_ = -1;
    bool hover_mark_ = false;
    bool hover_told_ = false;   // what handle_hover() last said of it (hover_follows())

    float    margin           = 0.0f;   // px beyond the item's rect that still counts
    uint8_t  devices          = 0xFF;   // the PointerDevice bits it hears
    uint8_t  buttons          = kLeftButton;
    uint16_t grab_permissions = CanTakeOverFromItems | CanTakeOverFromHandlersOfDifferentType |
                                ApprovesTakeOverByAnything;

    // Puts the handler on `item`, after any it already has.
    void attach(Item& item);

    // `p` in screen coordinates, which is what an event carries: an item under
    // a transform is asked about the point brought back into its own space.
    bool contains(Vec2 p) const;

    // `p` already in the item's own coordinates, which is what hit testing
    // hands down -- hit_at() transformed it on the way in, and doing it twice
    // would put the point somewhere else entirely.
    bool contains_local(Vec2 p) const;

    // ---- what routing calls ------------------------------------------------

    virtual void handle_press(const Ctx&, EventPoint&) {}
    virtual void handle_move(const Ctx&, EventPoint&) {}
    virtual void handle_release(const Ctx&, EventPoint&) {}

    // The point is gone without a release, or someone else took it.
    virtual void handle_cancel(const Ctx&, EventPoint&) {}

    // A wheel over the item. True when it was used, which stops it there.
    virtual bool handle_wheel(const Ctx&, const InputEvent&) { return false; }

    // Once a frame, after the frame's events, for each point it holds: timers.
    virtual void handle_hold(const Ctx&, EventPoint&) {}

    // Where a hovering pointer is, and whether it is over this handler. Sent to
    // every handler that asked for it -- see `wants_hover` -- so one that was
    // hovered hears that it no longer is.
    virtual void handle_hover(const Ctx&, Vec2, bool) {}

    // Whether `by` may take this handler's exclusive grab away.
    virtual bool approves_takeover(const PointerHandler& by) const;
    // The same, asked with the point it is about: for a holder whose answer
    // depends on where the point has got to (a MouseArea that is dragging its
    // target with it). What grab_exclusive() asks.
    virtual bool yields_point(const PointerHandler& by, const Ctx&, const EventPoint&) const
    {
        return approves_takeover(by);
    }
    // Whether hovering it keeps the hover from what it covers: the handlers
    // further down that are not on its own item or one that holds it. A
    // MouseArea that follows hovering does; a HoverHandler does not.
    virtual bool blocks_hover() const { return false; }

    // ---- what a handler calls ----------------------------------------------

    // Makes the point this handler's alone, if whoever has it lets go. Every
    // other handler that was listening, filters apart, is canceled.
    bool grab_exclusive(const Ctx& c, EventPoint& p);

    // Hears the point from now on, alongside whoever else does.
    void grab_passive(EventPoint& p);

    // Stops hearing it.
    void ungrab(EventPoint& p);

private:
    bool may_take_from(const PointerHandler& current) const;
};

//-----------------------------------------------------------------------------
// TapHandler
//-----------------------------------------------------------------------------

// A press that lifts inside its item without having travelled past the drag
// threshold. Defined in dil_tap.cpp.
//
// `onClicked` on an element is one of these with accept_press set, which is
// what keeps a tap on the top item of a stack from reaching the ones beneath.
class TapHandler : public PointerHandler
{
public:
    TapHandler() : PointerHandler(Kind::Tap) {}

    // gesturePolicy: what ends the gesture without a tap.
    //
    //   DragThreshold       moving further than the threshold gives the point up,
    //                       so a list underneath can scroll (the default)
    //   WithinBounds        the point is this handler's until it leaves the item
    //   ReleaseWithinBounds the point is its own wherever it goes; a tap needs the
    //                       release to be inside
    //   DragWithinBounds    as WithinBounds, and dragging does not end it either
    enum class Policy : uint8_t { DragThreshold, WithinBounds, ReleaseWithinBounds,
                                  DragWithinBounds };

    Policy policy = Policy::DragThreshold;

    // ms; 0 turns long presses off. NOT, whose longPressThreshold is in
    // seconds: DIL writes it in ms, as a Timer's interval -- the user's
    // decision (review 2026-11-02g); a ported value is multiplied by 1000.
    // Unwritten (< 0): 800 ms for a TapHandler element, and 400 for the
    // TapHandler `onClicked` writes, as MouseArea's pressAndHold (DIL's).
    float long_press_threshold = -1.0f;
    float double_tap_interval  = 400.0f;   // ms between two taps to make a double

    void (*on_tapped)(void*)         = nullptr;
    void*  tap_ctx                   = nullptr;
    void (*on_double_tapped)(void*)  = nullptr;
    void*  double_tapped_ctx         = nullptr;
    void (*on_long_pressed)(void*)   = nullptr;
    void*  long_pressed_ctx          = nullptr;
    void (*on_pressed_changed)(void*) = nullptr;
    void*  pressed_changed_ctx        = nullptr;

    // Whether `onClicked` wrote this handler, which takes the press so that
    // nothing underneath is tapped by the same finger. A TapHandler written as
    // an element leaves the press alone.
    bool accept_press = false;

    bool  pressed() const   { return point_ >= 0; }
    int   tap_count() const { return taps_; }
    // Seconds, 0 when nothing is pressed. Reading it says it is shown: from then
    // on a held press wants every frame, so the reading grows smoothly.
    float time_held() const
    {
        held_read_ = true;
        return held_;
    }

    void handle_press(const Ctx& c, EventPoint& p) override;
    void handle_move(const Ctx& c, EventPoint& p) override;
    void handle_release(const Ctx& c, EventPoint& p) override;
    void handle_cancel(const Ctx& c, EventPoint& p) override;
    void handle_hold(const Ctx& c, EventPoint& p) override;

private:
    void give_up(EventPoint& p);
    void set_pressed(int32_t id);
    float threshold_ms() const;

    int32_t point_ = -1;
    int     taps_  = 0;
    float   held_  = 0.0f;
    bool    long_fired_ = false;
    mutable bool held_read_ = false;   // time_held() has been read: see handle_hold()
    double  last_tap_   = -1.0e9;
    float   last_tap_x_ = 0.0f, last_tap_y_ = 0.0f;
};

//-----------------------------------------------------------------------------
// Overlay
//-----------------------------------------------------------------------------

// What is drawn above the whole screen and hears a press before any item does:
// an editor's selection handles, and its Cut, Copy and Paste bar. A layer shows
// itself while it has something to show, and hides itself after.
class OverlayLayer
{
public:
    virtual ~OverlayLayer();

    virtual void paint(const Ctx& c) = 0;

    // Where what it shows goes, asked for between the passes of a component's
    // update -- a binding that reads where something in a layer ended up needs
    // that before paint, not after. Most layers have nothing in the tree.
    virtual void layout(const Ctx& c) { (void)c; }

    // Its handlers under `p`, topmost first.
    virtual void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) = 0;

    // A press that no layer took: a menu that is open closes. True when the
    // press is spent on the closing and must not reach the tree beneath --
    // a press on the very control the layer was opened from, which would
    // otherwise open it straight back up.
    virtual bool pressed_elsewhere(const Ctx& c, Vec2 p)
    {
        (void)c;
        (void)p;
        return false;
    }

    // Whether a press outside this layer reaches anything beneath it. A
    // modal popup says no: what is under it hears nothing while it is up, as
    // `modal` has it.
    virtual bool blocks(const Ctx& c, Vec2 p) const
    {
        (void)c;
        (void)p;
        return false;
    }

    // Whether `p` is on this layer, whether or not anything of its listens
    // there: a popup's own surface. A press there is not a press outside any
    // layer beneath this one.
    virtual bool covers(const Ctx& c, Vec2 p) const
    {
        (void)c;
        (void)p;
        return false;
    }

    // The tree a key goes to while something in this layer has focus -- a
    // dialog with a field being typed in -- or null: the screen's own. What a
    // layer holds is a tree of its own, so the screen's focus never reaches it.
    // `c` is the frame whose keys these are: a layer shown in another window
    // (see own_window()) answers only the frames of the window its keys go to.
    virtual Item* key_root(const Ctx& c)
    {
        (void)c;
        return nullptr;
    }

    // The tree this layer holds, once it knows which frames it belongs to:
    // the input session of the frames it is drawn and pointed at in
    // (`surface`) and the one its keys arrive in (`keys`). Both are the frame
    // that opened it for a layer drawn over that frame. A desktop host may show
    // a layer in a window of its own (dil_window.h), and then `own` is set:
    // a Window has that window's session for both, since it takes the
    // keyboard when it is active; a popup has its window's for `surface` and
    // the opener's for `keys`, since it never does. Null for a layer that
    // holds no tree, or has not been drawn since it opened.
    // What a screen reader is shown of this layer (dil_a11y.cpp):
    // the tree it holds, or null (nothing open, or a Window, which is a window
    // of its own and walked as one). `modal`: nothing under it can be reached
    // while it is up. `shift`: what to add to its items' frames to put them in
    // the opener's window (a popup in a window of its own lays them out in
    // that window). `opener`: the control it came from -- which tree it is read
    // in, and where accessibility focus goes back to when it closes.
    // Only with ACCESSIBILITY (dil/cmake/dil_a11y.cmake): a virtual stays in
    // every vtable whether called or not. dil_support inherits the app's
    // definitions, so every translation unit sees the same shape.
#if DIL_ACCESSIBILITY
    virtual const Item* a11y_tree(bool& modal, Vec2& shift, const Item*& opener) const
    {
        (void)modal;
        (void)shift;
        (void)opener;
        return nullptr;
    }
#endif

    virtual const Item* tree(const void*& surface, const void*& keys, bool& own) const
    {
        (void)surface;
        (void)keys;
        (void)own;
        return nullptr;
    }
};

namespace overlay {

// What Back and Escape close before anything else sees them -- a combo
// box's list, a menu, a row swiped aside, a StackView's page. Set by whatever
// can be open, so a screen with none of those links none of it; it takes the
// frame context, since popping a StackView is a transition and not just a
// change to a list, and it returns whether it closed something, with the key
// then finished as accepted.
//
// Asked in order of `rank`, highest first, rather than in the
// order each registered -- which depends on what a screen happened to use
// first, and on the device let a StackView pop under an open popup. The
// ranks below are the chain: what is drawn over the
// screen, then a row swiped aside in it, then the page stack, and after all
// of them the screen's own onBackPressed (set_screen_back()).
enum BackRank : int
{
    kBackRankStack = 10,   // a StackView's pushed page
    kBackRankNav   = 15,   // a Navigator's newest routed page (dil_navigator.h), before
                           // the stacks: its page is asked first, then its stack pops
    kBackRankSwipe = 20,   // a SwipeDelegate row swiped open
    kBackRankPopup = 30,   // a popup, menu, drawer or combo box's list
};
void set_back_key(bool (*fn)(const Ctx&), int rank);
// What is drawn over the screen and a row swiped aside (kBackRankSwipe and
// up): asked before anything in the tree hears the key.
bool take_back_key(const Ctx& c);
// The page stacks (below kBackRankSwipe): asked once the tree and the
// Shortcuts have left the key alone, so Escape on a pushed page is first the
// focused control's -- a table's cell editor, a calendar's page of years, a
// Shortcut that discards an edit -- and pops the page only when none wants it
// (controls review 2026-12-25d: a pushed page's controls never heard Escape).
bool take_back_key_late(const Ctx& c);

// The screen's own last word on Back, after every layer above has
// declined it and nothing in the tree took it -- a component's
// `onBackPressed`, which returns whether it took the key. What is left when
// this declines too is handed back to the system, which on Android leaves the
// app: the end of the chain (popups, then StackView, then the screen, then
// the app).
//
// Registered per root rather than once, because the desktop preview runs two
// live component trees in one process -- its own panel and the screen being
// previewed -- and Back in one must not reach the other. A component
// registers itself every frame; registering the same (fn, self, root) again
// does nothing.
void set_screen_back(bool (*fn)(void* self), void* self, Item* root);
void forget_screen_back(void* self);
bool take_screen_back(const Ctx& c, Item& root);

// The onBackPressed of the component whose root is `root`, asked on its own --
// what a Navigator does for its top page before popping it.
// False when it has none, or it declined.
bool ask_screen_back_of(const Item* root);

void show(OverlayLayer* layer);   // once, however often it is asked
void hide(OverlayLayer* layer);

// Where a shown layer is in the stack, 0 at the bottom -- the order they were
// shown in -- or -1 when it is not shown.
int stack_index(const OverlayLayer* layer);

// After the component has painted: dil::end() calls it.
void paint(const Ctx& c);

// The shown layers' trees for a screen reader reading `root`, bottom up
// (OverlayLayer::a11y_tree): each whose opener is inside `root`, or inside a
// layer already taken -- a submenu's menu. What dil::a11y::tree() appends
// after the page.
struct A11yLayer
{
    const OverlayLayer* layer  = nullptr;
    const Item*         tree   = nullptr;
    bool                modal  = false;
    Vec2                shift{ 0.0f, 0.0f };
    const Item*         opener = nullptr;
};
void a11y_layers(const Item& root, std::vector<A11yLayer>& out);

// A component's own layout, done: every layer places what it shows. Its
// bindings on where a layer's items are read the result.
void layout(const Ctx& c);

// Routing's half, before the tree is asked: the handlers under `p`, how many.
size_t hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out);

// The same, saying which layer took it: the index, bottom up, of the topmost
// layer that gave a handler, or -1 for none.
size_t hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out, int& top_layer);

// Tells every layer about a press none of them took, and says whether one of
// them spent it -- in which case nothing under them hears it.
bool   pressed_elsewhere(const Ctx& c, Vec2 p);

// ...told only to the layers above `layer`: a press a lower layer took is
// elsewhere to everything drawn over it (a combo box's list over the dialog
// it was opened from), and nothing to that layer or those beneath it.
bool   pressed_elsewhere_above(const Ctx& c, Vec2 p, int layer);

// Whether any layer keeps the press from the tree beneath it.
bool   blocks(const Ctx& c, Vec2 p);

// The tree of the topmost layer with something in focus, or null when keys
// belong to the screen: see OverlayLayer::key_root(). With a frame, only the
// layers whose keys arrive in that frame's session are asked; without one,
// every layer is, whichever window it is in.
Item*  key_root();
Item*  key_root(const Ctx& c);

// The layer holding the tree `it` is in (OverlayLayer::tree()), and its two
// sessions and whether it has a window of its own. False for an item in no
// layer's tree -- the screen's own -- or in one not yet drawn.
bool   layer_of(const Item* it, const void*& surface, const void*& keys, bool& own);

// In a frame of a window a layer is shown in, the tree that window shows --
// a Window's content, which a key goes to when nothing inside it has focus,
// and whose Shortcuts are the ones that hear it -- or null for any other
// frame: the screen's, or a popup's window, which takes no keys.
Item*  window_root(const Ctx& c);

// Whether `it` hears the input of the frame `c`, which routes the tree
// `root`: it is in a layer's tree and that layer answers `c`'s session, or it
// is in no layer's tree and in `root`'s. `keys` asks by where keys arrive
// rather than by where the item is drawn.
bool   in_frame(const Ctx& c, const Item& root, const Item* it, bool keys);

} // namespace overlay

// A wheel's notches gathered into whole steps, for a control the wheel steps
// (a SpinBox, a TabBar, a Tumbler, a slider with a stepSize): a touchpad's
// come as small parts of a notch, many a second, and are kept in `acc` until
// they make a whole one; a turn the other way starts over. Answers the whole
// steps there are now, and leaves the rest in `acc`. One place for what seven
// controls each wrote out (controls review 2026-12-25c).
inline int wheel_steps(double& acc, double notches)
{
    if ((acc > 0.0) != (notches > 0.0))
        acc = 0.0;
    acc += notches;
    // (truncation is floor above 0 and ceil below it)
    const int n = (int)(acc > 0.0 ? acc + 0.0001 : acc - 0.0001);
    acc -= (double)n;
    return n;
}

} // namespace dil
