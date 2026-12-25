// DIL - focus, keys, KeyNavigation and Shortcut: keyboard model.
//
// Focus is asked for per focus scope. `focus: true` on an item asks for it in
// the nearest FocusScope holding the item, or, with none, in the scope that is
// the whole tree -- the window. One item in a scope has focus: the last to
// ask. The item with active focus is found from the top: the one with focus in
// the tree's scope, and, if that is a FocusScope, the one with focus inside it,
// and so on down. When the one found is hidden or disabled, the scope it is in
// keeps active focus instead -- nobody, for the tree's -- and it has it back
// when it is shown or enabled again.
//
// Keys go to the item with active focus and then, while nobody accepts them,
// to each item holding it. A handler does not run when the host hands a key
// over: it runs in the next build(), routed with the frame's pointer events.
//
// Defined in dil_focus.cpp.
#pragma once

#include <string>
#include <vector>

#include "dil/runtime/dil_keycodes.h"

namespace dil {

// A key as a Keys handler sees it: `key`, `modifiers`, `text`, `isAutoRepeat`
// and `count`, and `accepted`, the one thing a handler writes.
struct KeyEvent
{
    int         key         = 0;
    int         modifiers   = 0;
    std::string text;
    bool        auto_repeat = false;
    int         count       = 1;
    bool        accepted    = false;
};

using KeyFn = void (*)(void*, KeyEvent&);

// What `Keys.*` puts beside an element. The order: a handler for this very
// key first, with the key accepted unless it says otherwise; then, if nobody
// accepted it, `onPressed`, with the key not accepted unless it says so.
struct KeysAttached
{
    struct ForKey
    {
        int   key;
        KeyFn fn;
        void* ctx;
    };

    bool                enabled      = true;
    KeyFn               on_pressed   = nullptr;
    void*               pressed_ctx  = nullptr;
    KeyFn               on_released  = nullptr;
    void*               released_ctx = nullptr;
    std::vector<ForKey> for_key;

    // onShortcutOverride: heard before any Shortcut; accepting the event keeps
    // the key from the Shortcuts and sends it on as an ordinary press.
    KeyFn               on_override  = nullptr;
    void*               override_ctx = nullptr;

    // Keys.priority: AfterItem lets the item's own handling (a text field's
    // typing) see the key first. BeforeItem, default, is false here.
    bool                after_item   = false;

    // Keys.forwardTo: items that get the key first, in order, while nobody has
    // accepted it; the handlers here hear it after them. Each
    // hears it through its own Keys and KeyNavigation and its own handling, as
    // a sent event would, but what holds it does not.
    std::vector<Item*>  forward_to;
    // Set while the key is with the forwards: one that comes back round passes
    // these Keys by instead of going round again.
    bool                forwarding   = false;

    void add(int key, KeyFn fn, void* ctx) { for_key.push_back({ key, fn, ctx }); }
};

// What `KeyNavigation.*` puts beside an element: where each key moves focus.
// Mirrored, left and right trade places.
struct KeyNavigationAttached
{
    Item* left    = nullptr;
    Item* right   = nullptr;
    Item* up      = nullptr;
    Item* down    = nullptr;
    Item* tab     = nullptr;
    Item* backtab = nullptr;

    // Only with Keys.priority: Keys.AfterItem, where both come after the
    // item's own handling: the one the element writes first hears a key
    // first. Otherwise Keys is first, then the item, then this.
    bool  before_keys = false;
};

// FocusScope: an Item that is its own focus scope. What asks for focus
// inside it competes only with what else is inside it.
class FocusScope : public ItemContainer
{
public:
    FocusScope() { focus_scope = true; }
};

// Shortcut: a key combination that works wherever focus is. It takes no
// room and paints nothing. It answers to its own `enabled` alone --
// what holds it being hidden or disabled does not matter -- and it hears the
// combination before any focused item does. Two enabled Shortcuts with the
// same combination are ambiguous: each press goes to the next of them, as
// activatedAmbiguously.
class Shortcut : public Item
{
public:
    struct Step
    {
        int key;
        int modifiers;
    };

