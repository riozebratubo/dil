"""The accessibility walk reaches dil::overlay's layers --
open popups, menus, drawers -- appended after the page, topmost last, with
everything under a modal one left out, and says when a pane opened or closed
and where accessibility focus belongs. Kept as the record of the edit; run once
from the repo root."""
import sys

def patch(path, pairs):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for a, b in pairs:
        a = a.replace('\n', nl)
        b = b.replace('\n', nl)
        if s.count(a) != 1:
            sys.exit(f'{path}: {s.count(a)} matches for {a[:70]!r}')
        s = s.replace(a, b)
    open(path, 'w', encoding='utf-8', newline='').write(s)

patch('dil/runtime/dil_input.h', [
('''    virtual const Item* tree(const void*& surface, const void*& keys, bool& own) const
    {''', '''    // What a screen reader is shown of this layer (dil_a11y.cpp):
    // the tree it holds for the frames whose session is `session` -- the
    // frames it was opened from -- or null (nothing open, another window's, or a
    // Window, which is a window of its own and walked as one). `modal`: nothing
    // under it can be reached while it is up. `shift`: what to add to its items'
    // frames to put them in that session's window (a popup in a window of its
    // own lays them out in that window). `opener`: the control it came from,
    // where accessibility focus goes back to when it closes.
    virtual const Item* a11y_tree(const void* session, bool& modal, Vec2& shift, const Item*& opener) const
    {
        (void)session;
        (void)modal;
        (void)shift;
        (void)opener;
        return nullptr;
    }

    virtual const Item* tree(const void*& surface, const void*& keys, bool& own) const
    {'''),
('''// After the component has painted: dil::end() calls it.
void paint(const Ctx& c);''', '''// After the component has painted: dil::end() calls it.
void paint(const Ctx& c);

// The shown layers' trees for a screen reader in `session`'s frames, bottom
// up (OverlayLayer::a11y_tree): what dil::a11y::tree() appends after the page.
struct A11yLayer
{
    const OverlayLayer* layer  = nullptr;
    const Item*         tree   = nullptr;
    bool                modal  = false;
    Vec2                shift{ 0.0f, 0.0f };
    const Item*         opener = nullptr;
};
void a11y_layers(const void* session, std::vector<A11yLayer>& out);'''),
])

patch('dil/runtime/dil_input.cpp', [
('''void show(OverlayLayer* layer)
{''', '''void a11y_layers(const void* session, std::vector<A11yLayer>& out)
{
    for (const OverlayLayer* l : layers())
    {
        A11yLayer a;
        a.layer = l;
        a.tree  = l->a11y_tree(session, a.modal, a.shift, a.opener);
        if (a.tree)
            out.push_back(a);
    }
}

void show(OverlayLayer* layer)
{'''),
])

patch('dil/runtime/dil_popup.h', [
('''    const Item* tree(const void*& surface, const void*& keys, bool& own) const override;

private:''', '''    const Item* tree(const void*& surface, const void*& keys, bool& own) const override;
    const Item* a11y_tree(const void* session, bool& modal, Vec2& shift, const Item*& opener) const override;

private:'''),
])

patch('dil/runtime/dil_popup.cpp', [
('''bool Popup::pressed_elsewhere(const Ctx& c, Vec2 p)
{''', '''// A Window's layer is not read here: it is a window of its own, with a tree
// of its own. Every other open one is, modal or not (E's
// answer: a tooltip and a non-modal drawer too).
const Item* Popup::a11y_tree(const void* session, bool& is_modal, Vec2& shift, const Item*& opener) const
{
    if (!open_ || !content || !claimed_ || own_window_ || session_ != session)
        return nullptr;
    is_modal = modal;
    // In a window of its own its content is laid out in that window, from
    // window_pad() in; frame() is where that is in the opener's window.
    shift  = surface_ ? Vec2(frame_.x - content->frame.x, frame_.y - content->frame.y) : Vec2(0.0f, 0.0f);
    opener = origin ? origin : anchor;
    return content;
}

bool Popup::pressed_elsewhere(const Ctx& c, Vec2 p)
{'''),
])

