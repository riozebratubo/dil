// DIL - the navigation containers' bookkeeping. See dil_nav.h.
//
// Flat vectors keyed by the control's own address, as dil_checkgroup.cpp is:
// a screen has a handful of these, nothing is allocated per frame, and a
// control may say the same thing twice without it counting twice.

#include "dil/runtime/dil_nav.h"

#include "dil/runtime/dil_animation.h"
#include "dil/runtime/dil_easing.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_screen.h"

#include <algorithm>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace dil {

namespace {

// ---- the pages of a StackView ----------------------------------------------

struct StackEntry
{
    void*     owner = nullptr;
    PageStack stack;

    // How this view pops itself when the back key reaches it. Takes the
    // frame context, unlike the generic overlay back-key list, because
    // popping is a transition and not just a change to the list here.
    bool    (*pop)(void*, const Ctx&) = nullptr;

    // What the view runs when another view took one of its pages: it reads
    // its depth again and places what is left.
    void    (*changed)(void*) = nullptr;
};

// Each entry on the heap, so a reference to one outlives the list growing: an
// operation below holds its stack's entry across fire(), whose page hooks run
// the app's handlers -- and a handler that touched a StackView with no entry
// yet pushed one, which moved every entry of a plain vector and left the
// operation writing into freed memory (review 2026-11-05c). A StackView that
// goes away while hooks run is emptied, not freed, until they have (stack_drop).
std::vector<std::unique_ptr<StackEntry>>& stacks()
{
    static std::vector<std::unique_ptr<StackEntry>> v;
    return v;
}

// How deep fire() is: an entry dropped meanwhile waits for it to end.
int g_firing = 0;

void purge_dropped()
{
    if (g_firing > 0)
        return;
    std::vector<std::unique_ptr<StackEntry>>& v = stacks();
    v.erase(std::remove_if(v.begin(), v.end(), [](const std::unique_ptr<StackEntry>& e) { return !e->owner; }),
            v.end());
}

// The children of a container that take part in the layout, in order: a popup
// or a timer written inside a page is not one of them.
void kids_of(Item& box, std::vector<Item*>& out)
{
    out.clear();
    if (const std::vector<Item*>* k = box.child_list())
        for (Item* it : *k)
            if (it && !it->no_layout)
                out.push_back(it);
}

// As big as the box, on both axes: what a container that shows one child at a
// time gives that child, whatever the child says for itself.
void fill_box(Item& it)
{
    it.w_mode = SizeMode::Fill;
    it.h_mode = SizeMode::Fill;
    it.w_frac = 0.0f;
    it.w_off  = 0.0f;
    it.h_frac = 0.0f;
    it.h_off  = 0.0f;
    relayout(&it);
}

// ---- tabs ------------------------------------------------------------------

struct TabButtonEntry
{
    void*       self = nullptr;
    const Item* item = nullptr;
    void      (*set_checked)(void*, bool) = nullptr;
    // What its bar says about itself (tab_bar_set_flag): a NavigationItem
    // hears whether it stands in a bar or a rail.
    void      (*set_flag)(void*, int) = nullptr;
};

struct TabBarEntry
{
    void*       self = nullptr;
    const Item* row  = nullptr;
    void      (*set_current)(void*, int) = nullptr;
    int         current = -1;
    int         flag    = 0;
};

// A registry's entry by its owner, kept beside the entries: where each is.
// Joining and leaving looked through all of them, the square of their number
// to build a long menu and to take it down.
template <class Entry>
struct BySelf
{
    std::vector<Entry>                 v;
    std::unordered_map<void*, size_t>  at;

    Entry* find(void* self)
    {
        const auto it = at.find(self);
        return it == at.end() ? nullptr : &v[it->second];
    }
    void add(const Entry& e)
    {
        at[e.self] = v.size();
        v.push_back(e);
    }
    // The last one takes the place of the one that goes.
    void remove(void* self)
    {
        const auto it = at.find(self);
        if (it == at.end())
            return;
        const size_t i = it->second;
        at.erase(it);
        if (i + 1 != v.size())
        {
            v[i]          = v.back();
            at[v[i].self] = i;
        }
        v.pop_back();
    }
};

BySelf<TabButtonEntry>& tab_button_set()
{
    static BySelf<TabButtonEntry> s;
    return s;
}

std::vector<TabButtonEntry>& tab_buttons()
{
    return tab_button_set().v;
}

std::vector<TabBarEntry>& tab_bars()
{
    static std::vector<TabBarEntry> v;
    return v;
}

TabBarEntry* bar_of_button(const TabButtonEntry& b)
{
    if (!b.item || !b.item->parent)
        return nullptr;
    for (TabBarEntry& bar : tab_bars())
        if (bar.row == b.item->parent)
            return &bar;
    return nullptr;
}

// Where a button is among its row's children, counting only the ones that take
// part in the layout, or -1.
int index_in_row(const Item& row, const Item* item)
{
    int i = 0;
    if (const std::vector<Item*>* k = row.child_list())
        for (const Item* it : *k)
        {
            if (!it || it->no_layout)
                continue;
            if (it == item)
                return i;
            ++i;
        }
    return -1;
}

// Every layout child's place in its row, from one walk of it. A menu telling
// its rows which is highlighted, or a bar its tabs which is current, asked
// index_in_row() for each of them -- the row walked once per child, the
// square of its length at every arrow key (review 2026-11-13e).
std::unordered_map<const Item*, int> places_in_row(const Item& row)
{
    std::unordered_map<const Item*, int> at;
    int                                  i = 0;
    if (const std::vector<Item*>* k = row.child_list())
    {
        at.reserve(k->size());
        for (const Item* it : *k)
            if (it && !it->no_layout)
                at.emplace(it, i++);
    }
    return at;
}

int count_in_row(const Item& row)
{
    int n = 0;
    if (const std::vector<Item*>* k = row.child_list())
        for (const Item* it : *k)
            if (it && !it->no_layout)
                ++n;
    return n;
}

// ---- the rows of a Menu ------------------------------------------------------

struct MenuItemEntry
{
    void*       self = nullptr;
    const Item* item = nullptr;
    void      (*set_highlighted)(void*, bool) = nullptr;
    void      (*click)(void*, const Ctx&) = nullptr;
    bool      (*submenu)(void*) = nullptr;
    std::string (*text)(void*) = nullptr;
    // The row the menu's currentIndex names (menu_current): a row that goes
    // while it is takes the highlight with it (menu_item_leave).
    bool        lit = false;
    // menu_item_icon(): whether it draws an icon, and how it is told that
    // some row of its menu does.
    bool        has_icon = false;
    void      (*set_column)(void*, bool) = nullptr;
};

struct MenuEntry
{
    void*       self   = nullptr;
    const Item* column = nullptr;
    void      (*set_current)(void*, int) = nullptr;
    void      (*reopen)(void*, int, const Ctx&) = nullptr;
    // Whether it cascades its submenus (Menu.cascade), and the pointer
    // coming to rest on row `index` (menu_item_hovered).
    bool      (*cascades)(void*) = nullptr;
    void      (*hovered)(void*, int) = nullptr;
};

bool g_menu_key_opening = false;
// The menu whose row the pointer last came to rest on, anywhere: a menu
// whose hover delay runs out with the pointer gone on into one of its
// submenus does nothing (menu_hover_settle).
void* g_menu_hover_last = nullptr;

BySelf<MenuItemEntry>& menu_item_set()
{
    static BySelf<MenuItemEntry> s;
    return s;
}

std::vector<MenuItemEntry>& menu_items()
{
    return menu_item_set().v;
}

std::vector<MenuEntry>& menus()
{
    static std::vector<MenuEntry> v;
    return v;
}

MenuEntry* menu_of_item(const MenuItemEntry& e)
{
    if (!e.item || !e.item->parent)
        return nullptr;
    for (MenuEntry& m : menus())
        if (m.column == e.item->parent)
            return &m;
    return nullptr;
}

// A row the arrows may land on is a registered MenuItem (a separator is not),
// shown and willing: menu_step() asks.

// ---- the panes of a SplitView ----------------------------------------------

struct SplitEntry
{
    void*              owner = nullptr;
    std::vector<float> size;    // px along the axis, one per pane
    bool               ready = false;

    // The handle being dragged, the pane on its other side (the next SHOWN
    // one, which a hidden pane between is not), and the two panes' sizes when
    // it was grabbed: what a drag's distance is measured from, so it can be
    // applied fresh each move rather than piled on top of what the last move
    // already did.
    int                grab_i = -1;
    int                grab_j = -1;
    float              grab_a = 0.0f;
    float              grab_b = 0.0f;

    // What each pane asked for the last time the panes were placed -- its
    // preferred size, least, most and whether it fills -- so a screen that
    // writes one of them (a rail widened by a button, say) is noticed.
    std::vector<float> asked;