    // One key sequence: its first press, and the presses that follow it --
    // "Ctrl+K, Ctrl+C" is Ctrl+K and then { Ctrl+C }. At most three follow.
    struct Combo
    {
        int               key;
        int               modifiers;
        std::vector<Step> then;
    };

    Shortcut();
    ~Shortcut() override;

    std::vector<Combo> combos;          // `sequence` and `sequences`, as dilc read them
    bool               auto_repeat = true;

    // A bound `sequence` or `sequences` -- an expression, not a literal, so
    // dilc cannot read it: its text, read while running as dilc reads a
    // literal (dil_keyseq.h), into `combos`. Text that is not a key sequence
    // (and "") adds nothing: the Shortcut then hears none of it.
    void set_sequence_text(const std::string& text);
    const std::string& sequence_text() const { return text_; }
    void set_sequence_list(const std::vector<std::string>& list);
    const std::vector<std::string>& sequence_list() const { return list_; }

    // Dil.ApplicationShortcut: heard whichever window or tree has the keys.
    // Dil.WindowShortcut, the default, only in the one holding it.
    bool               application = false;

    void (*on_activated)(void*)             = nullptr;
    void*  activated_ctx                    = nullptr;
    void (*on_activated_ambiguously)(void*) = nullptr;
    void*  ambiguous_ctx                    = nullptr;

    // Whether a press is the first step of one of the sequences.
    bool matches(int key, int modifiers) const;

    // Whether one of the sequences begins with the presses `done`; `whole` says
    // whether one is exactly them.
    bool continues(const std::vector<Step>& done, bool& whole) const;

    void paint(const Ctx&) override {}

protected:
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }

private:
    void read_texts();
    std::string              text_;
    std::vector<std::string> list_;
};

namespace focus {

// The item with active focus in the tree under `root`, or null.
Item* active(Item& root);

// Once a frame, before keys are delivered: every item that lost focus to a
// later request in its scope forgets it asked, so it does not get focus back
// when the winner gives it up -- focus is taken, not queued. Returns
// whether a key could reach anything: an item with active focus, or an
// enabled Shortcut.
bool settle(Item& root);

// Delivers a key press or release through the tree under `root`: Shortcuts,
// then the item with active focus and each item holding it -- their
// KeyNavigation and Keys, and Tab and Backtab through the tab chain.
void deliver(const Ctx& c, Item& root, const InputEvent& e);

// Alt pressed and let go with nothing between (no other key, no Ctrl, Shift
// or Meta held: AltGr is Ctrl+Alt) -- a desktop's "to the menu bar" key. The
// one listener is a MenuBar's (dil_menubar.h); null for none. Said from
// deliver() on the release, which is then delivered as usual, with the tree
// deliver() routes: what tells the frame's window from another's.
void set_alt_tap(void (*fn)(const Ctx&, Item& root));

// `key` (press, then release) offered from `from` up to and including `top`
// and no further -- to one control and what it holds, not to a list round it
// that would scroll on the same arrow. Whether the press was accepted.
bool offer_key(const Ctx& c, Item& from, const Item& top, int key);

// The item Tab (forward) or Backtab moves to from `from`: the next one in tree
// order with activeFocusOnTab that is shown and enabled, wrapping round.
Item* next_in_chain(Item& root, Item* from, bool forward);

// One Tab stop for an exclusive set -- radio buttons, the tabs of a bar, a
// navigation bar's items -- as a desktop's are: Tab leaves the set from any of
// its members and comes into it on the checked one, and the arrows walk it
// (ButtonBase). `same` says whether two stops are of one set; `checked` the
// set's checked member for one that is not it, or null. dil_checkgroup.cpp
// gives them once a set exists; without them every stop is its own (controls
// review 2026-12-25d: a bar of six tabs was six Tabs to cross).
void set_tab_sets(bool (*same)(const Item* a, const Item* b), const Item* (*checked)(const Item* member));

} // namespace focus

} // namespace dil
