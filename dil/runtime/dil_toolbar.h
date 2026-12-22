#pragma once

// EditableToolBar's runtime (dil/controls/common/editable_tool_bar.dil): a
// toolbar whose user puts its buttons in an order of their own, deletes some,
// puts them back and adds dividers -- an app's arrangeable bar made a control.
//
// A piece is one or more children of the bar's row with one key, written
// `EditableToolBar.key: "copy"` (dilc keeps every EditableToolBar.* of an
// element in a ToolPieceAttached beside it, found by its item in a side
// table: dil::Item has no field for it, so an app with no such bar pays
// nothing). The row is a HorizontalLayout whose children the bar puts in the
// order (BoxLayout::order_fn) and of which it takes out, at the width it has,
// what goes into ⋯ (BoxLayout::fit_fn / aside). Nothing the screen wrote is
// built again when the order changes.
//
// The dividers, the boxes drawn round the pieces while they are arranged and
// the backdrop behind the pinned end items are the bar's own items, made here
// and kept in the row by the order hook: a Repeater of the control's own in
// the row would refill it -- and drop the app's pieces -- each time its count
// changed.
//
// The order is a list of keys, "div" for a divider. What is saved is the order
// and `known`, every key it was made against: a key in `known` but not in the
// order was deleted by the user; one in neither is new (a later version's
// button) and goes in after its neighbour in the default order. The default
// order is the written one, an EditableToolBarDivider written among the
// children standing for a "div".
//
// Header-only (dil_toolbar_impl.h): only what includes it -- the control, and
// a screen that writes EditableToolBar.* -- compiles it, and no runtime source
// list needs a file of its own.

#include "dil/runtime/dil.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace dil {

// What a child of the bar's row is to the bar (EditableToolBar.dil_role,
// written only by the control's own .dil files).
enum class ToolRole : int
{
    Piece  = 0,   // the app's: a piece (key) or an end item (pinned)
    More   = 4,   // ⋯
    Menu   = 5,   // the built-in ☰
    Marker = 6,   // EditableToolBarDivider: a default divider's place, never shown
};

// EditableToolBar.* of one element.
struct ToolPieceAttached
{
    Item*       item = nullptr;
    std::string key;
    std::string action;   // what triggered() says for it; empty: the key
    std::string text;     // ⋯'s row and the menus; empty: its ToolTip.text, else the key
    // The name of the piece this item is part of, in the menus that list
    // pieces (Insert button ▸, Delete): a group's, written on any one of its
    // items. Empty: a group is named by its items' words, joined.
    std::string group_text;
    std::string glyph;
    std::string family;
    std::string icon;
    bool        deletable = true;
    bool        pinned    = false;   // an end item: outside the order, at the right
    bool        enabled   = true;    // ⋯'s row (with the item's own `enabled`)
    bool        overflow  = true;    // may go into ⋯
    int         role      = 0;       // ToolRole

    ToolPieceAttached() = default;
    ToolPieceAttached(const ToolPieceAttached&) = delete;
    ToolPieceAttached& operator=(const ToolPieceAttached&) = delete;
    ~ToolPieceAttached();

    // The component's constructor: `it` is the element it belongs to.
    void attach(Item& it);
};

// The EditableToolBar.* of `it`, or null.
ToolPieceAttached* toolbar_piece(const Item* it);

// What dilc writes for `EditableToolBar.<field>: value`.
void toolbar_piece_key(Item& it, const std::string& v);
void toolbar_piece_action(Item& it, const std::string& v);
void toolbar_piece_text(Item& it, const std::string& v);
void toolbar_piece_group_text(Item& it, const std::string& v);
void toolbar_piece_glyph(Item& it, const std::string& v);
void toolbar_piece_family(Item& it, const std::string& v);
void toolbar_piece_icon(Item& it, const std::string& v);
void toolbar_piece_deletable(Item& it, bool v);
void toolbar_piece_pinned(Item& it, bool v);
void toolbar_piece_enabled(Item& it, bool v);
void toolbar_piece_overflow(Item& it, bool v);
void toolbar_piece_dil_role(Item& it, int v);