    // The box the panes are placed in and how the control places them again:
    // what a frame task calls when it finds that a pane asked for something new.
    Item*              box = nullptr;
    Item*              handles = nullptr;
    bool               horizontal = true;
    float              handle_px = 0.0f;
    float              scale = 0.0f;   // the display scale `size` is in the pixels of
    bool               mirrored = false;   // right to left: the first pane at the right (split_mirror)
    void             (*replace)(void*) = nullptr;
};

std::vector<SplitEntry>& splits()
{
    static std::vector<SplitEntry> v;
    return v;
}

SplitEntry& split_entry(void* owner)
{
    for (SplitEntry& s : splits())
        if (s.owner == owner)
            return s;
    splits().push_back(SplitEntry{ owner, {}, false });
    return splits().back();
}

// What a pane asks for along the axis, in px: what it wrote for
// `SplitView.preferredWidth` (`preferredHeight`) -- the same number as
// `Layout.preferredWidth`, which is what a SplitView's attached properties are
// -- and otherwise its implicitWidth or implicitHeight, and otherwise none.
float wants(const Item& it, bool horizontal)
{
    if (const LayoutAttached* L = it.layout)
    {
        const float given = horizontal ? L->pref_w : L->pref_h;
        if (given > 0.0f)
            return given;
    }
    const float p = horizontal ? it.implicit_w : it.implicit_h;
    return p > 0.0f ? p : -1.0f;
}

float least(const Item& it, bool horizontal)
{
    const float m = horizontal ? it.min_w : it.min_h;
    return m > 0.0f ? m : 0.0f;
}

float most(const Item& it, bool horizontal)
{
    const float m = horizontal ? it.max_w : it.max_h;
    return m > 0.0f ? m : kUnbounded;
}

// The pane that takes whatever the others leave -- the first with
// `SplitView.fillWidth: true` (`fillHeight` down the other axis), or
// SplitView has it, the last one shown when none says so -- or -1 when no pane
// is shown. (Until review 2026-11-22e none filling meant every pane was scaled
// by the resize, past its minimum or maximum.)
int fill_pane(const std::vector<Item*>& panes, bool horizontal)
{
    for (size_t i = 0; i < panes.size(); ++i)
        if (const LayoutAttached* L = panes[i]->layout)
            if ((horizontal ? L->fill_w : L->fill_h) == 1)
                return (int)i;
    for (size_t i = panes.size(); i-- > 0;)
        if (panes[i]->visible)
            return (int)i;
    return -1;
}

// What the panes have asked for, as numbers to compare: four for each.
void ask_of(const std::vector<Item*>& panes, bool horizontal, std::vector<float>& out)
{
    out.clear();
    const int fill = fill_pane(panes, horizontal);
    for (size_t i = 0; i < panes.size(); ++i)
    {
        out.push_back((int)i == fill ? -1.0f : wants(*panes[i], horizontal));
        out.push_back(least(*panes[i], horizontal));
        out.push_back(most(*panes[i], horizontal));
        out.push_back((int)i == fill ? 1.0f : 0.0f);
        out.push_back(panes[i]->visible ? 1.0f : 0.0f);
    }
}

// How many numbers ask_of() gives for each pane.
constexpr size_t kAsk = 5;

// `diff` px handed out over the shown panes other than `skip`, in proportion
// to their sizes (evenly while they have none), each kept inside its least and
// most: a pane that reaches its limit drops out and the others share what it
// could not take. What is left when every pane is at a limit is returned.
float split_share_out(std::vector<float>& size, const std::vector<Item*>& panes,
                      const std::vector<char>& shown, int skip, bool horizontal, float diff)
{
    const size_t n = panes.size();
    for (size_t pass = 0; pass <= n && (diff < -0.5f || diff > 0.5f); ++pass)
    {
        float weight = 0.0f;
        int   open   = 0;
        for (size_t i = 0; i < n; ++i)
        {
            if (!shown[i] || (int)i == skip)
                continue;
            const float lo = least(*panes[i], horizontal);
            const float hi = fmaxf(lo, most(*panes[i], horizontal));
            if (diff > 0.0f ? size[i] < hi : size[i] > lo)
            {
                weight += size[i];
                ++open;
            }
        }
        if (open == 0)
            break;
        float given = 0.0f;
        for (size_t i = 0; i < n; ++i)
        {
            if (!shown[i] || (int)i == skip)
                continue;
            const float lo = least(*panes[i], horizontal);
            const float hi = fmaxf(lo, most(*panes[i], horizontal));
            if (!(diff > 0.0f ? size[i] < hi : size[i] > lo))
                continue;
            const float w  = weight > 0.0f ? size[i] / weight : 1.0f / (float)open;
            const float to = fmaxf(lo, fminf(size[i] + diff * w, hi));
            given += to - size[i];
            size[i] = to;
        }
        diff -= given;
    }
    return diff;
}

} // namespace

//-----------------------------------------------------------------------------
// StackView
//-----------------------------------------------------------------------------

// ---- who hears that a stack changed (a Navigator) ---------------------------

namespace {

struct StackWatcher
{
    void* ctx = nullptr;
    void (*fn)(void*) = nullptr;
};

std::vector<StackWatcher>& stack_watchers()
{
    static std::vector<StackWatcher> v;
    return v;
}

// From a copy: a watcher may unwatch, or a page it destroys take a view with it.
// Pages a stack made for a push by name that are off it and no longer sliding
// out: taken out of the box and destroyed.
void drop_made_pages()
{
    for (const std::unique_ptr<StackEntry>& e : stacks())
    {
        PageStack& s = e->stack;
        for (size_t i = s.made.size(); i-- > 0;)
        {
            Item* const page = s.made[i].page;
            bool        on   = page == s.leaving;
            for (Item* p : s.pages)
                on = on || p == page;
            if (on)
                continue;
            if (page && page->parent)
            {
                if (std::vector<Item*>* kids = children_of(*page->parent))
                    for (size_t k = kids->size(); k-- > 0;)
                        if ((*kids)[k] == page)
                            kids->erase(kids->begin() + (long)k);
                relayout(page->parent);
                page->parent = nullptr;
            }
            if (valid(s.made[i].made))
                destroy(s.made[i].made);
            s.made.erase(s.made.begin() + (long)i);
        }
    }
}

void stacks_changed()
{
    purge_dropped();
    drop_made_pages();
    if (stack_watchers().empty())
        return;
    const std::vector<StackWatcher> now = stack_watchers();
    for (const StackWatcher& w : now)
        if (w.fn)
            w.fn(w.ctx);
}

} // namespace

void stack_watch(void* ctx, void (*fn)(void*))
{
    for (StackWatcher& w : stack_watchers())
        if (w.ctx == ctx)
        {
            w.fn = fn;
            return;
        }
    stack_watchers().push_back(StackWatcher{ ctx, fn });
}

void stack_unwatch(void* ctx)
{
    std::vector<StackWatcher>& v = stack_watchers();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].ctx == ctx)
        {
            v.erase(v.begin() + (long)i);
            return;
        }
}

PageStack& stack_for(void* owner)
{
    for (const std::unique_ptr<StackEntry>& s : stacks())
        if (s->owner == owner)
            return s->stack;
    stacks().push_back(std::unique_ptr<StackEntry>(new StackEntry{ owner, PageStack{}, nullptr, nullptr }));
    return stacks().back()->stack;
}

void stack_adopt(void* owner, Item* page, HandleRef made)
{
    stack_for(owner).made.push_back(PageStack::Made{ page, made });
}

void stack_drop(void* owner)
{
    std::vector<std::unique_ptr<StackEntry>>& v = stacks();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i]->owner == owner)
        {
            // While page hooks run, an operation further up may hold this
            // entry: emptied (no owner, no pages, no hooks) and freed once
            // they are done.
            if (g_firing > 0)
                *v[i] = StackEntry{};
            else
                v.erase(v.begin() + (long)i);
            stacks_changed();
            return;
        }
}

// ---- StackView's attached signals ----------------------------------------

static bool stack_push_(void* owner, Item* page);

namespace {

std::vector<StackPageHook*>& page_hooks()
{
    static std::vector<StackPageHook*> v;
    return v;
}

// Every hook for this page and event, from a copy: a handler may push or pop
// again, or a page may go away with its hook.
void fire(const Item* page, int event)
{
    if (!page)
        return;
    ++g_firing;   // see stacks(): what is dropped meanwhile stays allocated
    const std::vector<StackPageHook*> now = page_hooks();
    for (StackPageHook* h : now)
    {
        bool live = false;
        for (StackPageHook* x : page_hooks())
            live = live || x == h;
        if (live && h->page == page && h->event == event && h->fn)
            h->fn(h->ctx);
    }
    --g_firing;
}

} // namespace

StackPageHook::~StackPageHook()
{
    std::vector<StackPageHook*>& v = page_hooks();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == this)
        {
            v.erase(v.begin() + (long)i);
            break;
        }
}

void StackPageHook::attach(const Item* p, int e, void (*f)(void*), void* c)
{
    page  = p;
    event = e;
    fn    = f;
    ctx   = c;
    for (StackPageHook* x : page_hooks())
        if (x == this)
            return;
    page_hooks().push_back(this);
}

// Item::keys_gate for a SwipeView's row or a StackView's box (defined with
// the pagers below).
static void gate_keys(Item& holder);

bool stack_push(void* owner, Item* page)
{
    // Which page stops being the top, so it can be told after the move.
    Item* was = nullptr;
    bool  quiet = false;   // stack_pop_to_quiet()'s top: never told it came up
    {
        PageStack& s0 = stack_for(owner);
        was   = s0.pages.empty() ? nullptr : s0.pages.back();
        quiet = was && s0.quiet == was;
    }
    if (!stack_push_(owner, page))
        return false;
    stack_for(owner).quiet = nullptr;
    if (!quiet)
        fire(was, StackDeactivated);
    fire(page, StackActivated);
    stacks_changed();
    return true;
}