patch('dil/runtime/dil_a11y.h', [
('''    bool           focused   = false;   // keys reach it (Item::active_focus())
    Rect           bounds{};            // screen pixels -- Item::frame's own space

    std::vector<int> children;
};''', '''    bool           focused   = false;   // keys reach it (Item::active_focus())
    Rect           bounds{};            // screen pixels -- Item::frame's own space

    std::vector<int> children;

    // Where it came from, for the walk's own bookkeeping (not compared, never
    // dereferenced by a host): the item, and for a node in an overlay layer
    // the layer and the control that opened it.
    const Item*  item   = nullptr;
    const void*  layer  = nullptr;
    const Item*  opener = nullptr;
};

// What changed in the panes a screen reader moves between, from one rebuild to
// the next: a popup, menu or drawer opened -- `focus` is its
// first node, which accessibility focus should move to, and `pane` what to
// announce -- or the top one closed, and `focus` is the node of the control
// that opened it. -1: leave focus where it is.
struct Change
{
    bool        opened = false;
    bool        closed = false;
    int         focus  = -1;
    std::string pane;
};'''),
('''// A component's whole popup/overlay layer (Popup, Menu, Drawer) is not
// walked -- it is not reachable through child_list() at all, since an
// overlay item is drawn through dil::overlay rather than held by its written
// parent. A known gap.
std::vector<Node> tree(Item& root);

// Rebuilds from `root`; returns true when the result differs from what was
// in `out` (node count, order, any name/description/role/state -- not bounds
// alone, which move every time something scrolls and would otherwise thrash
// a host into re-announcing the same controls). `out` is replaced either way.
bool rebuild(Item& root, std::vector<Node>& out);''', '''// What is open over the page -- a Popup, Menu, Drawer, ToolTip, a combo
// box's list, each a tree dil::overlay draws rather than one its written
// parent holds -- comes after the page, each layer's nodes as roots of their
// own, topmost last. While a modal one is up, the page and every layer under
// it are left out, so swiping cannot leave it. `session` is the frames' input
// session the tree is for: null for the main window, a Window's own for a
// Window's content (dil_window.h).
std::vector<Node> tree(Item& root, const void* session = nullptr);

// Rebuilds from `root`; returns true when the result differs from what was
// in `out` (node count, order, any name/description/role/state -- not bounds
// alone, which move every time something scrolls and would otherwise thrash
// a host into re-announcing the same controls). `out` is replaced either way.
bool rebuild(Item& root, std::vector<Node>& out, const void* session = nullptr);

// The same, saying which pane opened or closed and where focus belongs.
bool rebuild(Item& root, std::vector<Node>& out, Change& change, const void* session = nullptr);'''),
])

patch('dil/runtime/dil_a11y.cpp', [
('''#include "dil/runtime/dil_a11y.h"
''', '''#include "dil/runtime/dil_a11y.h"
#include "dil/runtime/dil_input.h"
'''),
('''void walk(Item& it, int parent, std::vector<Node>& out)
{
    if (!it.laid_out())
        return;
''', '''void walk(Item& it, int parent, std::vector<Node>& out, const void* layer = nullptr, Vec2 shift = Vec2(0.0f, 0.0f),
          const Item* opener = nullptr)
{
    if (!it.laid_out())
        return;
'''),
('''        n.focused     = it.active_focus();
        n.bounds      = it.frame;
        out.push_back(std::move(n));''', '''        n.focused     = it.active_focus();
        n.bounds      = it.frame;
        n.bounds.x   += shift.x;
        n.bounds.y   += shift.y;
        n.item        = &it;
        n.layer       = layer;
        n.opener      = opener;
        out.push_back(std::move(n));'''),
('''            if (k)
                walk(*k, here, out);
}

} // namespace

std::vector<Node> tree(Item& root)
{
    std::vector<Node> out;
    walk(root, -1, out);
    return out;
}

bool rebuild(Item& root, std::vector<Node>& out)
{
    std::vector<Node> fresh = tree(root);
''', '''            if (k)
                walk(*k, here, out, layer, shift, opener);
}

// The node standing for `it`, or for the nearest item holding it that has
// one: where focus goes back to when what `it` opened closes.
int node_of(const std::vector<Node>& nodes, const Item* it)
{
    for (; it; it = it->parent)
        for (size_t i = 0; i < nodes.size(); ++i)
            if (nodes[i].item == it && !nodes[i].layer)
                return (int)i;
    return -1;
}

} // namespace

std::vector<Node> tree(Item& root, const void* session)
{
    std::vector<Node> out;
    std::vector<overlay::A11yLayer> layers;
    overlay::a11y_layers(session, layers);

    // Under the topmost modal layer nothing can be reached.
    size_t from = 0;
    bool   page = true;
    for (size_t i = layers.size(); i-- > 0;)
        if (layers[i].modal)
        {
            from = i;
            page = false;
            break;
        }
    if (page)
        walk(root, -1, out);
    for (size_t i = from; i < layers.size(); ++i)
        walk(const_cast<Item&>(*layers[i].tree), -1, out, layers[i].layer, layers[i].shift, layers[i].opener);
    return out;
}

bool rebuild(Item& root, std::vector<Node>& out, const void* session)
{
    Change ignored;
    return rebuild(root, out, ignored, session);
}

bool rebuild(Item& root, std::vector<Node>& out, Change& change, const void* session)
{
    change = Change{};
    std::vector<Node> fresh = tree(root, session);

    // The topmost layer before and after: a new one is a pane opened, its
    // first node where focus goes; one gone is a pane closed, focus back on
    // what opened it.
    const void* was_top = nullptr;
    const Item* was_opener = nullptr;
    for (const Node& n : out)
        if (n.layer)
        {
            was_top    = n.layer;
            was_opener = n.opener;
        }
    const void* top = nullptr;
    int         first = -1;
    for (size_t i = 0; i < fresh.size(); ++i)
        if (fresh[i].layer && fresh[i].layer != top)
        {
            top   = fresh[i].layer;
            first = (int)i;
        }
    if (top && top != was_top)
    {
        bool known = false;   // a layer that was under another and is on top again
        for (const Node& n : out)
            known = known || n.layer == top;
        if (!known)
        {
            change.opened = true;
            change.focus  = first;
            change.pane   = fresh[(size_t)first].name;
        }
    }
    if (!change.opened && was_top && top != was_top)
    {
        bool still = false;
        for (const Node& n : fresh)
            still = still || n.layer == was_top;
        if (!still)
        {
            change.closed = true;
            change.focus  = node_of(fresh, was_opener);
        }
    }
'''),
])
print('patched')