// ---- the order ------------------------------------------------------------------

namespace toolbar {

bool is_div(const std::string& k);
// The order to show: `order` with keys the bar does not have dropped, and the
// pieces of `defaults` it never knew of put in after their neighbour (a piece
// in `fixed` -- not to be deleted -- always comes back). Empty `order`: `defaults`.
std::vector<std::string> merge(const std::vector<std::string>& order, const std::vector<std::string>& known,
                               const std::vector<std::string>& defaults, const std::vector<std::string>& fixed);
// Every key `defaults` has but "div": what an order made now is made against.
std::vector<std::string> known_of(const std::vector<std::string>& defaults);
std::vector<std::string> moved(const std::vector<std::string>& keys, int from, int to);
std::vector<std::string> removed(const std::vector<std::string>& keys, int at);
// `key` right after `at` (-1 or past the end: at the end). A piece already
// there is not put in twice; a "div" is.
std::vector<std::string> inserted(const std::vector<std::string>& keys, int at, const std::string& key);
// `key` put in at `pos` (0: first; clamped to the end), the same rule.
std::vector<std::string> inserted_at(const std::vector<std::string>& keys, int pos, const std::string& key);
// The pieces of `defaults` not in `keys`, but those in `fixed`, in default order.
std::vector<std::string> deleted(const std::vector<std::string>& keys, const std::vector<std::string>& defaults,
                                 const std::vector<std::string>& fixed);
int count_divs(const std::vector<std::string>& keys);

} // namespace toolbar

// ---- one bar -------------------------------------------------------------------

// How the bar's own items look; lengths in dp.
struct ToolBarLook
{
    Color divider{};
    Color outline{};
    Color backdrop{};
    float divider_height      = 18.0f;
    float divider_edit_width  = 10.0f;   // the handle round a divider while arranged
    float divider_edit_height = -1.0f;   // < 0: the row's height
    float outline_radius      = 4.0f;

    bool operator==(const ToolBarLook& o) const
    {
        return divider.v == o.divider.v && outline.v == o.outline.v && backdrop.v == o.backdrop.v &&
               divider_height == o.divider_height && divider_edit_width == o.divider_edit_width &&
               divider_edit_height == o.divider_edit_height && outline_radius == o.outline_radius;
    }
};

class ToolBarState
{
public:
    ToolBarState() = default;
    ToolBarState(const ToolBarState&) = delete;
    ToolBarState& operator=(const ToolBarState&) = delete;
    ~ToolBarState();

    // The row the pieces are in; the control (`owner`) is told at the top of
    // the next frame when what it shows from here changed (`changed`).
    void       attach(BoxLayout& row, void* owner, void (*changed)(void* owner));
    void       detach();
    BoxLayout* row() const { return row_; }

    // From the control: the order shown, whether it is being arranged,
    // whether ⋯ is used at all, how the bar's own items look.
    void set_keys(const std::vector<std::string>& keys);
    void set_editing(bool on);
    void set_overflow(bool on);
    void set_look(const ToolBarLook& look);

    // Read by the control when it is told of a change.
    const std::vector<std::string>& defaults() const { return defaults_; }   // the written order
    const std::vector<std::string>& fixed() const { return fixed_; }         // keys not deletable
    const std::vector<std::string>& cut() const { return cut_; }             // ⋯'s rows: actions
    // px of the window, while arranged: the edge of the end items nearest the
    // pieces (their left edge; their right one right to left); < 0: none.
    float edit_right() const { return edit_right_; }
    bool  rtl() const { return rtl_; }                                       // the row runs right to left

    // A piece's or an action's words and picture, for the menus and the ghost.
    std::string text_of(const std::string& key_or_action) const;
    std::string glyph_of(const std::string& key_or_action) const;
    std::string family_of(const std::string& key_or_action) const;
    std::string icon_of(const std::string& key_or_action) const;
    bool        enabled_of(const std::string& action) const;
    bool        deletable(const std::string& key) const;

