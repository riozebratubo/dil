// DIL - what is drawn above the screen: a combo box's list, a menu, a dialog
// or a drawer.
//
// A popup is an ordinary piece of a component -- an element written inside the
// control, with `overlay: true` so its parent neither places nor paints it --
// handed to one of these. The Popup gives it a rectangle in the frame's own
// coordinates, worked out from the control it belongs to, and draws it after
// everything else through dil::overlay, so nothing the control sits inside can
// clip it.
//
// A screen with no popup in it links none of this.
#pragma once

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_input.h"

namespace dil {

class Popup : public OverlayLayer
{
public:
    // Where on the screen it goes.
    enum class Place
    {
        Anchor,   // under the control that opened it, or over it: a combo box
        Center,   // in the middle of the screen: a Popup or a Dialog
        Point,    // at `x`, `y`: a menu where the finger went down, a tooltip
        Fill,     // the whole screen, and what is inside places itself: a Drawer
        Over,     // centred over `over`: a submenu opened where its menu was (no cascade)
        Side,     // beside the popup its anchor is in, level with the anchor: a cascading submenu
    };

    ~Popup() override;

    // What to draw, and the control it belongs to. Both are members of the
    // component that wrote them, so the Popup never owns either.
    Item*       content = nullptr;
    const Item* anchor  = nullptr;

    // Where the control it belongs to was written, when that is not `anchor`:
    // which window it is part of -- a dialog written inside a Window belongs
    // to that Window's window, whatever frame opens it. Null: the anchor's,
    // or the frame's that first draws it.
    const Item* origin  = nullptr;

    Place place = Place::Anchor;

    // Where it goes, in dp: below the anchor by `gap`, flipped above it when
    // there is no room, and kept inside the frame either way. `width` of 0
    // means as wide as the anchor, which is what a combo box wants.
    float gap   = 4.0f;
    float width = 0.0f;
    float max_height = 0.0f;   // 0: as tall as its content wants

    // Anchored, but as wide as what is in it rather than as wide as the
    // anchor: a tooltip beside a small button.
    bool  hug = false;
    // Anchored (and hugging): its middle over the anchor's middle rather
    // than its leading edge on the anchor's -- where every style puts a
    // tooltip. Left edge on left edge, a tip for a small button at a row's
    // end hung off to one side of it (controls audit 2026-12-31b).
    bool  center_on_anchor = false;

    // Place::Center and Place::Point: as wide as its content is with no room
    // to fill -- the implicit width -- and never wider than the window it
    // opens over, less its margins. A Dialog on a desktop, which would
    // otherwise fill the monitor its own window may span.
    bool  natural_width = false;
    // ...and the least that width is, in dp (0: none): a dialog of a short
    // title over a field that fills was as narrow as its buttons.
    float natural_min = 0.0f;

    // Place::Anchor with a `width`: exactly that wide (never wider than the
    // frame), whatever the content asks -- Material Menu, 200 dp with its
    // long items elided. Without it a given width is the least it takes.
    bool  fixed_width = false;

    // Place::Anchor only: over the anchor, its top on the anchor's top, rather
    // than under it -- a material2 combo box's list, which covers the box.
    // Moved up, as anything is, when it would run off the bottom.
    bool  over_anchor = false;

    // Place::Anchor only: above the anchor by `gap` first, and under it only
    // when there is no room above -- a ToolTip, which every style puts
    // above the item it is about (Material: y = -height - 24), where a finger
    // on the item does not cover it.
    bool  prefer_above = false;

    // Place::Point: where it goes, in dp, in the screen's own coordinates.
    float x = 0.0f;
    float y = 0.0f;

    // Place::Over: the rectangle it is centred over, in the frame's own
    // coordinates (pixels) -- another popup's frame(), to centre a
    // non-cascading submenu over the menu it came from.
    Rect over{};

    // Place::Side: beside the popup its anchor -- a row of a menu -- is drawn
    // in, after its trailing edge (before it, right to left), and before it
    // when there is no room there, as a desktop's submenu flips. `overlap`:
    // how far it comes over that popup, in dp (Menu.overlap). Its top
    // is the anchor's, less `side_dy` dp: a menu's own top padding, so its
    // first row is level with the row it came from.
    float overlap = 0.0f;
    float side_dy = 0.0f;

    // A cascading submenu (Place::Side; Menu.cascade): the popup it was
    // opened from stays up under it. A pick inside it closes that one too
    // (popup_close_chain), a press on its own anchor -- the row it hangs from
    // -- leaves it up, and as it goes the keyboard goes back to that popup.
    bool  cascaded = false;

    // How close to the screen's edges it may come, in dp. Each side's own, as
    // topMargin and the rest, when it is 0 or more; -1 is `margin`.
    float margin = 8.0f;
    float margin_top = -1.0f, margin_bottom = -1.0f, margin_left = -1.0f, margin_right = -1.0f;

