// A declared MenuBar, as a host with a menu bar of its own shows it.
//
// The Mac puts an app's menus in the screen's menu bar, not in its window. So MenuBar, MenuBarItem, MenuItem and
// MenuSeparator (dil/controls/common) join this registry when they are made and leave it when they go; a host
// that set_native(true) reads model() -- the bar's names, each with its items, their text, enabled, checkable,
// checked and submenus -- builds its own menus from it, and calls trigger() when one is chosen. The MenuBar then
// draws nothing in the window (it reads native()). Every other host leaves native() false and nothing changes.
//
// Only items inside a MenuBarItem belong to the bar: a Menu opened from a button is the screen's own.
#pragma once

#include <stdint.h>

#include <algorithm>
#include <string>
#include <vector>

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_focus.h"
#include "dil/runtime/dil_input.h"

namespace dil {
namespace menubar {

// A Menu is drawn as an overlay, its root parented to nothing: it joins with the item it opens from (dilc's
// Component::dil_overlay_parent_), so the walk up from a MenuItem crosses to the MenuBarItem.
enum class Kind : uint8_t { Bar, BarItem, Item, Separator, Menu };

// What the registry asks of a control; any may be null (a bar's text is unused, a separator has none).
struct Hooks
{
    std::string (*text)(void* self)      = nullptr;
    bool        (*checkable)(void* self) = nullptr;
    bool        (*checked)(void* self)   = nullptr;
    bool        (*submenu)(void* self)   = nullptr;   // a MenuItem that opens a nested Menu
    void        (*trigger)(void* self)   = nullptr;   // picked: a MenuItem's triggered (and toggled)

    // A Menu's, for the bar in the window (below): open it -- its first row
    // highlighted when `first_row`, as a desktop menu opened from the keyboard
    // -- close it, and whether it is open.
    void        (*open)(void* self, const Ctx& c, bool first_row) = nullptr;
    void        (*close)(void* self, const Ctx& c)                = nullptr;
    bool        (*is_open)(void* self)                            = nullptr;