// A page written inside another StackView, pushed here: it comes off that
// view's stack -- what a script asks for with pop() before the push -- and its item
// moves into this view's box (ParentChange's move_item), so it is laid out,
// drawn and tapped here from now on. The view it left is told, so its depth
// and what it shows follow. Nothing is created or destroyed.
static void take_from_other_stack(void* owner, Item* page)
{
    PageStack& here = stack_for(owner);
    if (!here.box || page->parent == here.box)
        return;
    void (*tell)(void*) = nullptr;
    void* other         = nullptr;
    for (const std::unique_ptr<StackEntry>& ep : stacks())
    {
        StackEntry& e = *ep;
        if (e.owner == owner)
            continue;
        std::vector<Item*>& v = e.stack.pages;
        for (size_t i = 0; i < v.size(); ++i)
            if (v[i] == page)
            {
                v.erase(v.begin() + (long)i);
                if (e.stack.leaving == page)
                    e.stack.leaving = nullptr;
                fire(page, StackRemoved);
                if (!v.empty() && i == v.size())
                    fire(v.back(), StackActivated);
                tell  = e.changed;
                other = e.owner;
                break;
            }
        if (other)
            break;
    }
    move_item(page, static_cast<ItemContainer*>(here.box), -1);
    if (tell)
        tell(other);
}

static bool stack_push_(void* owner, Item* page)
{
    if (!page)
        return false;
    take_from_other_stack(owner, page);
    PageStack& s = stack_for(owner);
    if (!s.pages.empty() && s.pages.back() == page)
        return false;   // already on top: pushing it again would show it twice

    // A page already further down comes up rather than appearing twice, which
    // is the only sane answer when the pages are a fixed set of elements.
    for (size_t i = 0; i < s.pages.size(); ++i)
        if (s.pages[i] == page)
        {
            s.pages.erase(s.pages.begin() + (long)i);
            break;
        }
    s.pages.push_back(page);
    s.leaving = nullptr;
    s.dir     = 1.0f;
    return true;
}

bool stack_pop(void* owner)
{
    PageStack& s = stack_for(owner);
    if (s.pages.size() < 2)
        return false;   // the first page is never popped
    s.leaving = s.pages.back();
    s.pages.pop_back();
    s.dir = -1.0f;
    Item* const gone = s.leaving;
    Item* const top  = s.pages.back();
    fire(gone, StackDeactivated);
    fire(gone, StackRemoved);
    fire(top, StackActivated);
    stacks_changed();
    return true;
}

bool stack_replace(void* owner, Item* page)
{
    if (!page)
        return false;
    take_from_other_stack(owner, page);
    PageStack& s = stack_for(owner);
    if (s.pages.empty())
        return stack_push(owner, page);
    if (s.pages.back() == page)
        return false;
    s.leaving = s.pages.back();
    s.pages.pop_back();
    for (size_t i = 0; i < s.pages.size(); ++i)
        if (s.pages[i] == page)
        {
            s.pages.erase(s.pages.begin() + (long)i);
            break;
        }
    s.pages.push_back(page);
    s.dir = 1.0f;
    Item* const gone = s.leaving;
    fire(gone, StackDeactivated);
    fire(gone, StackRemoved);
    fire(page, StackActivated);
    stacks_changed();
    return true;
}

bool stack_insert(void* owner, int index, Item* page)
{
    if (!page)
        return false;
    take_from_other_stack(owner, page);
    PageStack& s = stack_for(owner);
    // The top before the page moves: re-inserting the top itself lower down
    // makes the page under it the top, and both are told.
    Item* const was = s.pages.empty() ? nullptr : s.pages.back();
    for (size_t i = 0; i < s.pages.size(); ++i)
        if (s.pages[i] == page)
        {
            s.pages.erase(s.pages.begin() + (long)i);
            break;
        }
    const size_t at = index < 0 || (size_t)index > s.pages.size() ? s.pages.size() : (size_t)index;
    s.pages.insert(s.pages.begin() + (long)at, page);
    s.leaving = nullptr;
    s.dir     = 1.0f;
    Item* const top = s.pages.back();
    if (top != was)
    {
        fire(was, StackDeactivated);
        fire(top, StackActivated);
    }
    stacks_changed();
    return true;
}

void stack_init(void* owner, Item& box, Item* initial)
{
    PageStack& s = stack_for(owner);
    s.box = &box;
    gate_keys(box);
    if (!s.pages.empty())
        return;
    if (!initial)
    {
        std::vector<Item*> kids;
        kids_of(box, kids);
        if (kids.empty())
            return;
        initial = kids[0];
    }
    s.pages.push_back(initial);
    s.leaving = nullptr;
    s.dir     = 1.0f;
    fire(initial, StackActivated);
    stacks_changed();
}

namespace {

// Back and Escape pop the newest stack that has anywhere to go back to.
// Registered the first time a StackView is built, so a screen with none of
// them never pulls this in.
bool pop_topmost(const Ctx& c)
{
    // By index, read again each time round: a pop may drop a stack.
    for (size_t i = stacks().size(); i > 0; --i)
    {
        if (i > stacks().size())
            continue;
        StackEntry& s = *stacks()[i - 1];
        if (s.pop && s.pop(s.owner, c))
            return true;
    }
    return false;
}

} // namespace

void stack_hook_back(void* owner, bool (*pop)(void*, const Ctx&))
{
    for (const std::unique_ptr<StackEntry>& s : stacks())
        if (s->owner == owner)
        {
            s->pop = pop;
            overlay::set_back_key(&pop_topmost, overlay::kBackRankStack);
            return;
        }
    stacks().push_back(std::unique_ptr<StackEntry>(new StackEntry{ owner, PageStack{}, pop, nullptr }));
    overlay::set_back_key(&pop_topmost, overlay::kBackRankStack);
}

void stack_hook_changed(void* owner, void (*changed)(void*))
{
    stack_for(owner);
    for (const std::unique_ptr<StackEntry>& s : stacks())
        if (s->owner == owner)
            s->changed = changed;
}

int stack_index_of(void* owner, const Item* page)
{
    const PageStack& s = stack_for(owner);
    for (size_t i = 0; i < s.pages.size(); ++i)
        if (s.pages[i] == page)
            return (int)i;
    return -1;
}

Item* stack_at(void* owner, int index)
{
    PageStack& s = stack_for(owner);
    return index >= 0 && index < (int)s.pages.size() ? s.pages[(size_t)index] : nullptr;
}

bool stack_clear(void* owner)
{
    PageStack& s = stack_for(owner);
    if (s.pages.empty())
        return false;
    const std::vector<Item*> gone = s.pages;
    s.pages.clear();
    s.leaving = nullptr;
    s.dir     = -1.0f;
    fire(gone.back(), StackDeactivated);
    for (size_t i = gone.size(); i-- > 0;)
        fire(gone[i], StackRemoved);
    stacks_changed();
    return true;
}

bool stack_pop_to(void* owner, int index)
{
    PageStack& s = stack_for(owner);
    if (index < 0 || index >= (int)s.pages.size() - 1)
        return false;
    std::vector<Item*> gone(s.pages.begin() + index + 1, s.pages.end());
    s.pages.resize((size_t)index + 1);
    s.leaving = gone.back();   // the top slides out; those under it just go
    s.dir     = -1.0f;
    fire(gone.back(), StackDeactivated);
    for (size_t i = gone.size(); i-- > 0;)
        fire(gone[i], StackRemoved);
    // A Removed handler may have emptied this stack (its view went away).
    fire(s.pages.empty() ? nullptr : s.pages.back(), StackActivated);
    stacks_changed();
    return true;
}

bool stack_pop_to_quiet(void* owner, int index)
{
    PageStack& s = stack_for(owner);
    if (index < 0 || index >= (int)s.pages.size() - 1)
        return false;
    std::vector<Item*> gone(s.pages.begin() + index + 1, s.pages.end());
    s.pages.resize((size_t)index + 1);
    s.leaving = gone.back();
    s.dir     = -1.0f;
    s.quiet   = s.pages.back();
    fire(gone.back(), StackDeactivated);
    for (size_t i = gone.size(); i-- > 0;)
        fire(gone[i], StackRemoved);
    stacks_changed();
    return true;
}

void stack_quiet_end(void* owner)
{
    PageStack& s = stack_for(owner);
    Item* const q = s.quiet;
    s.quiet       = nullptr;
    if (q && !s.pages.empty() && s.pages.back() == q)
        fire(q, StackActivated);
}

Item* stack_top(void* owner)
{
    PageStack& s = stack_for(owner);
    return s.pages.empty() ? nullptr : s.pages.back();
}

int stack_depth(void* owner)
{
    return (int)stack_for(owner).pages.size();
}

Item* stack_leaving(void* owner)
{
    return stack_for(owner).leaving;
}

bool stack_shown(void* owner)
{
    const PageStack& s = stack_for(owner);
    if (!s.box)
        return false;
    for (const Item* it = s.box; it; it = it->parent)
        if (!it->visible)
            return false;
    return true;
}

bool stack_back(void* owner, const Ctx& c)
{
    for (const std::unique_ptr<StackEntry>& s : stacks())
        if (s->owner == owner)
            return s->pop && s->pop(owner, c);
    return false;
}

void stack_move(void* owner, int role, int prop, float from, float to, float ms, int easing)
{
    if (role < 0 || role > 3)
        return;
    PageStack& s = stack_for(owner);
    PageStack::Move& m = s.moves[role];
    m.prop   = (uint8_t)prop;
    m.easing = (uint8_t)easing;
    m.from   = from;
    m.to     = to;
    m.ms     = ms;
    s.custom = false;
    for (const PageStack::Move& x : s.moves)
        if (x.prop != 0)
            s.custom = true;
}