    // Place::Anchor keeps the margins too: a menu on a
    // button near the edge stays `margin` off it, as a Popup or a Dialog does.
    // Without it an anchored popup may touch the edge -- a combo box's list,
    // a tooltip.
    bool  anchor_margins = false;

    // Whether what is under it hears a press at all while it is up.
    bool  modal = false;

    // A press anywhere else closes it, and says so; Back and Escape close it
    // too, unless it says not to -- a modal popup that says not to swallows
    // the key rather than letting it leave the screen.
    bool  dismiss_on_press = true;
    bool  close_on_escape  = true;

    // For a popup the anchor opens and closes -- a combo box, a menu on a
    // button: a press on the anchor is spent on the closing and never
    // reaches it, so tapping an open one shuts it rather than opening it
    // again, as Android's Spinner and overflow menu do. A popup the anchor
    // does not toggle -- a tooltip -- leaves this alone, so a tap on the
    // control both puts the tooltip away and does what the tap does.
    bool  swallow_anchor_press = false;

    // Menu-like: a menu, a combo box's list, a tooltip -- what a native menu
    // is, which goes when the app loses the foreground or its window is moved
    // (popup_dismiss_windows). A Dialog or a Popup stays up through those, as
    // A modal one does; only a press outside, Back or Escape closes it.
    bool  menu_like = false;

    // In a window of its own: on the monitor where it opens -- its anchor,
    // its point -- rather than the one most of its opener's window is on,
    // when it has as much room there. A menu, a combo box's list.
    bool  own_monitor = false;
    void (*on_dismiss)(void* ctx) = nullptr;
    // Back or Escape came to it while it does not close on them
    // (close_on_escape off): it takes the key, modal or not, and is told --
    // a dialog whose content has a step of its own to go back first (a
    // calendar's page of years). Unset: as before, taken in silence when
    // modal, walked past when not.
    void (*on_back)(void* ctx) = nullptr;
    void* ctx = nullptr;

    // Painted over the screen behind it: a modal popup dims what it covers.
    Color scrim{};

    // Hears no pointer at all, and in a window of its own lets a press
    // through to whatever is under it: a tooltip, which the pointer reaching
    // it must not take away from the control it describes.
    bool  passive = false;

    // Whether keys may be its at all. A drawer says no while it is shut: its
    // layer stays up then, for the strip along the edge, and a button inside
    // it that Tab had reached went on taking Space with the drawer away.
    bool  takes_keys = true;

    // The enter and exit transitions, in the one form every style gives
    // them: it opens growing from `enter_scale` to its size about its middle
    // (an ease-out over enter_ms) while it fades in -- over the first 150 ms
    // when it also grows, as material2's 220 ms scale runs beside a 150 ms
    // fade -- and fades out over exit_ms as it closes, the scrim with it.
    // 0 ms is at once, as before. Set before open(). Going, it is drawn and
    // nothing else: it hears no pointer and no key, and opened() is false.
    // Re-opened while going, it turns back from where it got to. A popup in
    // a window of its own goes at once: its window goes with it.
    float enter_ms    = 0.0f;
    float exit_ms     = 0.0f;
    float enter_scale = 1.0f;

    void open();
    void close();
    bool opened() const { return open_; }
    // Drawn at all: open, or still fading out.
    bool showing() const { return open_ || going_; }

    // Drawn only in the frames of `session`'s tree, from the start: a Window
    // that a desktop host shows as a window of its own (dil_window.h), whose
    // frames run with an input session of their own.
    void claim(const void* session)
    {
        claimed_    = true;
        session_    = session;
        own_window_ = true;
    }

    // Where it was last drawn, in the frame's coordinates. Empty until it has
    // been drawn once. For a popup in a window of its own (see PopupHost), in
    // the coordinates of the window it was opened from: where that window is
    // to put it.
    Rect frame() const { return frame_; }

    // A popup in a window of its own: that window, in the same coordinates.
    // It is frame() with room round it for the shadow a style throws, which
    // the window would otherwise cut off square; its content sits
    // window_pad() in from the window's corner, and the room is see-through.
    Rect  window_frame() const
    {
        return Rect{ frame_.x - window_pad_, frame_.y - window_pad_, frame_.w + 2.0f * window_pad_,
                     frame_.h + 2.0f * window_pad_ };
    }
    float window_pad() const { return window_pad_; }

    // The session of the frames that opened it -- where its keys arrive and
    // where it is placed from -- and of its own window's, if a host gave it
    // one; null for the screen's own frames and for none.
    const void* owner_session() const { return session_; }
    const void* window_session() const { return surface_; }

