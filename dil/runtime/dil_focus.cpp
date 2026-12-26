// DIL device runtime: focus, keys, KeyNavigation and Shortcut.
//
// See dil_focus.h for the model. Linked by every screen, since any item can be
// destroyed while it has focus; what a screen with no keys never calls is
// dropped with the rest.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_keyseq.h"
#include "dil/runtime/dil_screen.h"

namespace dil {

namespace focus {
bool tab_move(Item& tree, Item* from, bool forward);
}

namespace {

// Every focus request gets a number, so the latest in a scope wins.
uint32_t g_stamp = 0;

// The items asking for focus, and every Shortcut. Constructed on first use: a
// component the app holds as a global asks before this file's initialisers run.
std::vector<Item*>& wanting()
{
    static std::vector<Item*> v;
    return v;
}

std::vector<Shortcut*>& shortcuts()
{
    static std::vector<Shortcut*> v;
    return v;
}

// Which of several ambiguous Shortcuts the next press of a combination goes
// to, as the shortcut map counts it.
int g_ambiguous_key  = 0;
int g_ambiguous_mods = 0;
int g_ambiguous_next = 0;

template <class T>
void erase(std::vector<T*>& v, const T* it)
{
    for (size_t i = v.size(); i-- > 0;)
        if (v[i] == it)
            v.erase(v.begin() + (long)i);
}

Item* top_of(Item* it)
{
    while (it->parent)
        it = it->parent;
    return it;
}

// Shown and enabled, and so is everything holding it -- shown by what holds
// it, too, which a StackLayout's other pages are not, and reachable by keys
// (keys_reach()): a SwipeView page scrolled out of view or a StackView page
// under the top keeps nothing focused (review 2026-11-17).
bool can_hold(const Item* it)
{
    for (; it; it = it->parent)
        if (!it->visible || !it->enabled || (it->parent && !it->parent->keys_reach(it)))
            return false;
    return true;
}

// The scope an item asks for focus in: the nearest FocusScope holding it, or
// null for the scope that is the whole tree.
Item* scope_of(const Item* it)
{
    for (Item* p = it->parent; p; p = p->parent)
        if (p->focus_scope)
            return p;
    return nullptr;
}

// The item with focus in `scope` -- null for the tree under `top` itself.
Item* focus_in(const Item* scope, Item* top)
{
    Item* best = nullptr;
    for (Item* it : wanting())
    {
        if (scope_of(it) != scope || (!scope && top_of(it) != top))
            continue;
        if (!best || it->focus_stamp > best->focus_stamp)
            best = it;
    }
    return best;
}

void collect_tab(Item* it, std::vector<Item*>& out)
{
    // A hidden or disabled item is skipped with everything it holds.
    if (!it->laid_out() || !it->enabled)
        return;
    if (it->active_focus_on_tab)
        out.push_back(it);
    if (const std::vector<Item*>* kids = it->child_list())
        for (Item* ch : *kids)
            if (it->keys_reach(ch))
                collect_tab(ch, out);
}

enum class Nav : uint8_t { Left, Right, Up, Down, Tab, Backtab };

Item* nav_target(const KeyNavigationAttached& n, Nav d)
{
    switch (d)
    {
    case Nav::Left:    return n.left;
    case Nav::Right:   return n.right;
    case Nav::Up:      return n.up;
    case Nav::Down:    return n.down;
    case Nav::Tab:     return n.tab;
    case Nav::Backtab: return n.backtab;
    }
    return nullptr;
}

// Which way KeyNavigation on `it` reads this key, mirrored as `it` is; false
// for a key it does not read.
bool nav_direction(const Item& it, int key, Nav& d)
{
    const bool m = it.mirrored();
    switch (key)
    {
    case keys::Key_Left:    d = m ? Nav::Right : Nav::Left;  return true;
    case keys::Key_Right:   d = m ? Nav::Left : Nav::Right;  return true;
    case keys::Key_Up:      d = Nav::Up;                     return true;
    case keys::Key_Down:    d = Nav::Down;                   return true;
    case keys::Key_Tab:     d = Nav::Tab;                    return true;
    case keys::Key_Backtab: d = Nav::Backtab;                return true;
    default:                                                 return false;
    }
}

// KeyNavigation's half of a key: moves focus and accepts a press it has a
// target for, and accepts the release of such a key. The rule for a target
// that is hidden or disabled: go on to where that one's KeyNavigation points
// the same way, until something can take focus or the chain comes round.
bool navigate(Item& it, int key, bool press)
{
    Nav d;
    if (!it.keynav || !nav_direction(it, key, d))
        return false;
    Item* to = nav_target(*it.keynav, d);
    if (!to)
        return false;
    if (!press)
        return true;

    std::vector<Item*> seen;
    for (;;)
    {
        if (can_hold(to))
        {
            to->force_active_focus();
            break;
        }
        seen.push_back(to);
        Item* const next = to->keynav ? nav_target(*to->keynav, d) : nullptr;
        bool again = !next;
        for (Item* s : seen)
            again = again || s == next;
        if (again)
            break;
        to = next;
    }
    return true;
}

// Keys' half of a key.
bool keys_handle(KeysAttached& k, KeyEvent& ev, bool press)
{
    if (!k.enabled)
        return false;
    ev.accepted = false;
    if (press)
    {
        for (const KeysAttached::ForKey& fk : k.for_key)
            if (fk.key == ev.key)
            {
                ev.accepted = true;
                fk.fn(fk.ctx, ev);
                break;
            }
        if (!ev.accepted && k.on_pressed)
            k.on_pressed(k.pressed_ctx, ev);
    }
    else if (k.on_released)
    {
        k.on_released(k.released_ctx, ev);
    }
    return ev.accepted;
}

bool offer(const Ctx& c, Item& it, KeyEvent& ev, bool press, int depth);

bool tab_direction(const KeyEvent& ev, bool& forward);
Item* proxy_of(const Item* it);

// Keys' part in a key, in a fixed order (checked
// against 6.12): the items Keys.forwardTo names first, each hearing it as a
// key of its own -- its Keys, itself, its KeyNavigation, and the tab chain
// from where it stands if it is a stop -- and only then the handlers written
// here. (The handlers used to come first, so one that accepted every key kept
// the forwards from ever hearing one.) A key that comes back round to an item
// while it is forwarding passes its Keys by.
bool keys_part(const Ctx& c, Item& it, KeyEvent& ev, bool press, int depth)
{
    if (!it.keys || !it.keys->enabled || it.keys->forwarding)
        return false;
    bool accepted = false;
    it.keys->forwarding = true;
    for (size_t i = 0; it.keys && i < it.keys->forward_to.size() && !accepted; ++i)
    {
        Item* const f = it.keys->forward_to[i];
        // Shown all the way up, as isVisible() is: a target on a page
        // not shown heard every key and stepped (review 2026-11-17).
        if (!f || f == &it || !f->keys_visible())
            continue;
        // The control this is the editor of -- a TextField and its TextInput,
        // one item : only the control's Keys here, before the editor
        // types. What comes after an item's own handling, KeyNavigation and
        // the tab chain, is the control's on the key's way up from the editor
        // (deliver()); offered here, `KeyNavigation.left` on a TextField took
        // Left before the cursor could move.
        if (f->has_focus_proxy && proxy_of(f) == &it)
        {
            accepted = keys_part(c, *f, ev, press, depth + 1);
            continue;
        }
        accepted = offer(c, *f, ev, press, depth + 1);
        bool forward = true;
        if (!accepted && press && f->active_focus_on_tab && tab_direction(ev, forward))
            accepted = focus::tab_move(*top_of(f), f, forward);
    }
    if (!it.keys)
        return accepted;
    it.keys->forwarding = false;
    if (!accepted)
        accepted = keys_handle(*it.keys, ev, press);
    return accepted;
}

// A key offered to one item, in a fixed order (review
// 2026-11-11d): Keys first -- its priority is BeforeItem unless written
// otherwise -- then the item's own handling, then KeyNavigation, whose
// priority is AfterItem. So a text field with KeyNavigation.left still
// moves its cursor with Left, and focus only moves on when the field has no
// use for the key; KeyNavigation used to come before the item and took it.
// With Keys.priority: Keys.AfterItem both come after the item, the one the
// element wrote first first.
bool offer(const Ctx& c, Item& it, KeyEvent& ev, bool press, int depth)
{
    if (depth > 8)   // two items forwarding to each other
        return false;
    const bool after    = it.keys && it.keys->after_item;
    bool       accepted = false;
    if (!after)
        accepted = keys_part(c, it, ev, press, depth);
    if (!accepted)
        accepted = press ? it.key_press(c, ev) : it.key_release(c, ev);
    if (accepted)
        return true;
    const bool nav_first = it.keynav && (!after || it.keynav->before_keys);
    if (nav_first)
        accepted = navigate(it, ev.key, press);
    if (!accepted && after)
        accepted = keys_part(c, it, ev, press, depth);
    if (!accepted && !nav_first && it.keynav)
        accepted = navigate(it, ev.key, press);
    return accepted;
}

// Tab and Backtab without Ctrl or Alt, as they are taken for the tab chain.
bool tab_direction(const KeyEvent& ev, bool& forward)
{
    if (ev.modifiers & (keys::ControlModifier | keys::AltModifier))
        return false;
    if (ev.key == keys::Key_Backtab || (ev.key == keys::Key_Tab && (ev.modifiers & keys::ShiftModifier)))
    {
        forward = false;
        return true;
    }
    if (ev.key == keys::Key_Tab)
    {
        forward = true;
        return true;
    }
    return false;
}

// A sequence of several presses half pressed: what was pressed so far, where,
// and when -- it gives up on one after 1.5 s.
std::vector<Shortcut::Step> g_chord;
Item*                       g_chord_root = nullptr;
double                      g_chord_time = 0.0;
constexpr double            kChordTimeout = 1.5;

bool modifier_key(int key)
{
    return key == keys::Key_Shift || key == keys::Key_Control || key == keys::Key_Meta ||
           key == keys::Key_Alt || key == keys::Key_CapsLock;
}

bool shortcuts_take(Item& root, const KeyEvent& ev, double now)
{
    // A modifier pressed on its way to a key is no press of the sequence.
    if (modifier_key(ev.key))
        return false;

    // Not inside anything hidden, or on a page not shown: a Shortcut written
    // on one tab's page fired while another was up (review 2026-11-17).
    const auto live = [&](Shortcut* s) {
        return s->enabled && (s->application || top_of(s) == &root) && s->keys_visible();
    };

    if (!g_chord.empty() && (now - g_chord_time > kChordTimeout || g_chord_root != &root))
        g_chord.clear();
    // A held key repeating is not the next press.
    if (!g_chord.empty() && ev.auto_repeat)
        return true;

    Shortcut::Step step{ ev.key, ev.modifiers & ~keys::KeypadModifier };
    if (step.key >= 'a' && step.key <= 'z')
        step.key -= 'a' - 'A';

    // Presses so far plus this one: a whole sequence fires; the start of a
    // longer one waits for the next press.
    std::vector<Shortcut*>      hits;
    std::vector<Shortcut::Step> done;
    for (int attempt = 0; attempt < 2 && hits.empty(); ++attempt)
    {
        // The second attempt is a fresh start, for a press that did not carry
        // the sequence on.
        const bool pending = attempt == 0 && !g_chord.empty();
        if (attempt == 1 && g_chord.empty())
            break;
        if (attempt == 1)
            g_chord.clear();
        done = g_chord;
        done.push_back(step);

        bool partial = false;
        for (Shortcut* s : shortcuts())
        {
            bool whole = false;
            if (live(s) && s->continues(done, whole))
            {
                if (whole)
                    hits.push_back(s);
                else
                    partial = true;
            }
        }
        if (!hits.empty())
            break;
        if (partial)
        {
            g_chord      = done;
            g_chord_root = &root;
            g_chord_time = now;
            return true;
        }
        if (pending && ev.key == keys::Key_Escape)
        {
            g_chord.clear();
            return true;   // Escape gives a half-pressed sequence up, and goes no further
        }
    }
    g_chord.clear();
    if (hits.empty())
        return false;

    if (ev.key != g_ambiguous_key || ev.modifiers != g_ambiguous_mods)
    {
        g_ambiguous_key  = ev.key;
        g_ambiguous_mods = ev.modifiers;
        g_ambiguous_next = 0;
    }
    const size_t pick = hits.size() == 1 ? 0 : (size_t)g_ambiguous_next % hits.size();
    g_ambiguous_next  = hits.size() == 1 ? 0 : (int)((pick + 1) % hits.size());

    // A held key's repeats go nowhere when the Shortcut they would reach does
    // not want them -- and are still taken.
    Shortcut* const s = hits[pick];
    if (ev.auto_repeat && !s->auto_repeat)
        return true;
    if (hits.size() == 1)
    {
        if (s->on_activated)
            s->on_activated(s->activated_ctx);
    }
    else if (s->on_activated_ambiguously)
    {
        s->on_activated_ambiguously(s->ambiguous_ctx);
    }
    return true;
}

} // namespace

//-----------------------------------------------------------------------------
// Item
//-----------------------------------------------------------------------------

namespace {

// Item::set_focus_proxy()'s side table: the few controls that forward focus.
std::vector<std::pair<Item*, Item*>>& proxies()
{
    static std::vector<std::pair<Item*, Item*>> v;
    return v;
}

Item* proxy_of(const Item* it)
{
    for (const auto& p : proxies())
        if (p.first == it)
            return p.second;
    return nullptr;
}

} // namespace

void focus_forget(Item* it)
{
    erase(wanting(), it);
    if (it->has_focus_proxy)
    {
        std::vector<std::pair<Item*, Item*>>& v = proxies();
        for (size_t i = v.size(); i-- > 0;)
            if (v[i].first == it)
                v.erase(v.begin() + (long)i);
    }
}

void Item::set_focus_proxy(Item* proxy)
{
    std::vector<std::pair<Item*, Item*>>& v = proxies();
    for (size_t i = v.size(); i-- > 0;)
        if (v[i].first == this)
            v.erase(v.begin() + (long)i);
    has_focus_proxy = proxy && proxy != this;
    if (!has_focus_proxy)
        return;
    v.emplace_back(this, proxy);
    // `focus: true` written on the control was asked for before the control
    // named its editor (its onCompleted): the request is the editor's, at the
    // place it had among the others (review 2026-11-02g).
    if (wants_focus)
    {
        wants_focus = false;
        erase(wanting(), static_cast<const Item*>(this));
        if (!proxy->wants_focus)
        {
            proxy->wants_focus = true;
            wanting().push_back(proxy);
        }
        proxy->focus_stamp = focus_stamp;
    }
}

// See focus_arrival(): set by the tab chain once it has moved the focus, and
// forgotten by the next focus anything is given.
static int g_arrival = 0;

int focus_arrival()
{
    return g_arrival;
}

void Item::set_focus(bool on)
{
    if (on)
        g_arrival = 0;
    // A focus no pointer gave -- a handler's forceActiveFocus(), `focus: true`
    // -- shows as the keyboard's does (app::keyboard_navigation()): only what
    // a click or a tap focused goes without its ring.
    if (on && !input::in_pointer_dispatch())
        app::set_keyboard_navigation(true);
    // A control whose editor is its focus -- a TextField -- is asked through
    // it, as TextField is the editor (review 2026-11-02g).
    if (on && has_focus_proxy)
        if (Item* const to = proxy_of(this))
            if (to != this)
            {
                to->set_focus(true);
                return;
            }
    if (on)
    {
        focus_stamp = ++g_stamp;
        if (!wants_focus)
        {
            wants_focus = true;
            wanting().push_back(this);
        }
        return;
    }
    // A control whose focus goes to an item inside it gives that item's up
    // too: forceActiveFocus() handed it there, and the TextField is
    // the editor, so `focus = false` on it is the editor's (an app's
    // search bar never closed on Enter).
    if (has_focus_proxy)
        if (Item* const to = proxy_of(this))
            if (to != this)
                to->set_focus(false);
    if (!wants_focus)
        return;
    wants_focus = false;
    erase(wanting(), static_cast<const Item*>(this));
}

// `focus`: asked for, and not asked for since by anything else in the
// same scope.
bool Item::has_focus() const
{
    if (has_focus_proxy)
        if (const Item* to = proxy_of(this))
            if (to != this)
                return to->has_focus();
    if (!wants_focus)
        return false;
    Item* const self = const_cast<Item*>(this);
    return focus_in(scope_of(self), top_of(self)) == self;
}

// `activeFocus`: the item keys go to, or a FocusScope holding it.
bool Item::active_focus() const
{
    Item* const self = const_cast<Item*>(this);
    // A control whose focus goes to an item inside it -- a TextField, whose
    // editor is the TextInput it holds -- has it when that item has it, as a
    // TextField, which is the editor, does.
    if (has_focus_proxy)
        if (const Item* to = proxy_of(self))
            if (to != this)
                return to->active_focus();
    const Item* a    = focus::active(*top_of(self));
    // An item that is not shown has no active focus: `focus: true`
    // on a field in a hidden bar asks for it, and it comes when the bar shows.
    if (a && !a->keys_visible())
        return false;
    for (const Item* p = a; p; p = p->parent)
        if (p == this)
            return p == a || p->focus_scope || p->focus_within;
    return false;
}

void Item::force_active_focus()
{
    if (has_focus_proxy)
        if (Item* const to = proxy_of(this))
        {
            to->force_active_focus();
            return;
        }
    set_focus(true);
    for (Item* p = parent; p; p = p->parent)
        if (p->focus_scope)
            p->set_focus(true);
}

//-----------------------------------------------------------------------------
// Shortcut
//-----------------------------------------------------------------------------

Shortcut::Shortcut()
{
    no_layout = true;
    w_mode    = SizeMode::Affine;
    h_mode    = SizeMode::Affine;
    shortcuts().push_back(this);
}

Shortcut::~Shortcut()
{
    erase(shortcuts(), static_cast<const Shortcut*>(this));
}

// `sequence` and `sequences` are kept apart, and the Shortcut hears both, as
// A setter pair would not: each setter cleared the other's, so with both bound only the one
// written last was heard (review 2026-11-20).
void Shortcut::set_sequence_text(const std::string& text)
{
    if (text == text_)
        return;
    text_ = text;
    read_texts();
}

void Shortcut::set_sequence_list(const std::vector<std::string>& list)
{
    if (list == list_)
        return;
    list_ = list;
    read_texts();
}

void Shortcut::read_texts()
{
    combos.clear();
    auto add = [this](const std::string& t) {
        std::vector<std::pair<int, int>> presses;
        if (!keys::sequence_of(t, presses))
            return;
        Combo c{ presses[0].first, presses[0].second, {} };
        for (size_t i = 1; i < presses.size(); ++i)
            c.then.push_back({ presses[i].first, presses[i].second });
        combos.push_back(std::move(c));
    };
    if (!text_.empty())
        add(text_);
    for (const std::string& t : list_)
        add(t);
}

namespace {

// A letter is one key in either case, and nobody writes the keypad into a
// shortcut. Backtab is Shift+Tab's key.
bool same_step(int want_key, int want_mods, const Shortcut::Step& got)
{
    return want_mods == got.modifiers &&
           (want_key == got.key || (got.key == keys::Key_Backtab && want_key == keys::Key_Tab));
}

} // namespace

bool Shortcut::matches(int key, int modifiers) const
{
    if (key >= 'a' && key <= 'z')
        key -= 'a' - 'A';
    modifiers &= ~keys::KeypadModifier;
    for (const Combo& k : combos)
        if (same_step(k.key, k.modifiers, { key, modifiers }))
            return true;
    return false;
}

bool Shortcut::continues(const std::vector<Step>& done, bool& whole) const
{
    bool any = false;
    for (const Combo& k : combos)
    {
        if (done.empty() || done.size() > k.then.size() + 1 || !same_step(k.key, k.modifiers, done[0]))
            continue;
        bool same = true;
        for (size_t i = 1; i < done.size() && same; ++i)
            same = same_step(k.then[i - 1].key, k.then[i - 1].modifiers, done[i]);
        if (!same)
            continue;
        any = true;
        if (done.size() == k.then.size() + 1)
            whole = true;
    }
    return any;
}

//-----------------------------------------------------------------------------
// Routing
//-----------------------------------------------------------------------------

namespace focus {

Item* active(Item& root)
{
    Item* scope = nullptr;
    for (int depth = 0; depth < 64; ++depth)
    {
        Item* const w = focus_in(scope, &root);
        if (!w || !can_hold(w))
            return scope;
        if (!w->focus_scope)
            return w;
        scope = w;
    }
    return scope;
}

bool settle(Item& root)
{
    std::vector<Item*>& v = wanting();
    for (size_t i = v.size(); i-- > 0;)
    {
        // A handler blur() ran may have taken entries out (review 2026-11-02g).
        if (i >= v.size())
        {
            if (v.empty())
                break;
            i = v.size() - 1;
        }
        Item* const it = v[i];
        // Hidden while it held focus -- its layout, or a page of a
        // StackLayout that moved on: the focus is taken away, and an editor
        // lets its keyboard go. Hidden things are not ticked, so this is the
        // only place that would notice. Whatever tree it is in: an editor in
        // a dialog is in the popup's own, which no screen settles, and a
        // popup that closed has blurred what it held already.
        if (it->holds_focus() && !can_hold(it))
        {
            // blur() says editingFinished, whose handler may give the focus up
            // itself (`focus = false`) or ask for it elsewhere: `it` is looked
            // for again rather than erased where it was, which was another
            // scope's entry once the handler had taken it out (2026-11-02g).
            it->blur();
            it->wants_focus = false;
            erase(v, static_cast<const Item*>(it));
            continue;
        }
        if (top_of(it) != &root || focus_in(scope_of(it), &root) == it)
            continue;
        it->wants_focus = false;
        v.erase(v.begin() + (long)i);
    }

    if (active(root) || overlay::key_root())
        return true;
    for (Shortcut* s : shortcuts())
        if (s->enabled && (s->application || top_of(s) == &root))
            return true;
    return false;
}

namespace {

// Whether `a` comes before `b` in tree order; what holds `b` comes before it.
bool before_in_tree(Item* a, Item* b)
{
    std::vector<Item*> pa, pb;
    for (Item* it = a; it; it = it->parent)
        pa.push_back(it);
    for (Item* it = b; it; it = it->parent)
        pb.push_back(it);
    if (pa.empty() || pb.empty() || pa.back() != pb.back())
        return false;
    size_t ia = pa.size(), ib = pb.size();   // from the top down
    while (ia > 0 && ib > 0 && pa[ia - 1] == pb[ib - 1])
    {
        --ia;
        --ib;
    }
    if (ia == 0 || ib == 0)
        return ia == 0 && ib != 0;   // a holds b
    Item* const at = pa[ia];         // where the two part
    if (const std::vector<Item*>* kids = at->child_list())
        for (Item* ch : *kids)
        {
            if (ch == pa[ia - 1])
                return true;
            if (ch == pb[ib - 1])
                return false;
        }
    return false;
}

bool holds(const Item* a, const Item* b)
{
    for (const Item* p = b ? b->parent : nullptr; p; p = p->parent)
        if (p == a)
            return true;
    return false;
}

}

Item* next_in_chain(Item& root, Item* from, bool forward)
{
    std::vector<Item*> chain;
    collect_tab(&root, chain);
    if (chain.empty())
        return nullptr;
    const size_t n = chain.size();

    // Where `from` stands: a stop of the chain, or -- one that is no stop, a
    // key forwarded to something disabled, say -- between the stops before it
    // in the tree and those after, walking on from wherever it starts.
    // From nowhere (the top, the window) the chain starts at its ends.
    size_t at = n;
    for (size_t i = 0; i < n; ++i)
        if (chain[i] == from)
            at = i;
    size_t steps = n - 1;
    if (at == n)
    {
        if (!from || from == &root || top_of(from) != &root)
            return forward ? chain.front() : chain.back();
        size_t before = 0;
        for (Item* stop : chain)
            before += before_in_tree(stop, from) ? 1 : 0;
        if (forward)
            return chain[before % n];
        at    = before;   // going back from just after the stops before it
        steps = n;
    }
    else if (forward)
    {
        return chain[(at + 1) % n];
    }
    // Backwards, a FocusScope that is a stop itself, holds `from` and has the
    // focus now is passed over
    // (nextPrevItemInTabFocusChain): forcing focus on it hands it straight
    // back to what it holds, so Shift+Tab from the first stop inside such a
    // scope never left it.
    for (size_t step = 1; step <= steps; ++step)
    {
        Item* const to = chain[(at + n * 2 - step) % n];
        if (!(to->focus_scope && to->active_focus() && holds(to, from)))
            return to;
    }
    return nullptr;
}

// One step along the tab chain from `from`: false when there is nowhere to go.
namespace {
bool        (*g_set_same)(const Item*, const Item*) = nullptr;
const Item* (*g_set_checked)(const Item*)           = nullptr;
}

void set_tab_sets(bool (*same)(const Item* a, const Item* b), const Item* (*checked)(const Item* member))
{
    g_set_same    = same;
    g_set_checked = checked;
}

bool tab_move(Item& tree, Item* from, bool forward)
{
    Item* to = next_in_chain(tree, from, forward);
    if (g_set_same && g_set_checked)
    {
        // Out of the set `from` is one of...
        for (int i = 0; i < 256 && to && from && to != from && g_set_same(from, to); ++i)
            to = next_in_chain(tree, to, forward);
        // ...and into another on its checked member, when that is a stop.
        if (to && to != from)
            if (const Item* const on = g_set_checked(to))
            {
                Item* at = to;
                for (int i = 0; i < 256 && at && at != on; ++i)
                {
                    at = next_in_chain(tree, at, forward);
                    if (at == to || (at && at != on && !g_set_same(to, at)))
                        at = nullptr;
                }
                if (at)
                    to = at;
            }
    }
    if (!to || to == from)
        return false;
    to->force_active_focus();
    g_arrival = forward ? 1 : -1;
    return true;
}

bool offer_key(const Ctx& c, Item& from, const Item& top, int key)
{
    bool accepted = false;
    for (int half = 0; half < 2; ++half)
    {
        KeyEvent ev;
        ev.key = key;
        bool taken = false;
        for (Item* it = &from; it && !taken; it = it->parent)
        {
            taken = offer(c, *it, ev, half == 0, 0);
            if (it == &top)
                break;
        }
        if (half == 0)
            accepted = taken;
    }
    return accepted;
}

namespace {
void (*g_alt_tap)(const Ctx&, Item&) = nullptr;
}

void set_alt_tap(void (*fn)(const Ctx&, Item&)) { g_alt_tap = fn; }

void deliver(const Ctx& c, Item& root, const InputEvent& e)
{
    const bool press = e.kind == InputKind::KeyPress;

    // A bare Alt tap (set_alt_tap): Alt down on its own, then up, with no
    // other key between. Its own auto-repeat keeps the tap alive.
    static bool alt_clean = false;
    {
        const int others = keys::ControlModifier | keys::ShiftModifier | keys::MetaModifier;
        if (press)
        {
            if (e.key != keys::Key_Alt)
                alt_clean = false;
            else if (!e.auto_repeat)
                alt_clean = (e.modifiers & others) == 0;
        }
        else if (e.key == keys::Key_Alt)
        {
            const bool tap = alt_clean && (e.modifiers & others) == 0;
            alt_clean = false;
            if (tap && g_alt_tap)
                g_alt_tap(c, root);
        }
    }

    // Back and Escape close what is open above the screen -- a combo
    // box's list, a row swiped aside -- before anything in the tree hears
    // them, and the key goes no further, as closePolicy does. (A page stack
    // pops after the tree: take_back_key_late() below.) The
    // release that follows is taken as well: Android acts on that half, so
    // handing it back would close the popup and leave the app.
    static bool took_back = false;
    if (e.key == keys::Key_Back || e.key == keys::Key_Escape)
    {
        if (press)
            took_back = overlay::take_back_key(c);
        if (took_back)
        {
            if (!press)
                took_back = false;
            input::note_key(e, true, c.session);
            return;
        }
    }

    KeyEvent ev;
    ev.key         = e.key;
    ev.modifiers   = e.modifiers;
    ev.text        = e.text;
    ev.auto_repeat = e.auto_repeat;

    // A frame of a Window's own window routes nothing of the screen's: its
    // keys belong to what the Window holds, and so do its Shortcuts, 
    // WindowShortcut has them.
    Item* const window = overlay::window_root(c);
    Item&       base   = window ? *window : root;

    // A field being typed in inside a dialog is in the tree of the dialog, not
    // the screen's: the keys go there, Tab included. Only a layer whose keys
    // arrive in this frame's window is asked.
    Item* const held = overlay::key_root(c);
    Item&       tree = held ? *held : base;
    Item* const target = active(tree);

    // An editor with focus takes its typing and editing keys before any
    // Shortcut hears them: ShortcutOverride. So does an item whose Keys
    // accepts onShortcutOverride; it is asked up the chain, as the editor is.
    bool overridden = false;
    for (Item* it = target; press && it && !overridden; it = it->parent)
    {
        overridden = it->overrides_shortcut(ev);
        if (!overridden && it->keys && it->keys->enabled && it->keys->on_override)
        {
            ev.accepted = false;
            it->keys->on_override(it->keys->override_ctx, ev);
            overridden  = ev.accepted;
        }
    }
    ev.accepted = false;
    if (press && !overridden && shortcuts_take(base, ev, c.time))
    {
        // (Back's release goes with a press that was taken, as below)
        if (e.key == keys::Key_Back || e.key == keys::Key_Escape)
            took_back = true;
        input::note_key(e, true, c.session);
        return;
    }

    bool       forward = true;
    const bool tabbing = press && tab_direction(ev, forward);

    bool accepted = false;

    // What holds the item with focus may take a key before that item does: a
    // table's Return and Escape, while a cell's editor has focus.
    for (Item* it = target; press && it && !accepted; it = it->parent)
        accepted = it->pre_key(c, ev);

    // A control whose focus is its editor -- a TextField -- is, that
    // editor, so its Keys hear a key once, before the editor types it: the
    // editor's `Keys.forwardTo: [control]` (text_field.dil) offers it to them
    // first. On the way up from the editor the control is then itself and its
    // KeyNavigation, which comes after the item: its Keys heard the
    // key already, and a key the editor left (Up, Return) ran
    // `Keys.onPressed` twice (review 2026-11-02g).
    Item* proxied = nullptr;
    for (Item* p = target ? target->parent : nullptr; p && !proxied; p = p->parent)
        if (p->has_focus_proxy && proxy_of(p) == target && target->keys && target->keys->enabled)
            for (const Item* f : target->keys->forward_to)
                if (f == p)
                    proxied = p;

    for (Item* it = target; it && !accepted; it = it->parent)
    {
        // Keys, KeyNavigation, Keys.forwardTo and the item's own handling, in
        // the order Keys.priority gives.
        if (it == proxied)
        {
            accepted = press ? it->key_press(c, ev) : it->key_release(c, ev);
            if (!accepted)
                accepted = navigate(*it, ev.key, press);
        }
        else
            accepted = offer(c, *it, ev, press, 0);

        // An item in the tab chain moves focus along it before anything
        // holding it hears the key.
        if (!accepted && tabbing && it->active_focus_on_tab)
            accepted = tab_move(tree, it, forward);
    }

    // ...and so does the top, the window, when nothing on the way did.
    if (!accepted && tabbing)
        accepted = tab_move(tree, nullptr, forward);

    // The screen's own onBackPressed is the last stop before the system
    // gets the key back -- after the layers above (handled at the top of this
    // function) and after everything in the tree has declined it. Its release
    // is taken with it, through the same `took_back` the overlay chain uses:
    // Android acts on the release, so handing that half back would run the
    // handler and leave the app.
    if (press && (e.key == keys::Key_Back || e.key == keys::Key_Escape))
    {
        // Taken in the tree: its release is taken too. Otherwise the page
        // stacks, then the screen.
        if (accepted)
            took_back = true;
        else
        {
            took_back = overlay::take_back_key_late(c) || overlay::take_screen_back(c, root);
            accepted  = took_back;
        }
    }

    input::note_key(e, accepted, c.session);
}

} // namespace focus

} // namespace dil