float stack_move_ms(void* owner)
{
    const PageStack& s = stack_for(owner);
    if (!s.custom)
        return 0.0f;
    const PageStack::Move& a = s.moves[s.dir > 0.0f ? 0 : 2];
    const PageStack::Move& b = s.moves[s.dir > 0.0f ? 1 : 3];
    float ms = 0.0f;
    if (a.prop != 0 && a.ms > ms) ms = a.ms;
    if (b.prop != 0 && b.ms > ms) ms = b.ms;
    return ms;
}

namespace {

// One page's property at progress k (0..1) of its own role's duration; the
// end value once the move is over, so a page that is shown again starts clean.
void apply_move(Item& it, const PageStack::Move& m, float elapsed_ms, bool over)
{
    if (m.prop == 0)
        return;
    const float p = over || m.ms <= 0.0f ? 1.0f : (elapsed_ms >= m.ms ? 1.0f : elapsed_ms / m.ms);
    const float v = m.from + (m.to - m.from) * ease((Easing)m.easing, p);
    const float px = screen::metrics().device_pixel_ratio;
    switch (m.prop)
    {
    case 1: it.opacity  = v; break;
    case 2: it.x        = v * px; break;
    case 3: it.y        = v * px; break;
    case 4: it.scale    = v; break;
    case 5: it.rotation = v; break;
    }
}

// What a role's property goes back to when the page is not part of a move: a
// finished transition leaves nothing behind.
void rest_move(Item& it, const PageStack::Move& m)
{
    switch (m.prop)
    {
    case 1: it.opacity  = 1.0f; break;
    case 2: it.x        = 0.0f; break;
    case 3: it.y        = 0.0f; break;
    case 4: it.scale    = 1.0f; break;
    case 5: it.rotation = 0.0f; break;
    }
}

} // namespace

void stack_place_pages(void* owner, Item& box, float k, float total_ms, bool mirrored);

// The pages' drawn fields before and after: the box is drawn anew only when a
// page was shown, hidden, moved, faded, scaled or turned (P1) -- this runs on
// every layout pass and writes them all every time.
void stack_place(void* owner, Item& box, float k, float total_ms, bool mirrored)
{
    struct Seen
    {
        Item* it;
        bool  visible;
        float x, y, z, opacity, scale, rotation;
    };
    std::vector<Item*> kids;
    kids_of(box, kids);
    std::vector<Seen> was;
    was.reserve(kids.size());
    for (Item* it : kids)
        was.push_back(Seen{ it, it->visible, it->x, it->y, it->z, it->opacity, it->scale, it->rotation });
    stack_place_pages(owner, box, k, total_ms, mirrored);
    for (const Seen& s : was)
        if (s.visible != s.it->visible || s.x != s.it->x || s.y != s.it->y || s.z != s.it->z || s.opacity != s.it->opacity ||
            s.scale != s.it->scale || s.rotation != s.it->rotation)
        {
            repaint(&box);
            break;
        }
}

namespace {

// The page the slide moves, and where it is at `k`: coming in when pushing,
// going out when popping. Which page does not depend on `k`, so the targets
// are named right even before the slide's first step has written it. Null
// when the stack plays transitions of its own.
Item* sliding_page(PageStack& s, float k, float& x)
{
    if (s.custom || !s.box)
        return nullptr;
    const float w = s.mirrored ? -s.box->frame.w : s.box->frame.w;
    if (s.dir > 0.0f)
    {
        x = (1.0f - k) * w;
        return s.pages.empty() ? nullptr : s.pages.back();
    }
    x = k * w;
    return s.leaving;
}

} // namespace

void stack_fast_slide(void* owner, Animation& anim, float (*value)(void* owner))
{
    stack_for(owner).slide = value;
    anim.set_fast_native(
        [](void* o, std::vector<Item*>& out) {
            PageStack& s = stack_for(o);
            float      x = 0.0f;
            if (s.slide)
                if (Item* page = sliding_page(s, s.slide(o), x))
                    out.push_back(page);
        },
        [](void* o) {
            PageStack& s = stack_for(o);
            float      x = 0.0f;
            if (s.slide)
                if (Item* page = sliding_page(s, s.slide(o), x))
                {
                    page->x = x;   // no layout: a fast frame moves what it drew
                    fast_touch(page);
                }
        },
        owner, 8);
}

void stack_place_pages(void* owner, Item& box, float k, float total_ms, bool mirrored)
{
    PageStack& s = stack_for(owner);
    s.mirrored   = mirrored;
    const float w = mirrored ? -box.frame.w : box.frame.w;
    const bool  moving = k < 1.0f;

    Item* const top   = s.pages.empty() ? nullptr : s.pages.back();
    Item* const under = s.pages.size() >= 2 ? s.pages[s.pages.size() - 2] : nullptr;

    // Everything is out of the picture unless it is one of the two or three
    // pages this move is about. The box paints its pages in the order they
    // were written, so the page that must be in front is lifted with z: a page
    // written before the one it is pushed over was drawn under it for the
    // whole slide, then cut in (review 2026-11-24c).
    std::vector<Item*> kids;
    kids_of(box, kids);
    for (Item* it : kids)
    {
        it->visible = false;
        it->z       = 0.0f;
        fill_box(*it);
        if (s.custom)
            for (const PageStack::Move& m : s.moves)
                rest_move(*it, m);
    }

    // The stack's own transitions (pushEnter and the rest): each page a
    // move is about is placed where the box puts it and one property runs.
    if (s.custom && total_ms > 0.0f)
    {
        const float elapsed = k * total_ms;
        const bool  push    = s.dir > 0.0f;
        const PageStack::Move& in  = s.moves[push ? 0 : 2];
        const PageStack::Move& out = s.moves[push ? 1 : 3];
        Item* const gone = push ? (moving ? (s.leaving ? s.leaving : under) : nullptr)
                                : (moving ? s.leaving : nullptr);
        if (top)
        {
            top->visible = true;
            top->x = top->y = 0.0f;
            top->z = push ? 1.0f : 0.0f;
            if (moving)
                apply_move(*top, in, elapsed, false);
        }
        if (gone)
        {
            gone->visible = true;
            gone->x = gone->y = 0.0f;
            gone->z = push ? 0.0f : 1.0f;
            apply_move(*gone, out, elapsed, false);
            // An exit that has finished before the entry has: gone.
            if (out.prop != 0 && elapsed >= out.ms)
                gone->visible = false;
        }
        if (!moving && s.leaving)
        {
            s.leaving = nullptr;
            stacks_changed();   // the page that went is out of the picture now
        }
        return;
    }

    if (s.dir > 0.0f)
    {
        // Pushing: the new page comes in from the trailing edge over the one
        // it was pushed onto, which stays where it is.
        if (top)
        {
            top->visible = true;
            top->x = moving ? (1.0f - k) * w : 0.0f;
            top->y = 0.0f;
            top->z = 1.0f;
        }
        Item* const below = moving ? (s.leaving ? s.leaving : under) : nullptr;
        if (below)
        {
            below->visible = true;
            below->x = 0.0f;
            below->y = 0.0f;
        }
    }
    else
    {
        // Popping: the page that left slides out the same way, uncovering the
        // one beneath.
        if (top)
        {
            top->visible = true;
            top->x = 0.0f;
            top->y = 0.0f;
        }
        if (s.leaving && moving)
        {
            s.leaving->visible = true;
            s.leaving->x = k * w;
            s.leaving->y = 0.0f;
            s.leaving->z = 1.0f;
        }
    }

    if (!moving && s.leaving)
    {
        s.leaving = nullptr;
        stacks_changed();   // the page that went is out of the picture now
    }

    // Where each page goes, and whether it shows, was written above; the box
    // places them again (fill_box() marked each for measuring).
    rearrange(&box);
}

//-----------------------------------------------------------------------------
// TabBar and TabButton
//-----------------------------------------------------------------------------

void tab_button_join(void* self, const Item* item, void (*set_checked)(void*, bool))
{
    if (TabButtonEntry* b = tab_button_set().find(self))
    {
        b->item        = item;
        b->set_checked = set_checked;
        return;
    }
    tab_button_set().add(TabButtonEntry{ self, item, set_checked });

    // A bar that already knows which tab is current tells the new button where
    // it stands, since a button is built after the bar it is written in.
    TabButtonEntry& b = tab_buttons().back();
    if (const TabBarEntry* bar = bar_of_button(b))
    {
        if (b.set_checked && bar->current >= 0 && b.item && b.item->parent)
            b.set_checked(b.self, index_in_row(*b.item->parent, b.item) == bar->current);
    }
}

void tab_button_leave(void* self)
{
    tab_button_set().remove(self);
}

void tab_button_flag_hook(void* self, void (*set_flag)(void*, int))
{
    TabButtonEntry* b = tab_button_set().find(self);
    if (!b)
        return;
    b->set_flag = set_flag;
    if (const TabBarEntry* bar = bar_of_button(*b))
        if (set_flag)
            set_flag(self, bar->flag);
}

void tab_bar_set_flag(void* self, int flag)
{
    TabBarEntry* bar = nullptr;
    for (TabBarEntry& it : tab_bars())
        if (it.self == self)
            bar = &it;
    if (!bar)
        return;
    bar->flag = flag;
    if (!bar->row)
        return;
    // By index: a button told may build or drop one.
    for (size_t i = 0; i < tab_buttons().size(); ++i)
    {
        const TabButtonEntry b = tab_buttons()[i];
        if (b.set_flag && b.item && b.item->parent == bar->row)
            b.set_flag(b.self, flag);
    }
}