    void   layout(const Ctx& c) override;
    void   paint(const Ctx& c) override;
    void   hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;
    bool   pressed_elsewhere(const Ctx& c, Vec2 p) override;
    bool   blocks(const Ctx& c, Vec2 p) const override;
    bool   covers(const Ctx& c, Vec2 p) const override;
    Item*  key_root(const Ctx& c) override;
    const Item* tree(const void*& surface, const void*& keys, bool& own) const override;
#if DIL_ACCESSIBILITY
    const Item* a11y_tree(bool& modal, Vec2& shift, const Item*& opener) const override;
#endif

private:
    // Where it goes and how big, inside `room`: the frame's bounds, or for a
    // popup with a window of its own the work area of the monitor the frame's
    // window is on.
    Rect where(const Ctx& c, const Rect& room);
    Rect anchor_rect(const Ctx& c) const;
    // Where `it` (the anchor, or the root of the popup it is in) is drawn, in
    // the coordinates this popup is placed in.
    Rect item_rect(const Ctx& c, const Item* it) const;
    // A press at `p` in `c`'s frame lands on the anchor (in its own window).
    bool on_anchor(const Ctx& c, Vec2 p) const;
    Rect opening_rect(const Ctx& c) const;

    // ...and its content arranged there.
    void place_content(const Ctx& c);

    // A popup with a window of its own, in a pass of the frames that opened it:
    // where the window goes, and the window asked for the first time.
    void place_window(const Ctx& c);

    // Whether this is a popup a host shows in a window of its own: one that
    // is not the whole screen, while a host says it can.
    bool windowed() const;

    // Whether `c` is a pass of the tree this popup belongs to. The first pass
    // after open() claims it: that is the tree whose handler opened it. Only a
    // host with more than one live tree (the desktop preview, whose panel is a
    // second one, with input::Session set per tree) ever sees another's; there
    // the other tree's layout, paint and presses would otherwise lay the popup
    // out at their bounds and scale, or close it. A pass of a popup's own
    // window claims it for the frames that popup was opened from: a submenu
    // opened from a menu in a window of its own belongs where the menu does.
    bool mine(const Ctx& c);
    bool mine(const Ctx& c) const { return !claimed_ || c.session == session_; }

    // Whether `c` is a pass it is drawn and pointed at in: its own window's,
    // when it has one, and otherwise the frames it belongs to.
    bool drawn_in(const Ctx& c) const { return surface_ ? c.session == surface_ : mine(c); }

    bool open_ = false;
    // The transitions: how far in it is (0 gone, 1 fully there), and when
    // that was last stepped (-1: from this frame on). going_: closed, still
    // fading out.
    bool   going_    = false;
    float  shown_    = 1.0f;
    double moved_at_ = -1.0;
    // Steps shown_ to `c`'s time; true while it is still on its way.
    bool   step_motion(const Ctx& c);
    // Its opacity and scale where it is now; and the shown_ that, going the
    // other way, has that opacity (a reversal goes on from what is drawn).
    float  motion_alpha() const;
    float  motion_scale() const;
    float  shown_for_alpha(float a, bool opening) const;
    // Pushes the opacity, and the scale about `box`, for where it is now, and
    // hands the opacity back (for the scrim). The caller pops what it pushed.
    float  push_motion(const Ctx& c, const Rect& box, bool& pushed_xf, bool& pushed_op) const;
    void   finish_going();
    Rect frame_{};
    float window_pad_ = 0.0f;   // pixels; see window_frame()
    // How far what it holds paints past its frame, as its own window last
    // drew it (px; paint()): the room place_window() then leaves.
    float paints_past_ = 0.0f;
    float wanted_pad(const Ctx& c) const;
    Rect screen_{};   // the bounds it was last drawn in: a layout in others' is not its own
    bool        claimed_ = false;
    const void* session_ = nullptr;
    bool        own_window_ = false;     // a Window's layer, claimed for its window
    const void* surface_    = nullptr;   // a popup's own window, from the PopupHost
    const void* was_surface_ = nullptr;  // ...and the one it had before it last closed

