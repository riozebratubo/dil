// DIL - what the navigation containers need that DIL cannot say by itself.
//
// Three things live here, and nothing else:
//
//   * A StackView's stack. Its pages are elements written inside it, so the
//     control has no way to hold a list of them: `stack.push(detail)` hands
//     the page's item over, and the list of what is on the stack -- and the
//     placing of the top one, the one beneath and the one sliding out -- is
//     kept here, by the control's own address.
//   * Which TabButton belongs to which TabBar. Two controls of different types
//     cannot reach into each other, as dil_checkgroup.h says of the
//     checkables; the buttons of a bar are the children of its row, which is
//     how the two find each other here.
//   * How wide each pane of a SplitView is. The panes are the screen's
//     elements and the handles between them are the control's, so the sizes
//     belong to neither: they are kept here and applied to both.
//
// Everything here is called from the `native { }` blocks in
// dil/controls/common/*.dil; nothing else uses it. A screen with no
// navigation container links none of it.
#pragma once

#include "dil/runtime/dil.h"

#include <string>

namespace dil {

class Animation;

//-----------------------------------------------------------------------------
// StackView
//-----------------------------------------------------------------------------

// The pages on one StackView's stack, bottom first, each as the item it
// contributes to the view. Nothing here owns a page: every one of them is a
// member of the component that wrote it.
struct PageStack
{
    std::vector<Item*> pages;

    // The view's box, which holds the pages written inside it and those
    // another view's pages were moved into (stack_push).
    Item* box = nullptr;

    // The page on its way out while a pop or a replace slides, which is no
    // longer on the stack but still drawn.
    Item* leaving = nullptr;

    // Which way the last move went: 1 pushing (the new page comes in from the
    // trailing edge), -1 popping (the old one leaves that way).
    float dir = 1.0f;

    // stack_pop_to_quiet()'s new top, not yet told it is up (see there).
    Item* quiet = nullptr;

    // What pushEnter, pushExit, popEnter and popExit say, in that order:
    // one property of the page, animated from `from` to `to` over `ms` (dp for
    // x and y, 0..1 for opacity, a factor for scale, degrees for rotation).
    // prop 0 is a role nobody wrote. With none of the four written the move is
    // the slide.
    struct Move
    {
        uint8_t prop   = 0;   // 0 none, 1 opacity, 2 x, 3 y, 4 scale, 5 rotation
        uint8_t easing = 0;   // dil::Easing
        float   from   = 0.0f;
        float   to     = 1.0f;
        float   ms     = 250.0f;
    };
    Move moves[4];
    bool custom = false;

    // Pages the stack made itself -- `push(SettingsPage, { ... })`, a page by
    // its component's name -- each destroyed once it is off
    // the stack and out of the picture.
    struct Made
    {
        Item*     page = nullptr;
        HandleRef made;
    };
    std::vector<Made> made;