void tab_button_clicked(void* self)
{
    for (TabButtonEntry& b : tab_buttons())
        if (b.self == self)
        {
            TabBarEntry* bar = bar_of_button(b);
            if (!bar || !bar->set_current || !b.item || !b.item->parent)
                return;
            const int i = index_in_row(*b.item->parent, b.item);
            if (i >= 0)
                bar->set_current(bar->self, i);
            return;
        }
}

void tab_button_again(void* self)
{
    for (TabButtonEntry& b : tab_buttons())
        if (b.self == self)
        {
            TabBarEntry* bar = bar_of_button(b);
            if (!bar || !bar->set_current || !b.item || !b.item->parent)
                return;
            const int i = index_in_row(*b.item->parent, b.item);
            if (i >= 0 && i == bar->current)
                bar->set_current(bar->self, -1 - i);
            return;
        }
}

void tab_bar_join(void* self, const Item* row, void (*set_current)(void*, int))
{
    for (TabBarEntry& bar : tab_bars())
        if (bar.self == self)
        {
            bar.row         = row;
            bar.set_current = set_current;
            return;
        }
    tab_bars().push_back(TabBarEntry{ self, row, set_current, -1 });
}

void tab_bar_leave(void* self)
{
    std::vector<TabBarEntry>& v = tab_bars();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].self == self)
        {
            v.erase(v.begin() + (long)i);
            return;
        }
}

void tab_bar_current(void* self, int index)
{
    TabBarEntry* bar = nullptr;
    for (TabBarEntry& it : tab_bars())
        if (it.self == self)
            bar = &it;
    if (!bar || !bar->row)
        return;
    bar->current = index;
    const std::unordered_map<const Item*, int> at = places_in_row(*bar->row);
    // By index: a button told may build or drop one.
    for (size_t i = 0; i < tab_buttons().size(); ++i)
    {
        const TabButtonEntry b = tab_buttons()[i];
        if (b.set_checked && b.item && b.item->parent == bar->row)
        {
            const auto it = at.find(b.item);
            b.set_checked(b.self, it != at.end() && it->second == index);
        }
    }
}

// Whether a tab has a width of its own -- written by the screen (`width: 60`
// is Affine with an offset; a share, Affine with a fraction) rather than left
// by tab_bar_spread, which leaves every shared tab Affine at 0 and 0 with a
// stretch. TabBar keeps such a tab (widthValid) and shares the rest.
bool tab_own_width(const Item& it)
{
    return it.w_mode == SizeMode::Affine && (it.w_off != 0.0f || it.w_frac != 0.0f);
}

float tab_own_width_px(const Item& it, float bar_w_px)
{
    return it.w_frac * bar_w_px + it.w_off;
}

int tab_bar_spread(Item& row, float spacing_px)
{
    (void)spacing_px;   // the row's own spacing, which it keeps between them
    std::vector<Item*> tabs;
    kids_of(row, tabs);
    const size_t n = tabs.size();
    for (Item* it : tabs)
    {
        // A tab with a width of its own keeps it (a written width): only
        // its height is the bar's.
        if (tab_own_width(*it))
        {
            it->stretch = 0.0f;
            it->h_mode  = SizeMode::Fill;
            it->h_frac  = 0.0f;
            it->h_off   = 0.0f;
            relayout(it);
            continue;
        }
        // No width of its own and an equal stretch: the row gives each the
        // same share of whatever room it has. Nothing here is in pixels, so a
        // change of width or of scale re-spreads them in the next layout
        // without anyone asking.
        it->w_mode  = SizeMode::Affine;
        it->w_frac  = 0.0f;
        it->w_off   = 0.0f;
        it->stretch = 1.0f;
        it->h_mode  = SizeMode::Fill;
        it->h_frac  = 0.0f;
        it->h_off   = 0.0f;
        relayout(it);
    }
    return (int)n;
}

float tab_bar_spread_own(Item& row, float spacing_px, float min_px, float bar_w_px, const Ctx& c, int& count)
{
    std::vector<Item*> tabs;
    kids_of(row, tabs);
    count = (int)tabs.size();
    float total = 0.0f;
    int   shown = 0;
    for (Item* it : tabs)
    {
        float w = 0.0f;
        if (tab_own_width(*it))
        {
            it->stretch = 0.0f;
            w = tab_own_width_px(*it, bar_w_px);
        }
        else
        {
            // What its label asks for, read before its width is the row's to
            // give: the implicit size is the tab's own, whatever it is given.
            const float nat = implicit_of(*it, c).w;
            w = fmaxf(min_px, nat > 0.0f ? nat : 0.0f);
            it->w_mode  = SizeMode::Affine;
            it->w_frac  = 0.0f;
            it->w_off   = 0.0f;
            it->stretch = fmaxf(w, 1.0f);
        }
        it->h_mode = SizeMode::Fill;
        it->h_frac = 0.0f;
        it->h_off  = 0.0f;
        relayout(it);
        if (it->visible)
        {
            total += w;
            ++shown;
        }
    }
    if (shown > 1)
        total += spacing_px * (float)(shown - 1);
    return total;
}

bool tab_bar_slot_geom(const Item& row, int slot, float bar_w_px, float spacing_px, float& x_px, float& w_px)
{
    std::vector<const Item*> tabs;
    if (const std::vector<Item*>* k = row.child_list())
        for (const Item* it : *k)
            if (it && !it->no_layout && it->visible)
                tabs.push_back(it);
    const int n = (int)tabs.size();
    if (slot < 0 || slot >= n)
        return false;

    // What the tabs with a width of their own take, and the rest shared out
    // among the others by their stretch -- equally (tab_bar_spread), or each
    // its own label's width in a bar that scrolls (tab_bar_spread_own) --
    // the arithmetic of the row's own layout, so the line is where the tab
    // will be, not where it was a pass ago.
    float fixed  = 0.0f;
    float shares = 0.0f;
    for (const Item* it : tabs)
    {
        if (tab_own_width(*it))
            fixed += tab_own_width_px(*it, bar_w_px);
        else
            shares += it->stretch > 0.0f ? it->stretch : 1.0f;
    }
    const float room = fmaxf(0.0f, bar_w_px - spacing_px * (float)(n - 1) - fixed);
    float x = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float w = tab_own_width(*tabs[i]) ? tab_own_width_px(*tabs[i], bar_w_px)
                      : shares > 0.0f ? room * (tabs[i]->stretch > 0.0f ? tabs[i]->stretch : 1.0f) / shares : 0.0f;
        if (i == slot)
        {
            x_px = x;
            w_px = w;
            return true;
        }
        x += w + spacing_px;
    }
    return false;
}

int tab_bar_count(void* self)
{
    for (const TabBarEntry& bar : tab_bars())
        if (bar.self == self && bar.row)
            return count_in_row(*bar.row);
    return 0;
}

//-----------------------------------------------------------------------------
// SwipeView
//-----------------------------------------------------------------------------

int pager_size_pages(Item& box, BoxLayout& row, float length_px, bool vertical)
{
    std::vector<Item*> kids;
    kids_of(row, kids);
    const float len = length_px >= 0.0f ? length_px : vertical ? box.frame.h : box.frame.w;
    // ...and kept so by the row itself, whatever a page writes later (dil.h).
    // (A BoxLayout by type, not by dynamic_cast: the runtime has no RTTI, and
    // the cast threw __non_rtti_object on the first frame of any SwipeView.)
    row.page_len = len;
    gate_keys(row);
    for (Item* it : kids)
    {
        // A page of a pager is the view's length along its axis, not a share
        // of the row: the row is as long as all of them together. Across, it
        // fills the view.
        SizeMode& along_mode  = vertical ? it->h_mode : it->w_mode;
        SizeMode& across_mode = vertical ? it->w_mode : it->h_mode;
        along_mode = SizeMode::Affine;
        (vertical ? it->h_frac : it->w_frac) = 0.0f;
        (vertical ? it->h_off : it->w_off)   = len;
        across_mode = SizeMode::Fill;
        (vertical ? it->w_frac : it->h_frac) = 0.0f;
        (vertical ? it->w_off : it->h_off)   = 0.0f;
        relayout(it);
    }
    return (int)kids.size();
}

void pager_axis(BoxLayout& row, bool vertical)
{
    BoxLayout* const box = &row;
    const Axis want = vertical ? Axis::Vertical : Axis::Horizontal;
    if (box->axis == want && box->w_mode == (vertical ? SizeMode::Fill : SizeMode::Content))
        return;
    box->axis   = want;
    box->w_mode = vertical ? SizeMode::Fill : SizeMode::Content;
    box->h_mode = vertical ? SizeMode::Content : SizeMode::Fill;
    box->w_frac = box->h_frac = 0.0f;
    box->w_off = box->h_off = 0.0f;
    relayout(box);
}