    // A MenuBarItem's: give it the keyboard, and whether it has it.
    void        (*focus)(void* self)     = nullptr;
    bool        (*has_focus)(void* self) = nullptr;
    // ...and that its Menu has opened or closed, for its look.
    void        (*menu_shown)(void* self, bool open) = nullptr;
};

// join() / leave(): below.

// The host shows the bar natively; MenuBar hides itself.
// set_native() / native(): below.

struct Node
{
    std::string       title;
    bool              enabled = true;
    bool              checkable = false, checked = false;
    bool              separator = false;
    void*             self = nullptr;
    std::vector<Node> children;
};

// The bar's menus (one Node per MenuBarItem, its items as children), read now. False when no MenuBar exists.
// model(): below.

// The item `self` was picked in the host's menu: its triggered(), as a click on it in the window would.
// trigger(): below.

// Moves whenever a control joins or leaves: a host rebuilds when it moved or the model reads differently.
// version(): below.

//-----------------------------------------------------------------------------
// The registry (header-only)
//-----------------------------------------------------------------------------


namespace detail {

struct Entry
{
    Kind        kind;
    void*       self;
    Item*       root;
    Hooks       hooks;
    const Item* opener;   // a Menu's: what it opens from
};

// Inline variables at namespace scope: header-only, so every build that compiles the menu controls links it
// (the test programs list their runtime sources by hand), and no lazy statics (-fno-threadsafe-statics).
inline std::vector<Entry> g_entries;
inline bool               g_native  = false;
inline uint32_t           g_version = 0;

// The item above `it`: its parent, or for a Menu's root, the item the Menu opens from.
inline const Item* up(const Item* it)
{
    if (!it)
        return nullptr;
    if (it->parent)
        return it->parent;
    for (const Entry& e : g_entries)
        if (e.kind == Kind::Menu && e.root == it)
            return e.opener;
    return nullptr;
}

inline bool under(const Item* it, const Item* ancestor)
{
    for (const Item* p = up(it); p; p = up(p))
        if (p == ancestor)
            return true;
    return false;
}

// The nearest of `owners` (BarItems and submenu Items) above `it`, or -1.
inline int owner_of(const Entry& e, const std::vector<int>& owners)
{
    int best = -1;
    for (int o : owners)
    {
        const Entry& c = g_entries[(size_t)o];
        if (c.self == e.self || !under(e.root, c.root))
            continue;
        // A nearer owner is under the one found before.
        if (best < 0 || under(c.root, g_entries[(size_t)best].root))
            best = o;
    }
    return best;
}

inline void fill(int owner, const std::vector<int>& owners, Node& out)
{
    for (size_t i = 0; i < g_entries.size(); ++i)
    {
        const Entry& e = g_entries[i];
        if ((e.kind != Kind::Item && e.kind != Kind::Separator) || owner_of(e, owners) != owner)
            continue;
        Node n;
        n.self = e.self;
        if (e.kind == Kind::Separator)
            n.separator = true;
        else
        {
            n.title     = e.hooks.text ? e.hooks.text(e.self) : std::string();
            n.enabled   = e.root ? e.root->effective_enabled() : true;
            n.checkable = e.hooks.checkable && e.hooks.checkable(e.self);
            n.checked   = n.checkable && e.hooks.checked && e.hooks.checked(e.self);
            if (e.hooks.submenu && e.hooks.submenu(e.self))
                fill((int)i, owners, n);
        }
        if (e.root && !e.root->visible && !n.separator)
            continue;
        out.children.push_back(std::move(n));
    }
}

} // namespace detail

inline void join(Kind kind, void* self, Item* root, const Hooks& hooks, const Item* opener = nullptr)
{
    for (detail::Entry& e : detail::g_entries)
        if (e.self == self)
        {
            e.kind   = kind;
            e.root   = root;
            e.hooks  = hooks;
            e.opener = opener;
            return;
        }
    detail::g_entries.push_back({ kind, self, root, hooks, opener });
    ++detail::g_version;
}

inline void leave(void* self)
{
    const size_t n = detail::g_entries.size();
    detail::g_entries.erase(std::remove_if(detail::g_entries.begin(), detail::g_entries.end(), [self](const detail::Entry& e) { return e.self == self; }),
                    detail::g_entries.end());
    if (detail::g_entries.size() != n)
        ++detail::g_version;
}

inline void set_native(bool on) { detail::g_native = on; }
inline bool native() { return detail::g_native; }

inline bool model(std::vector<Node>& out)
{
    out.clear();
    bool bar = false;
    std::vector<int> owners;
    for (size_t i = 0; i < detail::g_entries.size(); ++i)
    {
        const detail::Entry& e = detail::g_entries[i];
        bar = bar || e.kind == Kind::Bar;
        if (e.kind == Kind::BarItem || (e.kind == Kind::Item && e.hooks.submenu && e.hooks.submenu(e.self)))
            owners.push_back((int)i);
    }
    if (!bar)
        return false;
    for (size_t i = 0; i < detail::g_entries.size(); ++i)
    {
        const detail::Entry& e = detail::g_entries[i];
        if (e.kind != Kind::BarItem)
            continue;
        Node n;
        n.self    = e.self;
        n.title   = e.hooks.text ? e.hooks.text(e.self) : std::string();
        n.enabled = e.root ? e.root->effective_enabled() : true;
        detail::fill((int)i, owners, n);
        out.push_back(std::move(n));
    }
    return true;
}

inline void trigger(void* self)
{
    for (const detail::Entry& e : detail::g_entries)
        if (e.self == self && e.hooks.trigger)
        {
            e.hooks.trigger(e.self);
            return;
        }
}

inline uint32_t version() { return detail::g_version; }

//-----------------------------------------------------------------------------
// The bar in the window: what a desktop menu bar does between its menus
//-----------------------------------------------------------------------------
//
// A MenuBarItem opens the Menu written inside it when clicked; while one of a
// bar's menus is open, the pointer resting on another item opens that one
// instead, and Left and Right (on a row with no submenu) go to the menu beside
// it, round the ends. Alt tapped alone, or F10, puts the keyboard on the bar's
// first item -- Left and Right move along the bar, Down, Return and Space open
// that item's menu, Escape or Alt again give the keyboard back to what had it.

namespace detail {

inline int index_of(void* self)
{
    for (size_t i = 0; i < g_entries.size(); ++i)
        if (g_entries[i].self == self)
            return (int)i;
    return -1;
}

// The Bar a BarItem is in, or -1.
inline int bar_of(int item)
{
    if (item < 0)
        return -1;
    for (size_t i = 0; i < g_entries.size(); ++i)
        if (g_entries[i].kind == Kind::Bar && g_entries[i].root &&
            under(g_entries[(size_t)item].root, g_entries[i].root))
            return (int)i;
    return -1;
}

// A bar's items in the order they are drawn, left to right.
inline void items_of(int bar, std::vector<int>& out)
{
    out.clear();
    for (size_t i = 0; i < g_entries.size(); ++i)
        if (g_entries[i].kind == Kind::BarItem && bar_of((int)i) == bar)
            out.push_back((int)i);
    std::stable_sort(out.begin(), out.end(), [](int a, int b) {
        const Item* ra = g_entries[(size_t)a].root;
        const Item* rb = g_entries[(size_t)b].root;
        return (ra ? ra->frame.x : 0.0f) < (rb ? rb->frame.x : 0.0f);
    });
}

// The Menu written inside a BarItem (its first, in a submenu's absence), or -1.
inline int menu_of(int item)
{
    if (item < 0 || !g_entries[(size_t)item].root)
        return -1;
    const Item* r = g_entries[(size_t)item].root;
    for (size_t i = 0; i < g_entries.size(); ++i)
    {
        const Entry& e = g_entries[i];
        if (e.kind != Kind::Menu || !e.opener || !e.hooks.open || !(e.opener == r || under(e.opener, r)))
            continue;
        // Not a submenu: one opened from a row of another Menu is under that
        // menu too, and the walk up crosses it to this same item.
        bool nested = false;
        for (const Entry& f : g_entries)
            if (&f != &e && f.kind == Kind::Menu && f.root &&
                (e.opener == f.root || under(e.opener, f.root)))
                nested = true;
        if (!nested)
            return (int)i;
    }
    return -1;
}

// The BarItem whose Menu this is, or -1.
inline int item_of_menu(int menu)
{
    for (size_t i = 0; i < g_entries.size(); ++i)
        if (g_entries[i].kind == Kind::BarItem && menu_of((int)i) == menu)
            return (int)i;
    return -1;
}

inline bool menu_open(int menu)
{
    return menu >= 0 && g_entries[(size_t)menu].hooks.is_open &&
           g_entries[(size_t)menu].hooks.is_open(g_entries[(size_t)menu].self);
}

inline bool usable(int item)
{
    const Item* r = item >= 0 ? g_entries[(size_t)item].root : nullptr;
    return r && r->effective_visible() && r->effective_enabled();
}

// The neighbour `dir` (+1 right, -1 left) of `item` along its bar that can
// be used, round the ends; `item` itself when it is the only one.
inline int beside(int item, int dir)
{
    std::vector<int> row;
    items_of(bar_of(item), row);
    const int n = (int)row.size();
    int at = -1;
    for (int i = 0; i < n; ++i)
        if (row[(size_t)i] == item)
            at = i;
    if (at < 0)
        return -1;
    for (int k = 1; k <= n; ++k)
    {
        const int j = row[(size_t)(((at + dir * k) % n + n) % n)];
        if (usable(j))
            return j;
    }
    return -1;
}

// Keyboard on the bar (Alt / F10): what had the keyboard before, given back
// when it ends -- if it is still in the tree it was taken from.
inline Item* g_prev_focus = nullptr;
inline Item* g_prev_top   = nullptr;
inline bool  g_keys_on    = false;

inline Item* top_of(Item* it)
{
    while (it && it->parent)
        it = it->parent;
    return it;
}

inline bool contains(const Item* tree, const Item* it)
{
    if (!tree)
        return false;
    if (tree == it)
        return true;
    if (const std::vector<Item*>* k = tree->child_list())
        for (const Item* ch : *k)
            if (contains(ch, it))
                return true;
    return false;
}

} // namespace detail

// Clicked: its Menu opens under it (unless it is open already), and any other
// menu of the same bar closes. Whether it has a menu.
inline bool open_item(void* item_self, const Ctx& c, bool first_row)
{
    using namespace detail;
    const int item = index_of(item_self);
    const int menu = menu_of(item);
    if (menu < 0)
        return false;
    std::vector<int> row;
    items_of(bar_of(item), row);
    for (int o : row)
    {
        const int m = menu_of(o);
        if (o != item && menu_open(m) && g_entries[(size_t)m].hooks.close)
            g_entries[(size_t)m].hooks.close(g_entries[(size_t)m].self, c);
    }
    if (!menu_open(menu))
        g_entries[(size_t)menu].hooks.open(g_entries[(size_t)menu].self, c, first_row);
    return true;
}

// The pointer came onto `item_self`: while another menu of its bar is open,
// this item's opens in its place (a desktop menu bar's hover).
inline void hovered(void* item_self, const Ctx& c)
{
    using namespace detail;
    const int item = index_of(item_self);
    if (item < 0 || !usable(item) || menu_open(menu_of(item)))
        return;
    std::vector<int> row;
    items_of(bar_of(item), row);
    for (int o : row)
        if (o != item && menu_open(menu_of(o)))
        {
            open_item(item_self, c, false);
            return;
        }
}

// Left or Right in an open Menu that left the key alone: when the menu is a
// bar's, the menu beside it opens instead, its first row highlighted.
// `dir` is on screen: +1 the menu to the right. Whether it moved.
inline bool step_menu(void* menu_self, int dir, const Ctx& c)
{
    using namespace detail;
    const int menu = index_of(menu_self);
    const int item = item_of_menu(menu);
    if (item < 0)
        return false;
    const int next = beside(item, dir);
    if (next < 0 || next == item || menu_of(next) < 0)
        return false;
    open_item(g_entries[(size_t)next].self, c, true);
    return true;
}

// Left or Right on a bar item that has the keyboard: the one beside it takes it.
inline void step_focus(void* item_self, int dir)
{
    using namespace detail;
    const int next = beside(index_of(item_self), dir);
    if (next >= 0 && g_entries[(size_t)next].hooks.focus)
        g_entries[(size_t)next].hooks.focus(g_entries[(size_t)next].self);
}

// The keyboard leaves the bar: back to what had it, when that is still there.
inline void leave_keys()
{
    using namespace detail;
    if (!g_keys_on)
        return;
    g_keys_on = false;
    Item* prev = g_prev_focus;
    Item* top  = g_prev_top;
    g_prev_focus = g_prev_top = nullptr;
    if (prev && contains(top, prev) && prev->effective_visible() && prev->effective_enabled())
        prev->force_active_focus();
}

// Whether the keyboard is on a bar (an item of one has it, or one of its
// menus is open from it).
inline bool keys_on() { return detail::g_keys_on; }

// A Menu opened or closed: when it is a bar's, its item is told, and stays lit
// while the menu is up (review 2026-12-22: nothing showed whose menu it was
// once the pointer had moved into it).
inline void menu_shown(void* menu_self, bool open)
{
    using namespace detail;
    const int item = item_of_menu(index_of(menu_self));
    if (item >= 0 && g_entries[(size_t)item].hooks.menu_shown)
        g_entries[(size_t)item].hooks.menu_shown(g_entries[(size_t)item].self, open);
}

// A bar's Menu closed: from the keyboard's bar mode, that ends it -- unless
// another menu of the bar is open by now (Left/Right, or the pointer, moved
// to it: its handler may run after the next menu opened).
inline void menu_closed(void* menu_self)
{
    using namespace detail;
    const int item = item_of_menu(index_of(menu_self));
    if (!g_keys_on || item < 0)
        return;
    std::vector<int> row;
    items_of(bar_of(item), row);
    for (int o : row)
        if (menu_open(menu_of(o)))
            return;
    leave_keys();
}

// Alt tapped, or F10: the keyboard goes to the first item that can be used of
// the first bar in the window the key came to -- or, already there, back to
// what had it. `root` is the tree that frame routes: a bar in another window
// (a Window of the app's own, or the main window seen from one) is not this
// key's (review 2026-11-22e: Alt in a second window focused the main bar).
inline void toggle_keys(const Ctx& c, Item& root)
{
    using namespace detail;
    if (g_native)
        return;
    if (g_keys_on)
    {
        for (const Entry& e : g_entries)
            if (e.kind == Kind::BarItem && e.hooks.has_focus && e.hooks.has_focus(e.self))
            {
                leave_keys();
                return;
            }
        // The keyboard has wandered off (a click elsewhere): start again.
        g_keys_on = false;
    }
    for (size_t b = 0; b < g_entries.size(); ++b)
    {
        if (g_entries[b].kind != Kind::Bar || !g_entries[b].root || !g_entries[b].root->effective_visible() ||
            !overlay::in_frame(c, root, g_entries[b].root, true))
            continue;
        std::vector<int> row;
        items_of((int)b, row);
        for (int it : row)
            if (usable(it) && g_entries[(size_t)it].hooks.focus)
            {
                Item* top    = top_of(g_entries[(size_t)it].root);
                g_prev_top   = top;
                g_prev_focus = top ? focus::active(*top) : nullptr;
                g_keys_on    = true;
                g_entries[(size_t)it].hooks.focus(g_entries[(size_t)it].self);
                return;
            }
    }
}

// A bar in the window listens for the Alt tap (F10 is a Shortcut it holds).
inline void listen_for_alt()
{
    focus::set_alt_tap(&toggle_keys);
}

} // namespace menubar
} // namespace dil