    // The slide in fast frames (stack_fast_slide): how far it is, as the
    // control's `slide` says, and which way the box reads (mirrored) when the
    // pages were last placed.
    float (*slide)(void* owner) = nullptr;
    bool  mirrored              = false;
};

// The slide as a fast animation ("Fast frames" in dil.h): `anim` (the
// control's slide animation) moves the page coming in or going out by its x
// alone in the frames between, with what it drew moved as it is; the frame
// that ends it places the pages as stack_place() always has. `value` reads the
// control's `slide`. Not for a stack with transitions of its own (custom).
void stack_fast_slide(void* owner, Animation& anim, float (*value)(void* owner));

// A page created into the stack's box for a push by name: the stack owns it
// from now on, and destroys it once it has been popped and has slid out.
void stack_adopt(void* owner, Item* page, HandleRef made);

// Says one role's transition; the control does it for each of the four it was
// given. `role` is 0 pushEnter, 1 pushExit, 2 popEnter, 3 popExit.
void stack_move(void* owner, int role, int prop, float from, float to, float ms, int easing);

// How long the move that was just started runs: the longest of the two roles
// it plays, in ms, or 0 when the stack has no transitions of its own and the
// slide is used.
float stack_move_ms(void* owner);

PageStack& stack_for(void* owner);
void       stack_drop(void* owner);

// What the control's own functions do. Each says whether anything changed, so
// the control only runs a transition when something moved.
bool stack_push(void* owner, Item* page);
bool stack_pop(void* owner);
bool stack_replace(void* owner, Item* page);

// A page written inside another StackView may be pushed (or replaced in) here:
// it comes off that view's stack and its item moves into this view's box --
// pop() from one StackView and push() onto another, which the original app
// does to move its screens between a phone's single stack and a landscape
// split's panes. The view it left runs what it said with stack_hook_changed(),
// so its depth and its pages follow.
void stack_hook_changed(void* owner, void (*changed)(void*));

// insertItem(index, item): `page` at `index` on the stack,
// bottom first -- the top when `index` is past it or negative -- taken off
// the stack if it was already on it, and from another view if it was there.
// Only a page that lands on top is told it is activated. No transition.
bool stack_insert(void* owner, int index, Item* page);

// Where `page` is on the view's stack, bottom first, or -1.
int stack_index_of(void* owner, const Item* page);

// The page at `index`, bottom first, or null (get()).
Item* stack_at(void* owner, int index);

// clear(): every page off the stack, the first too, with no transition;
// each is told it is deactivated (the top) and removed. Says whether there was
// anything to take off.
bool stack_clear(void* owner);

// popToIndex(index): the pages above `index` off the stack,
// the top one sliding out as a pop does; `index` past the top or below 0 does
// nothing. Says whether anything moved.
bool stack_pop_to(void* owner, int index);

// A Navigator's `reload` (dilc review 2026-10-19 RN-16): the page off its
// stack and straight back on with the slide, which must not tell the page
// beneath it that it came up and went down again inside one call.
// stack_pop_to_quiet() pops as stack_pop_to() does but does not fire
// Activated on the new top, and remembers it; the next stack_push() on this
// stack does not fire Deactivated on it either. stack_quiet_end() tells the
// remembered page it is the top after all when no push followed (the page
// went to another stack), and forgets it.
bool stack_pop_to_quiet(void* owner, int index);
void stack_quiet_end(void* owner);

// StackView attached signals on a page -- `StackView.onActivated`,
// `onDeactivated` and `onRemoved` -- which dilc wires to the item the page
// is on the stack as. They fire as push, pop and replace change the stack
// (at the call, not after the slide: a page's work -- a scan it starts, a
// scan it stops -- should not wait for an animation), from the handler that
// moved it, so inside the frame. A StackPageHook is a member of the
// component that wrote the handler and unhooks itself with it.
enum StackEvent
{
    StackActivated   = 0,   // it became the top page (pushed, or uncovered by a pop)
    StackDeactivated = 1,   // it stopped being the top page
    StackRemoved     = 2,   // it left the stack (popped or replaced)
};

class StackPageHook
{
public:
    StackPageHook() = default;
    ~StackPageHook();
    StackPageHook(const StackPageHook&) = delete;
    StackPageHook& operator=(const StackPageHook&) = delete;

    void attach(const Item* page, int event, void (*fn)(void*), void* ctx);