namespace {

struct PagerEntry
{
    void* owner = nullptr;
    Item* row   = nullptr;
    int   count = 0;
    void (*recount)(void*, int) = nullptr;
    // A TabBar's: which of its tabs are shown counts as well, since its line
    // is placed among the shown ones (tab_bar_slot).
    bool     shown_too = false;
    uint64_t shown     = 0;
};

// Which children of `row` are shown, one bit each (the first 64).
uint64_t shown_mask(const Item& row)
{
    uint64_t m = 0;
    int      i = 0;
    if (const std::vector<Item*>* k = row.child_list())
        for (const Item* it : *k)
            if (it && !it->no_layout)
            {
                if (it->visible && i < 64)
                    m |= (uint64_t)1 << i;
                ++i;
            }
    return m;
}

std::vector<PagerEntry>& pagers()
{
    static std::vector<PagerEntry> v;
    return v;
}

// Once a frame: a pager whose pages changed in number since it last looked.
// The callback may add or drop pagers (a page built or gone), so it is called
// on a copy of the entry and the loop looks the list up again each time.
void pager_poll()
{
    for (size_t i = 0; i < pagers().size(); ++i)
    {
        PagerEntry& p = pagers()[i];
        if (!p.row || !p.recount)
            continue;
        const int n = count_in_row(*p.row);
        // The same number of pages is not the same pages: a repeater whose
        // list was reassigned (a screen order reshuffled) drops every copy and
        // makes new ones, at the count it had. A page pager_size_pages() has
        // sized is Affine along the view's axis; a new one still has the default mode, so it is
        // told by that rather than by its address, which a pool may reuse.
        bool fresh = false;
        const uint64_t shown = p.shown_too ? shown_mask(*p.row) : 0;
        if (n == p.count && shown == p.shown)
        {
            if (const std::vector<Item*>* k = p.row->child_list())
                for (const Item* it : *k)
                    if (it && !it->no_layout && it->w_mode != SizeMode::Affine &&
                        it->h_mode != SizeMode::Affine)
                    {
                        fresh = true;
                        break;
                    }
            if (!fresh)
                continue;
        }
        p.count = n;
        p.shown = shown;
        const PagerEntry copy = p;
        copy.recount(copy.owner, n);
    }
}

} // namespace

void pager_watch(void* owner, Item& row, void (*recount)(void*, int))
{
    for (PagerEntry& p : pagers())
        if (p.owner == owner)
        {
            p.row     = &row;
            p.count   = count_in_row(row);
            p.recount = recount;
            return;
        }
    pagers().push_back(PagerEntry{ owner, &row, count_in_row(row), recount });
    add_frame_task_hook(&pager_poll);
}

void pager_forget(void* owner)
{
    std::vector<PagerEntry>& v = pagers();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].owner == owner)
        {
            v.erase(v.begin() + (long)i);
            return;
        }
}

// A TabBar's row is watched exactly as a pager's is -- the same count, the
// same all-new-children test (tab_bar_spread leaves every tab Affine, as
// pager_size_pages leaves every page, so a fresh one still has its own mode).
void tab_bar_watch(void* owner, Item& row, void (*recount)(void*, int))
{
    pager_watch(owner, row, recount);
    for (PagerEntry& p : pagers())
        if (p.owner == owner)
        {
            p.shown_too = true;
            p.shown     = shown_mask(row);
        }
}

//-----------------------------------------------------------------------------
// Keys and pages not in view (Item::keys_gate)
//-----------------------------------------------------------------------------

namespace {

// Which pages keys may reach (review 2026-11-17). A StackView's: the top one
// only -- not the page under it, nor one sliding out, which stay drawn. A
// SwipeView's: those in view, as far as what clips the row shows them -- a
// page swiped away kept the focus, and the arrows stepped a slider on it;
// the Tab chain walked onto it too. Mid-swipe both pages in view count.
bool keys_gate(const Item& holder, const Item& child)
{
    for (const std::unique_ptr<StackEntry>& e : stacks())
        if (e->stack.box == &holder)
            return !e->stack.pages.empty() && e->stack.pages.back() == &child;
    for (const PagerEntry& p : pagers())
    {
        if (p.row != &holder || p.shown_too)   // a TabBar's tabs are all in reach
            continue;
        const Item* view = holder.parent;
        while (view && !view->clips())
            view = view->parent;
        if (!view)
            return true;
        const Rect& v = view->frame;
        const Rect& f = child.frame;
        return f.x < v.x + v.w - 0.5f && f.x + f.w > v.x + 0.5f &&
               f.y < v.y + v.h - 0.5f && f.y + f.h > v.y + 0.5f;
    }
    return true;
}

} // namespace

static void gate_keys(Item& holder)
{
    holder.keys_gate   = true;
    Item::keys_gate_fn = &keys_gate;
}

int tab_bar_shown(const Item& row)
{
    int n = 0;
    if (const std::vector<Item*>* k = row.child_list())
        for (const Item* it : *k)
            if (it && !it->no_layout && it->visible)
                ++n;
    return n;
}

int tab_bar_slot(const Item& row, int index)
{
    int i = 0, slot = 0;
    if (const std::vector<Item*>* k = row.child_list())
        for (const Item* it : *k)
        {
            if (!it || it->no_layout)
                continue;
            if (i == index)
                return it->visible ? slot : -1;
            if (it->visible)
                ++slot;
            ++i;
        }
    return -1;
}

Item* tab_bar_item(const Item& row, int index)
{
    int i = 0;
    if (const std::vector<Item*>* k = row.child_list())
        for (Item* it : *k)
        {
            if (!it || it->no_layout)
                continue;
            if (i == index)
                return it;
            ++i;
        }
    return nullptr;
}

void tab_bar_unwatch(void* owner)
{
    pager_forget(owner);
}

//-----------------------------------------------------------------------------
// Menu and MenuItem
//-----------------------------------------------------------------------------

void menu_item_join(void* self, const Item* item,
                    void (*set_highlighted)(void*, bool),
                    void (*click)(void*, const Ctx&),
                    bool (*submenu)(void*),
                    std::string (*text)(void*))
{
    if (MenuItemEntry* e = menu_item_set().find(self))
    {
        e->item            = item;
        e->set_highlighted = set_highlighted;
        e->click           = click;
        e->submenu         = submenu;
        e->text            = text;
        return;
    }
    menu_item_set().add(MenuItemEntry{ self, item, set_highlighted, click, submenu, text });
}

void menu_item_icon(void* self, bool has, void (*set_column)(void*, bool))
{
    MenuItemEntry* e = menu_item_set().find(self);
    if (!e || !e->item)
        return;
    e->has_icon   = has;
    e->set_column = set_column;
    const Item* column = e->item->parent;
    if (!column)
        return;
    // The rows of one menu are the registered ones under its column. Told
    // from a copy: a setter may lay rows out, never add or drop one.
    bool any = false;
    std::vector<MenuItemEntry> rows;
    for (const MenuItemEntry& o : menu_item_set().v)
        if (o.item && o.item->parent == column)
        {
            any = any || o.has_icon;
            rows.push_back(o);
        }
    for (const MenuItemEntry& o : rows)
        if (o.set_column)
            o.set_column(o.self, any);
}

void menu_item_leave(void* self)
{
    // The highlighted row going (its Instantiator's list got shorter): the
    // menu is on no row, as a list view is once its current item is
    // removed. Its currentIndex kept naming the row, which no longer existed:
    // Return did nothing and a screen reading currentIndex was told of a row
    // past the end (review 2026-11-23d). Found by the column pointer alone:
    // rows dropped before this one in the same pass may already be freed, so
    // the column's children are not walked here.
    MenuEntry* m = nullptr;
    if (const MenuItemEntry* e = menu_item_set().find(self); e && e->lit)
        m = menu_of_item(*e);
    menu_item_set().remove(self);
    if (m && m->set_current)
        m->set_current(m->self, -1);
}

bool menu_item_hovered(void* self)
{
    if (const MenuItemEntry* found = menu_item_set().find(self))
    {
        const MenuItemEntry e = *found;
        MenuEntry*          m = menu_of_item(e);
        if (!m || !m->set_current)
            return false;
        const int i = index_in_row(*e.item->parent, e.item);
        if (i >= 0)
        {
            g_menu_hover_last = m->self;
            // Copied out: set_current may build or drop rows, and a menu
            // with them.
            void* const menu                 = m->self;
            void (*const hovered)(void*, int) = m->hovered;
            m->set_current(menu, i);
            if (hovered)
                hovered(menu, i);
        }
        return true;
    }
    return false;
}

void menu_join(void* self, const Item* column, void (*set_current)(void*, int),
               void (*reopen)(void*, int, const Ctx&), bool (*cascades)(void*),
               void (*hovered)(void*, int))
{
    for (MenuEntry& m : menus())
        if (m.self == self)
        {
            m.column      = column;
            m.set_current = set_current;
            m.reopen      = reopen;
            m.cascades    = cascades;
            m.hovered     = hovered;
            return;
        }
    menus().push_back(MenuEntry{ self, column, set_current, reopen, cascades, hovered });
}

void menu_leave(void* self)
{
    if (g_menu_hover_last == self)
        g_menu_hover_last = nullptr;
    std::vector<MenuEntry>& v = menus();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].self == self)
        {
            v.erase(v.begin() + (long)i);
            return;
        }
}

void menu_current(void* self, int index)
{
    const MenuEntry* m = nullptr;
    for (const MenuEntry& it : menus())
        if (it.self == self)
            m = &it;
    if (!m || !m->column)
        return;
    const Item* const                          column = m->column;
    const std::unordered_map<const Item*, int> at     = places_in_row(*column);
    // By index: a row told may build or drop one.
    for (size_t i = 0; i < menu_items().size(); ++i)
    {
        const MenuItemEntry e = menu_items()[i];
        if (e.set_highlighted && e.item && e.item->parent == column)
        {
            const auto it  = at.find(e.item);
            const bool lit = it != at.end() && it->second == index;
            menu_items()[i].lit = lit;
            e.set_highlighted(e.self, lit);
        }
    }
}