    // In px of the window: the piece of the order under x (-1: none), its
    // box, and where piece `drag` would go put down at x.
    int  piece_at(float x) const;
    bool box(int at, Rect& r) const;
    int  drop_index(float x, int drag) const;
    // Where something put in at x goes in the order: after the piece under
    // it, else after the last piece before x (0: before them all).
    int  slot_at(float x) const;
    // Piece `at` (of the order) drawn faint while it is dragged; -1: none.
    // Kept through a change of the order: faded once the row has it.
    void set_dragged(int at);
    // An item with EditableToolBar.* going away: nothing of the bar's points
    // at it any more (ToolPieceAttached's destructor).
    void forget_(const Item* it);
    // How many of the bar's dividers are shown (its tests).
    int dividers_shown() const;

    // A piece's words or picture changed: the control is told (its menus).
    void words_changed();
    // The frame-task hook's: whether it was told, and telling it now.
    bool pending() const { return pending_; }
    void fire_();

    // The hooks (BoxLayout::order_fn / fit_fn).
    void order(std::vector<Item*>& kids);
    void fit(const Ctx& c, BoxLayout& row, Rect content, int phase);

private:
    struct Classed
    {
        std::unordered_map<std::string, std::vector<Item*>> pieces;   // by key, written order
        std::vector<Item*> ends, markers, loose;
        Item*              more = nullptr;
        Item*              menu = nullptr;
    };
    // One of the bar's own items, with the Layout.* that gives a divider its handle.
    // The backdrop's blocker: a press on it (between two end items) is
    // nobody's, not the hidden piece's beneath.
    struct Own
    {
        std::unique_ptr<Rectangle>      item;
        std::unique_ptr<LayoutAttached> layout;
        std::unique_ptr<PointerHandler> blocker;   // the backdrop's; after `item`: gone first
    };

    bool own_(const Item* it) const;
    Own  make_(bool divider) const;
    void keep_own_(std::vector<Item*>& kids);
    void classify_(const std::vector<Item*>& kids, std::vector<std::string>& defaults,
                   std::vector<std::string>& fixed);
    bool box_of_(int at, Rect& r) const;
    void size_own_(const Ctx& c);
    const ToolPieceAttached* find_(const std::string& key_or_action) const;
    void tell_();
    void fade_();
    void unfade_();

    BoxLayout* row_   = nullptr;
    void*      owner_ = nullptr;
    void (*changed_)(void*) = nullptr;
    bool pending_ = false;   // told, not heard yet

    std::vector<std::string> keys_;
    bool                     editing_  = false;
    bool                     overflow_ = true;
    ToolBarLook              look_;
    float                    sized_scale_ = 0.0f;   // the scale the own items were last sized at
    bool                     sized_edit_  = false;
    bool                     look_due_    = true;

    // The bar's own items: dividers (one per "div" of the order, more kept),
    // outlines (one per piece), the backdrop.
    std::vector<Own> divs_, outlines_;
    Own              backdrop_;

    // The children in the order the screen wrote them (a refill hands them
    // over in it), and what order() made of them last.
    std::vector<Item*> written_, last_;
    Classed            cls_;
    // Per piece of keys_: its items (a divider's one, a group's several).
    std::vector<std::vector<Item*>> placed_;
    Rect                            content_{};

    std::vector<std::string> defaults_, fixed_, cut_;
    float                    edit_right_ = -1.0f;
    bool                     rtl_        = false;

    // find_()'s: each piece's EditableToolBar.* by its action and by its key,
    // made again after the pieces or their words changed.
    mutable std::unordered_map<std::string, const ToolPieceAttached*> by_action_, by_key_;
    mutable bool                                                      lookup_due_ = true;

    int dragged_ = -1;   // the piece of the order drawn faint

    struct Faded
    {
        Item* item;
        float opacity;
    };
    std::vector<Faded> faded_;
};

// The state of the bar `owner` (the control), made on first use.
ToolBarState& toolbar_for(const void* owner);
void          toolbar_drop(const void* owner);

} // namespace dil

#include "dil/runtime/dil_toolbar_impl.h"