    const Item* page  = nullptr;
    int         event = 0;
    void (*fn)(void*) = nullptr;
    void*       ctx   = nullptr;
};

// The initial page: the one given, or the first written inside when none was.
// Said once, when the view is built; it never runs a transition.
void stack_init(void* owner, Item& box, Item* initial);

Item* stack_top(void* owner);
int   stack_depth(void* owner);

// The back key: said once by each view, which hands over how it pops itself --
// a pop is a transition, not just a change to the list here, so it takes the
// frame context, as every back-key handler now does. Registered into the
// same list a popup or a swiped row uses, so a StackView's page is popped
// after whatever popup is open has had the key, and the newest view is asked
// first among several.
void stack_hook_back(void* owner, bool (*pop)(void*, const Ctx&));

// What a Navigator (dil_navigator.h) needs of the stacks it manages:
//
// stack_watch(): `fn(ctx)` after any stack changed -- a push, a pop, a page
// taken by another view, a slide that finished taking a page out of the
// picture, a view gone. One watcher per ctx; stack_unwatch() forgets it. A
// screen with no Navigator registers none, and the stacks pay one test.
void stack_watch(void* ctx, void (*fn)(void*));
void stack_unwatch(void* ctx);

// The page sliding out of the view right now, or null.
Item* stack_leaving(void* owner);

// Whether the view and everything holding it are shown.
bool stack_shown(void* owner);

// What the back key does to this view -- its own pop, with the transition --
// asked directly. False when it had nothing to pop.
bool stack_back(void* owner, const Ctx& c);

// Places the pages inside `box`: the top one, the one beneath it and the one
// leaving, and nothing else. `k` is how far the transition has got, 0 to 1,
// and 1 puts the top page exactly over the box. Every page is sized to the
// box, as StackView sizes its items.
// `mirrored`: right to left, where the trailing edge the slide comes in from
// is the left-hand one (StackView: `(control.mirrored ? -1 : 1) * width`).
void stack_place(void* owner, Item& box, float k, float total_ms = 0.0f, bool mirrored = false);

//-----------------------------------------------------------------------------
// TabBar and TabButton
//-----------------------------------------------------------------------------
//
// A button says which item it contributes and how its `checked` is written; a
// bar says which container holds its buttons and how its `currentIndex` is
// written. A button whose item is a child of a bar's row belongs to that bar,
// and where it is among that row's children is its index.

void tab_button_join(void* self, const Item* item, void (*set_checked)(void*, bool));
void tab_button_leave(void* self);

// The button was tapped: its bar's currentIndex moves to it.
void tab_button_clicked(void* self);
// ...tapped while it is the bar's current one already: the bar's set_current
// is called with -1 - its index, for a bar that says so (a NavigationBar's
// `activated`; a TabBar takes no notice).
void tab_button_again(void* self);

// A word the bar says about itself to its buttons -- a NavigationBar 0 and a
// NavigationRail 1, which is how a NavigationItem knows which way to lay
// itself out. A button gives its hook after it joined (told the bar's word at
// once when it is already in one); the bar says it whenever it changes, and a
// button joining later hears it as it gives its hook.
void tab_button_flag_hook(void* self, void (*set_flag)(void*, int));
void tab_bar_set_flag(void* self, int flag);

void tab_bar_join(void* self, const Item* row, void (*set_current)(void*, int));
void tab_bar_leave(void* self);

// Said whenever the bar's currentIndex changes, including the first time: each
// button of the bar is told whether it is the one.
void tab_bar_current(void* self, int index);

// How many buttons the bar holds, which is what a PageIndicator over a TabBar
// would ask.
int  tab_bar_count(void* self);

// Watches the bar's row the way pager_watch below watches a SwipeView's: when
// the number of tabs changes -- or the same number holds all-new tabs, a
// repeater's list reassigned -- `recount(owner, n)` is called once a frame,
// and the bar spreads them again. Without it a tab added or taken away at run
// time kept the old count and widths until the bar itself was resized.
// A tab shown or hidden is a recount too: the line goes among the shown tabs.
void tab_bar_watch(void* owner, Item& row, void (*recount)(void*, int));
void tab_bar_unwatch(void* owner);

// How many of `row`'s tabs are shown, and where tab `index` is among them --
// -1 when it is hidden or there is no such tab: what the line under the
// current tab is placed from, as the row lays out only the shown ones.
int  tab_bar_shown(const Item& row);
int  tab_bar_slot(const Item& row, int index);
// Tab `index` itself, or null: where the bar's own focus goes.
Item* tab_bar_item(const Item& row, int index);

//-----------------------------------------------------------------------------
// Menu and MenuItem
//-----------------------------------------------------------------------------
//
// The same arrangement as a TabBar and its buttons: a MenuItem's root is a
// child of the menu's column, which is how the two find each other without the
// menu reaching into what the screen wrote inside it. The index counts the
// column's layout children -- separators among them, as contentModel
// counts them -- and the arrows skip whatever is not a row that can be picked.

void menu_item_join(void* self, const Item* item,
                    void (*set_highlighted)(void*, bool),
                    void (*click)(void*, const Ctx&),
                    bool (*submenu)(void*) = nullptr,
                    std::string (*text)(void*) = nullptr);
void menu_item_leave(void* self);

// The row says whether it draws an icon before its text, and every row of the
// same menu is told (`set_column`) whether any of them does: those with none
// then keep the icon's room, so the rows' texts start in one line -- "Copy"
// with an icon stood further in than "Paste" without (controls audit
// 2026-12-31). Said again whenever the row's icon comes or goes.
void menu_item_icon(void* self, bool has, void (*set_column)(void*, bool));

// The pointer is over this row: its menu's currentIndex moves to it
// hover moves the highlight.
bool menu_item_hovered(void* self);

// `reopen` opens the menu again where it last was with row `index`
// highlighted: what Left in one of its submenus comes back to (or, when it
// is still up under a cascading one, gives it the keyboard on that row).
// `cascades` says whether it cascades its submenus (Menu.cascade);
// `hovered` hears the pointer come to rest on row `index`.
void menu_join(void* self, const Item* column, void (*set_current)(void*, int),
               void (*reopen)(void*, int, const Ctx&) = nullptr, bool (*cascades)(void*) = nullptr,
               void (*hovered)(void*, int) = nullptr);
void menu_leave(void* self);

// The menu's currentIndex changed: every row of it is told whether it is the
// one, which is what draws the highlight.
void menu_current(void* self, int index);

// The row the arrows land on from `index` going `by` (+1 or -1): wrapping
// round the ends and skipping separators and rows that are disabled or hidden,
// as a menu's arrows do. From -1 -- nothing highlighted -- down lands on the
// first row and up on the last. -1 back when there is nothing to land on.
int  menu_step(void* self, int index, int by);

// Clicks the row at `index`, as Return does: the row's own click(), which
// toggles a checkable one, closes the menu and says triggered.
void menu_trigger(void* self, int index, const Ctx& c);

// Whether the row at `index` opens a submenu (Right opens it).
bool menu_row_submenu(void* self, int index);

// The label of the row at `index`, its `&` and all: what a typed letter is
// looked for in. "" for a row that cannot be picked (a separator, one that is
// disabled or hidden) and past the end.
std::string menu_row_text(void* self, int index);

// A pick made from the keyboard: the submenu it opens starts with its first
// row highlighted, as a desktop menu's does (dil_openSubmenu() asks).
void menu_key_trigger(void* self, int index, const Ctx& c);
bool menu_key_opening();

// Left in a submenu: the menu whose row `opener` is written in -- the row
// the submenu was opened from -- opens again with that row highlighted. False
// when `opener` is in no menu (a top-level menu: Left does nothing there).
bool menu_back(const Item* opener, const Ctx& c);
bool menu_in_menu(const Item* opener);

// Cascading submenus (Menu.cascade). Whether the menu whose row
// `opener` is (or is inside) cascades: 1, 0, or -1 when it is in no menu.
int  menu_cascades(const Item* opener);
// The cascading submenus of that menu's other rows closed: one opening
// beside its row takes the place of whichever was open.
void menu_close_sibling_cascades(const Item* opener);
// The pointer has rested on row `index` of menu `self` for the menu delay
// (dil::menu_show_delay_ms()): the other rows' submenus close, and that
// row's opens if it has one -- unless the pointer has gone on into another
// menu since (the submenu it was making for, across the rows in between).
void menu_hover_settle(void* self, int index, const Ctx& c);

// Every button of `row` made the same width: the room shared equally
// TabBar shares it, by stretch rather than by a width in pixels, so it holds
// through a resize or a change of scale. A tab written with a width of its own
// keeps it, as TabBar keeps one (widthValid), and the rest share what is
// left. Says how many there are.
int  tab_bar_spread(Item& row, float spacing_px);
// The same for a bar that scrolls: each tab as wide as its own label asks
// (its implicit width), `min_px` at least, where sharing the bar equally
// would leave every one of them `min_px` and its label an ellipsis. The
// widths are given as the tabs' shares of the row (their stretch), so the
// row, made as wide as what this answers -- all of them and the spacing
// between, in pixels -- lays each out at its own. `count` is how many tabs.
float tab_bar_spread_own(Item& row, float spacing_px, float min_px, float bar_w_px, const Ctx& c, int& count);

// Where the `slot`-th SHOWN tab of `row` will sit along a bar `bar_w_px` wide
// with `spacing_px` between the tabs, in px from the row's start, and how wide
// it will be -- from the tabs' own widths and the equal share of the rest, the
// same arithmetic the layout does, so a bar's underline can be placed in the
// pass that places the tabs. False for a slot that is not there.
bool tab_bar_slot_geom(const Item& row, int slot, float bar_w_px, float spacing_px, float& x_px, float& w_px);

//-----------------------------------------------------------------------------
// SwipeView
//-----------------------------------------------------------------------------

// Every page in `row` is made exactly as wide as `box` -- the view itself --
// and given its height, which is what a pager wants of its pages whatever they
// say for themselves. Says how many there are, which is the view's `count`.
//
// `length_px`, when given, is the view's length along its axis now (its width,
// or its height for a vertical view): that in dp times the scale of this
// frame. A change of scale (the display-size setting, the
// preview's zoom) is seen before the view is laid out again, when its frame
// still holds the old pixel width -- sizing the pages from that made each one
// too wide or too narrow, and every page after the first slid off by the
// difference.
int  pager_size_pages(Item& box, BoxLayout& row, float length_px = -1.0f, bool vertical = false);

// Turns a SwipeView's row of pages (a BoxLayout) to run down rather than
// across, or back: its axis, and which of its sides is content-sized.
void pager_axis(BoxLayout& row, bool vertical);

// Pages that come and go after the view is built -- a Repeater whose model
// drops to 0, the way to take a page out of a SwipeView -- are seen once a
// frame: when the number in `row` changes, `recount(owner, n)` is called, and
// the view sizes its pages again. Nothing but the size would otherwise count
// them, and the view kept an empty page where the gone one had been.
void pager_watch(void* owner, Item& row, void (*recount)(void*, int));
void pager_forget(void* owner);

//-----------------------------------------------------------------------------
// SplitView
//-----------------------------------------------------------------------------

// Places the panes of `box` along one axis with `handle` px between them, and
// puts the elements inside `handles` -- one fewer than the panes -- in the
// gaps. The sizes are kept between frames: a pane that was dragged keeps what
// it was dragged to, and what nobody set is shared out from each pane's
// implicit size, or evenly. What a pane asks for is its `SplitView.preferredWidth`
// (`preferredHeight` down the other axis) -- the same number as
// `Layout.preferredWidth` -- or else its implicitWidth or implicitHeight; the
// least and most it takes are its `SplitView.minimumWidth` and `maximumWidth`
// (or minWidth and maxWidth), and the pane with `SplitView.fillWidth: true`
// takes whatever the others leave.
//
// Says how many panes there are, which is what the control's `count` is: one
// handle is written per gap.
// `scale` is the display's, which the sizes kept here are in the pixels of:
// when it changes they are brought along (review 2026-11-14; 0, not followed).
int  split_place(void* owner, Item& box, Item* handles, bool horizontal, float handle_px, float scale = 0.0f);

// Handle `i` is grabbed: what pane i and its partner are now is where a
// drag's distance is measured from, so split_drag() below can set an
// absolute size on every move rather than adding to whatever the last move
// already set. The partner is the next pane that is SHOWN, not simply
// i + 1: handle i sits between pane i and the next pane that is seen, so a
// hidden pane between two shown ones still leaves them a handle.
void split_grab(void* owner, Item& box, int i);

// Handle `i` has moved `d` px along the axis since it was grabbed: pane i
// takes the room and its grabbed partner gives it up, neither past its minimum.
void split_drag(void* owner, Item& box, int i, float d, bool horizontal, float handle_px);

// Said once by each view, with what it does to be laid out again. A pane that
// writes something new for what it asks for -- `SplitView.preferredWidth`, its
// least or most, whether it fills, or that it is shown -- is noticed once a
// frame, the panes are placed again as split_place() last placed them, and
// `replace` is called for the view.
void split_hook(void* owner, void (*replace)(void*));

// A new axis: the room is shared out again from scratch at the next
// split_place(), as on the first; the hook split_hook() gave is kept.
void split_reset(void* owner);

// Right to left: a row's first pane is at the right-hand end of the box, the
// handles between as before. Takes effect at the next split_place(); a drag's
// distance is the control's to turn over (split_drag() counts toward the end).
void split_mirror(void* owner, bool mirrored);

void split_drop(void* owner);

} // namespace dil