int menu_step(void* self, int index, int by)
{
    const MenuEntry* m = nullptr;
    for (const MenuEntry& it : menus())
        if (it.self == self)
            m = &it;
    if (!m || !m->column || by == 0)
        return -1;

    // The column's layout children, in order: what the index counts.
    std::vector<Item*> rows;
    if (const std::vector<Item*>* k = m->column->child_list())
        for (Item* it : *k)
            if (it && !it->no_layout)
                rows.push_back(it);
    const int n = (int)rows.size();

    // The rows that are MenuItems, looked up rather than looked for: each row
    // tried went through every registered item.
    std::unordered_set<const Item*> items;
    for (const MenuItemEntry& e : menu_items())
        if (e.item && e.item->parent == m->column)
            items.insert(e.item);

    int i = index;
    for (int tries = 0; tries < n; ++tries)
    {
        if (i < 0)
            i = by > 0 ? 0 : n - 1;
        else
            i = ((i + by) % n + n) % n;
        const Item* row = rows[(size_t)i];
        if (row && row->visible && row->enabled && items.count(row))
            return i;
    }
    return -1;
}

void menu_trigger(void* self, int index, const Ctx& c)
{
    const MenuEntry* m = nullptr;
    for (const MenuEntry& it : menus())
        if (it.self == self)
            m = &it;
    if (!m || !m->column || index < 0)
        return;
    for (MenuItemEntry& e : menu_items())
        if (e.click && e.item && e.item->parent == m->column &&
            index_in_row(*m->column, e.item) == index)
        {
            e.click(e.self, c);
            return;
        }
}

bool menu_row_submenu(void* self, int index)
{
    const MenuEntry* m = nullptr;
    for (const MenuEntry& it : menus())
        if (it.self == self)
            m = &it;
    if (!m || !m->column || index < 0)
        return false;
    for (const MenuItemEntry& e : menu_items())
        if (e.item && e.item->parent == m->column && index_in_row(*m->column, e.item) == index)
            return e.submenu && e.submenu(e.self);
    return false;
}

std::string menu_row_text(void* self, int index)
{
    const MenuEntry* m = nullptr;
    for (const MenuEntry& it : menus())
        if (it.self == self)
            m = &it;
    if (!m || !m->column || index < 0)
        return std::string();
    for (const MenuItemEntry& e : menu_items())
        if (e.item && e.item->parent == m->column && index_in_row(*m->column, e.item) == index)
            return e.text && e.item->visible && e.item->enabled ? e.text(e.self) : std::string();
    return std::string();
}

void menu_key_trigger(void* self, int index, const Ctx& c)
{
    // Set only for the length of the pick: the click runs the row's
    // onTriggered, which opens its submenu there and then.
    g_menu_key_opening = true;
    menu_trigger(self, index, c);
    g_menu_key_opening = false;
}

bool menu_key_opening()
{
    return g_menu_key_opening;
}

bool menu_in_menu(const Item* opener)
{
    for (const Item* it = opener; it; it = it->parent)
        for (const MenuEntry& m : menus())
            if (m.column && it->parent == m.column && m.reopen)
                return true;
    return false;
}

namespace {

// The menu whose row `opener` is (or is inside), and that row.
MenuEntry* menu_of_opener(const Item* opener, const Item*& row_item)
{
    for (const Item* it = opener; it; it = it->parent)
        for (MenuEntry& m : menus())
            if (m.column && it->parent == m.column)
            {
                row_item = it;
                return &m;
            }
    return nullptr;
}

} // namespace

int menu_cascades(const Item* opener)
{
    const Item*      row = nullptr;
    const MenuEntry* m   = menu_of_opener(opener, row);
    if (!m)
        return -1;
    return m->cascades && m->cascades(m->self) ? 1 : 0;
}

void menu_close_sibling_cascades(const Item* opener)
{
    const Item*      row = nullptr;
    const MenuEntry* m   = menu_of_opener(opener, row);
    if (!m || !m->column)
        return;
    // The column's rows as they are now: a closing runs handlers.
    std::vector<const Item*> others;
    if (const std::vector<Item*>* k = m->column->child_list())
        for (const Item* it : *k)
            if (it && it != row)
                others.push_back(it);
    for (const Item* r : others)
        popup_close_cascades_in(r);
}

void menu_hover_settle(void* self, int index, const Ctx& c)
{
    // The pointer went on into another menu since this delay started -- the
    // submenu it was making for, across this menu's other rows.
    if (g_menu_hover_last != self)
        return;
    const MenuEntry* m = nullptr;
    for (const MenuEntry& it : menus())
        if (it.self == self)
            m = &it;
    if (!m || !m->column || !m->cascades || !m->cascades(m->self))
        return;
    const Item* const        column = m->column;
    const Item*              rested = nullptr;
    std::vector<const Item*> others;
    if (const std::vector<Item*>* k = column->child_list())
        for (const Item* it : *k)
        {
            if (!it || it->no_layout)
                continue;
            if (index >= 0 && index_in_row(*column, it) == index)
                rested = it;
            else
                others.push_back(it);
        }
    // Another row's submenu goes, as a desktop's does when the pointer rests
    // on a row of the menu it came from.
    for (const Item* r : others)
        popup_close_cascades_in(r);
    if (!rested || !rested->visible || !rested->enabled || popup_cascade_open_in(rested))
        return;
    // The row rested on opens its submenu, as its click would.
    for (size_t i = 0; i < menu_items().size(); ++i)
    {
        const MenuItemEntry e = menu_items()[i];
        if (e.item == rested && e.click && e.submenu && e.submenu(e.self))
        {
            e.click(e.self, c);
            return;
        }
    }
}

bool menu_back(const Item* opener, const Ctx& c)
{
    // The row is a child of its menu's column; `opener` is the row or
    // something inside it.
    for (const Item* it = opener; it; it = it->parent)
        for (const MenuEntry& m : menus())
            if (m.column && it->parent == m.column && m.reopen)
            {
                m.reopen(m.self, index_in_row(*m.column, it), c);
                return true;
            }
    return false;
}

//-----------------------------------------------------------------------------
// SplitView
//-----------------------------------------------------------------------------

namespace {

// Once a frame, before the screen is built: has a pane asked for something new
// since the panes were last placed? A handler that writes
// `rail.SplitView.preferredWidth` changes nothing the control's own bindings
// watch, so this is how the control finds out.
void split_poll()
{
    // Scratch kept across frames: this runs for every SplitView every frame,
    // and both helpers clear their output themselves.
    static std::vector<Item*> panes;
    static std::vector<float> ask;
    for (size_t i = 0; i < splits().size(); ++i)
    {
        SplitEntry& s = splits()[i];
        if (!s.box || !s.replace || !s.ready)
            continue;
        kids_of(*s.box, panes);
        ask_of(panes, s.horizontal, ask);
        if (ask != s.asked)
        {
            split_place(s.owner, *s.box, s.handles, s.horizontal, s.handle_px, s.scale);
            s.replace(s.owner);
        }
    }
}

} // namespace

void split_hook(void* owner, void (*replace)(void*))
{
    split_entry(owner).replace = replace;
    add_frame_task_hook(&split_poll);
}

void split_mirror(void* owner, bool mirrored)
{
    split_entry(owner).mirrored = mirrored;
}

void split_reset(void* owner)
{
    for (SplitEntry& s : splits())
        if (s.owner == owner)
        {
            s.size.clear();
            s.asked.clear();
            s.ready  = false;
            s.grab_i = -1;
            s.grab_j = -1;
            return;
        }
}

void split_drop(void* owner)
{
    std::vector<SplitEntry>& v = splits();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].owner == owner)
        {
            v.erase(v.begin() + (long)i);
            return;
        }
}