    friend const void* popup_owner_of_window(const void* session, bool* found);
};

// The session of the frames a popup was opened from, given the session of its
// own window's frames -- while it is open, or after it closed -- or null when
// `session` is no popup's window: what a popup opened from inside one, a
// submenu, belongs to. The main window's session is null too, so `found`
// says which null it is.
const void* popup_owner_of_window(const void* session, bool* found = nullptr);

// A desktop host that shows a popup -- a Menu, a ComboBox's list, a ToolTip,
// a Dialog -- in a window of its own rather than over the window it was opened
// from, so it can reach past that window's edges as a native one does.
// Everything but a Popup that fills the screen: a Drawer, and a Window, which
// is dil_window.h's. Without one, every popup is drawn over its window.
struct PopupHost
{
    // It is up and placed (frame(), in its opener's window): hand back the
    // input session its own window's frames run with. The window is made
    // and moved to where frame() says by the host, before it is drawn.
    input::Session* (*open)(Popup& p);
    // It is going: the window goes with it.
    void (*close)(Popup& p);
    // The work area of the monitor the window of `session`'s frames is on,
    // in that window's own pixels: what a popup opened from it may cover.
    // With `at` (in those pixels), the monitor that rectangle is most on,
    // or nearest to, instead (Popup::own_monitor).
    bool (*work_area)(const void* session, const Rect* at, Rect& out);
    // Whether its windows can be see-through: room round a popup for the
    // shadow its style throws. A host whose cannot (X11 without an ARGB
    // visual) gets windows exactly the popup's size, the shadow cut off.
    bool see_through = true;
};
void set_popup_host(const PopupHost* host);

// Closes every menu-like popup (Popup::menu_like) shown in a window of its own
// that a press elsewhere would close, telling each: what a desktop host does
// when the app loses the foreground, or its window is moved or pressed on
// outside its client area, none of which is a press any frame sees. Dialogs
// and Popups are left up.
void popup_dismiss_windows();

// A control keeps no C++ member of its own, so the Popup belonging to one is
// kept here, found by the control's address: `dil::popup_for(&self)` in a
// control's `native { }` makes it on first use, and popup_drop() lets it go
// when the control does.
// A dimming popup's scrim: `color` with its alpha times `opacity` (kept to
// 0..1), or none when it does not dim. What Popup, Menu and Dialog hand to
// Popup::scrim when they open, and again when the colour, the opacity or
// `dim` changes while they are up (a dark/light flip: material2's dim
// colour is a different one in each).
inline Color scrim_color(Color color, double opacity, bool dim)
{
    if (!dim)
        return Color{};
    const float o = opacity < 0.0 ? 0.0f : opacity > 1.0 ? 1.0f : (float)opacity;
    const uint32_t k = color.u32();
    return Color((k & 0x00FFFFFFu) | ((uint32_t)((float)(k >> 24) * o + 0.5f) << 24));
}

// What a Popup, a Dialog and a Menu each say of how they stand over the
// screen and how they may be closed -- modal, the scrim, closePolicy with the
// two older switches over it -- written to `p`: as they open, and again when
// one of those changes while they are up. One place for what the three each
// wrote out twice (controls review 2026-12-25c). closePolicy's press bits
// are 1, 2, 4 and 8; Escape's is 16.
inline void popup_policy(Popup& p, bool modal, Color scrim, double scrim_opacity, bool dim,
                         bool close_on_press_outside, bool close_on_escape, int close_policy)
{
    p.modal            = modal;
    p.scrim            = scrim_color(scrim, scrim_opacity, dim);
    p.dismiss_on_press = close_on_press_outside && (close_policy & 15) != 0;
    p.close_on_escape  = close_on_escape && (close_policy & 16) != 0;
}

Popup& popup_for(void* owner);
void   popup_drop(void* owner);

// Whether anything at all is open: what a screen's back key asks before it
// does anything else.
bool   popup_any_open();

// Closes the topmost one and says whether there was one: the back key's answer.
// With a frame, only among those whose keys arrive in that frame's window --
// Escape in one window does not close a menu open in another.
bool   popup_close_top();
bool   popup_close_top(const Ctx& c);

// Closes the open one `item` is drawn in -- the menu a MenuItem belongs to --
// whatever its closePolicy, and says whether there was one. Nothing else is
// touched: a dialog under the menu stays up.
bool   popup_close_holding(const Item* item);

// The same, and with it every popup a cascade of them was opened from (a
// pick in a cascading submenu closes the whole menu): the first one of the
// chain is closed, the rest go with it (what was opened from inside a popup
// closes with it). The same as popup_close_holding() for one that is not
// cascaded.
bool   popup_close_chain(const Item* item);

// The cascaded popups open now whose anchor is `root` or inside it -- a
// menu's submenus, hanging from its rows: closed, each saying so; or whether
// there is one.
void   popup_close_cascades_in(const Item* root);
bool   popup_cascade_open_in(const Item* root);

// A cascaded popup is going (its on_dismiss): the popup it was opened from,
// when that is still up, takes the keyboard back. Nothing for another.
void   popup_refocus_opener(const Popup& p);

// The system's delay before a submenu opens under a resting pointer (and
// another row's closes), in ms: Windows' "MenuShowDelay", 400 elsewhere.
int    menu_show_delay_ms();

// Where the topmost open one was last drawn, in the frame's coordinates; empty
// when none is open. A submenu reads its menu's before that menu closes.
Rect   popup_top_frame();

} // namespace dil