int split_place(void* owner, Item& box, Item* handles, bool horizontal, float handle_px, float scale)
{
    std::vector<Item*> panes;
    kids_of(box, panes);
    const size_t n = panes.size();
    SplitEntry&  s = split_entry(owner);
    s.box        = &box;
    s.handles    = handles;
    s.horizontal = horizontal;
    s.handle_px  = handle_px;
    // The window on a monitor of another DPI: the sizes a drag left are the
    // same share of the box there, not the same pixels.
    if (scale > 0.0f && s.scale != scale)
    {
        if (s.scale > 0.0f)
        {
            const float k = scale / s.scale;
            for (float& v : s.size)
                v *= k;
            s.grab_a *= k;
            s.grab_b *= k;
            // What each pane asked is in pixels too (the two flags after
            // them are not): at the new scale it asks the same, which is no
            // pane asking for something new -- that would put a dragged
            // pane back to what it asks.
            for (size_t i = 0; i + kAsk <= s.asked.size(); i += kAsk)
                for (size_t j = 0; j < 3; ++j)
                    if (s.asked[i + j] > 0.0f)
                        s.asked[i + j] *= k;
        }
        s.scale = scale;
    }

    // A pane that is not shown takes no room, and there is no handle of its
    // own: handle i sits between pane i and the NEXT SHOWN pane, so two shown
    // panes with a hidden one between them still have a handle between them,
    // as SplitView keeps one between each pair of visible items.
    std::vector<char> shown(n);
    size_t            nshown = 0, nhandles = 0;
    for (size_t i = 0; i < n; ++i)
    {
        shown[i] = panes[i]->visible ? 1 : 0;
        nshown += (size_t)shown[i];
    }
    // Whether anything after pane i is shown: handle i is there exactly when
    // pane i is shown and something follows it to share a boundary with.
    std::vector<char> later(n, 0);
    {
        char any = 0;
        for (size_t i = n; i-- > 0;)
        {
            later[i] = any;
            any      = (char)(any || shown[i]);
        }
    }
    for (size_t i = 0; i + 1 < n; ++i)
        if (shown[i] && later[i])
            ++nhandles;

    const float room = (horizontal ? box.frame.w : box.frame.h) - handle_px * (float)nhandles;
    if (n == 0 || room <= 0.0f)
        return (int)n;

    const int          fill = fill_pane(panes, horizontal);
    std::vector<float> ask;
    ask_of(panes, horizontal, ask);

    // First time, or a pane added or taken away: share the room out by what
    // each pane asks for, and evenly between the ones that ask for nothing.
    if (!s.ready || s.size.size() != n)
    {
        s.size.assign(n, 0.0f);
        float taken = 0.0f;
        int   free_ones = 0;
        for (size_t i = 0; i < n; ++i)
        {
            if (!shown[i])
                continue;
            const float w = ask[i * kAsk];
            if (w > 0.0f)
            {
                s.size[i] = w;
                taken += w;
            }
            else
            {
                ++free_ones;
            }
        }
        const float rest = room - taken;
        const float each = free_ones > 0 ? (rest > 0.0f ? rest / (float)free_ones : 0.0f) : 0.0f;
        for (size_t i = 0; i < n; ++i)
            if (shown[i] && ask[i * kAsk] <= 0.0f)
                s.size[i] = each;
        s.ready = true;
    }
    else if (s.asked.size() == ask.size())
    {
        // A pane that asks for something new is given it, and the pane that
        // fills takes up the difference below. One that was hidden and is shown
        // again starts over from what it asks, or from an even share.
        for (size_t i = 0; i < n; ++i)
        {
            if (!shown[i])
                continue;
            const float w = ask[i * kAsk];
            // So does one that has just stopped being the pane that fills
            // (the last pane, filling while no pane says so, hidden and shown
            // again): it held all the room the hidden one gave up.
            const bool was_fill = s.asked[i * kAsk + 3] > 0.5f;
            if (s.asked[i * kAsk + 4] < 0.5f || (was_fill && fill != (int)i))
                s.size[i] = w > 0.0f ? w : (fill == (int)i ? 0.0f : room / (float)nshown);
            // (Not to the last bit: after a change of scale what was asked
            // is the old pixels times the ratio.)
            else if (w > 0.0f && fabsf(w - s.asked[i * kAsk]) > 0.01f + 1.0e-4f * w)
                s.size[i] = w;
        }
    }
    s.asked = ask;

    // Nothing is left outside what a pane will take.
    for (size_t i = 0; i < n; ++i)
    {
        if (!shown[i])
        {
            s.size[i] = 0.0f;
            continue;
        }
        const float lo = least(*panes[i], horizontal);
        const float hi = fmaxf(lo, most(*panes[i], horizontal));
        s.size[i] = fmaxf(lo, fminf(s.size[i], hi));
    }

    // Whatever the sizes are, they add up to the room there is: a resize moves
    // the pane that fills by all of it, or -- with none that fills -- every
    // pane by its share, so nothing is left over and nothing overflows.
    float total = 0.0f;
    for (size_t i = 0; i < n; ++i)
        total += s.size[i];
    if (total <= 0.0f)
    {
        for (size_t i = 0; i < n; ++i)
            if (shown[i])
            {
                const float lo = least(*panes[i], horizontal);
                const float hi = fmaxf(lo, most(*panes[i], horizontal));
                s.size[i] = fmaxf(lo, fminf(room / (float)nshown, hi));
            }
    }
    else if (total < room - 0.5f || total > room + 0.5f)
    {
        float diff = room - total;
        if (fill >= 0 && shown[(size_t)fill])
        {
            const Item& f  = *panes[(size_t)fill];
            const float lo = least(f, horizontal);
            const float hi = fmaxf(lo, most(f, horizontal));
            const float to = fmaxf(lo, fminf(s.size[(size_t)fill] + diff, hi));
            diff -= to - s.size[(size_t)fill];
            s.size[(size_t)fill] = to;
        }
        // The pane that fills is at its limit: the rest goes to the others,
        // each inside its own limits. What none can take is left over -- a
        // gap, or panes past the end -- rather than a pane outside what it
        // said it would take, as SplitView leaves it.
        if (diff < -0.5f || diff > 0.5f)
            split_share_out(s.size, panes, shown, fill, horizontal, diff);
    }

    std::vector<Item*> bars;
    if (handles)
        kids_of(*handles, bars);

    // Right to left the panes of a row run from the box's right-hand edge
    // (split_mirror): each is placed as far from that edge as it would be
    // from the left one.
    const bool  flip  = horizontal && s.mirrored;
    const float box_w = box.frame.w;

    float at = 0.0f;
    for (size_t i = 0; i < n; ++i)
    {
        Item& p = *panes[i];
        if (shown[i])
        {
            if (horizontal)
            {
                p.x = flip ? box_w - at - s.size[i] : at;
                p.y = 0.0f;
                p.w_mode = SizeMode::Affine;
                p.w_frac = 0.0f;
                p.w_off  = s.size[i];
                p.h_mode = SizeMode::Fill;
            }
            else
            {
                p.x = 0.0f;
                p.y = at;
                p.h_mode = SizeMode::Affine;
                p.h_frac = 0.0f;
                p.h_off  = s.size[i];
                p.w_mode = SizeMode::Fill;
            }
            at += s.size[i];
            relayout(&p);   // written here, not by a binding
        }

        // The handle after this pane, when there is one to put there.
        if (i + 1 < n && i < bars.size())
        {
            Item& h = *bars[i];
            h.visible = shown[i] && later[i];
            if (h.visible)
            {
                if (horizontal)
                {
                    h.x = flip ? box_w - at - handle_px : at;
                    h.y = 0.0f;
                    h.w_mode = SizeMode::Affine;
                    h.w_frac = 0.0f;
                    h.w_off  = handle_px;
                    h.h_mode = SizeMode::Fill;
                }
                else
                {
                    h.x = 0.0f;
                    h.y = at;
                    h.h_mode = SizeMode::Affine;
                    h.h_frac = 0.0f;
                    h.h_off  = handle_px;
                    h.w_mode = SizeMode::Fill;
                }
                at += handle_px;
            }
            relayout(&h);
        }
    }
    return (int)n;
}

void split_grab(void* owner, Item& box, int i)
{
    std::vector<Item*> panes;
    kids_of(box, panes);
    SplitEntry& s = split_entry(owner);
    s.grab_i = -1;
    s.grab_j = -1;
    if (i < 0 || (size_t)i >= panes.size() || s.size.size() != panes.size() ||
        !panes[(size_t)i]->visible)
        return;

    // The pane on the handle's other side: the next SHOWN one. A hidden pane
    // between takes no room and gives none up.
    int j = -1;
    for (size_t k = (size_t)i + 1; k < panes.size(); ++k)
        if (panes[k]->visible)
        {
            j = (int)k;
            break;
        }
    if (j < 0)
        return;

    s.grab_i = i;
    s.grab_j = j;
    s.grab_a = s.size[(size_t)i];
    s.grab_b = s.size[(size_t)j];
}

void split_drag(void* owner, Item& box, int i, float d, bool horizontal, float handle_px)
{
    (void)handle_px;
    std::vector<Item*> panes;
    kids_of(box, panes);
    SplitEntry& s = split_entry(owner);
    const int   j = s.grab_j;
    if (i < 0 || s.grab_i != i || j <= i || (size_t)j >= panes.size() ||
        s.size.size() != panes.size())
        return;

    // From where the two panes were when the handle was grabbed, not from
    // where this call left them: `d` is the whole distance the finger has
    // come since then, and adding it again on every move would run away.
    Item&       pa    = *panes[(size_t)i];
    Item&       pb    = *panes[(size_t)j];
    const float a_min = least(pa, horizontal);
    const float b_min = least(pb, horizontal);
    const float total = s.grab_a + s.grab_b;
    float       a     = s.grab_a + d;
    a = fmaxf(fmaxf(a_min, total - most(pb, horizontal)),
              fminf(a, fminf(total - b_min, most(pa, horizontal))));
    s.size[(size_t)i] = a;
    s.size[(size_t)j] = total - a;

    // What the panes were dragged to is what they now ask for
    // SplitView writes it back to preferredWidth: a screen that reads it sees
    // the size, and one that writes the same number again it had before the
    // drag is understood to mean it. A pane that fills asks for nothing.
    const int fill = fill_pane(panes, horizontal);
    const int at[2] = { i, j };
    for (int k : at)
        if (k != fill)
            if (LayoutAttached* L = panes[(size_t)k]->layout)
            {
                float& pref = horizontal ? L->pref_w : L->pref_h;
                // What it said before the first move, for its binding to be
                // told from a new wish (bound_preferred()).
                if (s.scale > 0.0f)
                {
                    if (L->drag_scale != s.scale || pref != L->drag_to)
                        L->drag_from = pref;
                    L->drag_to    = s.size[(size_t)k];
                    L->drag_scale = s.scale;
                }
                pref = s.size[(size_t)k];
            }
    ask_of(panes, horizontal, s.asked);
}

} // namespace dil
