"""Second pass: which tree a layer is read in is decided by
where the control that opened it lives -- inside the root being walked, or
inside a layer already taken (a submenu) -- not by input session, which the
preview's two trees and the test harness each set differently. Kept as the
record of the edit; run once from the repo root."""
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
('''    // What a screen reader is shown of this layer (dil_a11y.cpp):
    // the tree it holds for the frames whose session is `session` -- the
    // frames it was opened from -- or null (nothing open, another window's, or a
    // Window, which is a window of its own and walked as one). `modal`: nothing
    // under it can be reached while it is up. `shift`: what to add to its items'
    // frames to put them in that session's window (a popup in a window of its
    // own lays them out in that window). `opener`: the control it came from,
    // where accessibility focus goes back to when it closes.
    virtual const Item* a11y_tree(const void* session, bool& modal, Vec2& shift, const Item*& opener) const
    {
        (void)session;''', '''    // What a screen reader is shown of this layer (dil_a11y.cpp):
    // the tree it holds, or null (nothing open, or a Window, which is a window
    // of its own and walked as one). `modal`: nothing under it can be reached
    // while it is up. `shift`: what to add to its items' frames to put them in
    // the opener's window (a popup in a window of its own lays them out in
    // that window). `opener`: the control it came from -- which tree it is read
    // in, and where accessibility focus goes back to when it closes.
    virtual const Item* a11y_tree(bool& modal, Vec2& shift, const Item*& opener) const
    {'''),
('''// The shown layers' trees for a screen reader in `session`'s frames, bottom
// up (OverlayLayer::a11y_tree): what dil::a11y::tree() appends after the page.''', '''// The shown layers' trees for a screen reader reading `root`, bottom up
// (OverlayLayer::a11y_tree): each whose opener is inside `root`, or inside a
// layer already taken -- a submenu's menu. What dil::a11y::tree() appends
// after the page.'''),
('''void a11y_layers(const void* session, std::vector<A11yLayer>& out);''',
 '''void a11y_layers(const Item& root, std::vector<A11yLayer>& out);'''),
])

patch('dil/runtime/dil_input.cpp', [
('''void a11y_layers(const void* session, std::vector<A11yLayer>& out)
{
    for (const OverlayLayer* l : layers())
    {
        A11yLayer a;
        a.layer = l;
        a.tree  = l->a11y_tree(session, a.modal, a.shift, a.opener);
        if (a.tree)
            out.push_back(a);
    }
}''', '''void a11y_layers(const Item& root, std::vector<A11yLayer>& out)
{
    auto within = [](const Item* it, const Item* tree) {
        for (; it; it = it->parent)
            if (it == tree)
                return true;
        return false;
    };
    for (const OverlayLayer* l : layers())
    {
        A11yLayer a;
        a.layer = l;
        a.tree  = l->a11y_tree(a.modal, a.shift, a.opener);
        if (!a.tree)
            continue;
        bool mine = within(a.opener, &root);
        for (const A11yLayer& below : out)
            mine = mine || within(a.opener, below.tree);
        if (mine)
            out.push_back(a);
    }
}'''),
])

patch('dil/runtime/dil_popup.h', [
('''    const Item* a11y_tree(const void* session, bool& modal, Vec2& shift, const Item*& opener) const override;''',
 '''    const Item* a11y_tree(bool& modal, Vec2& shift, const Item*& opener) const override;'''),
])

patch('dil/runtime/dil_popup.cpp', [
('''const Item* Popup::a11y_tree(const void* session, bool& is_modal, Vec2& shift, const Item*& opener) const
{
    if (!open_ || !content || !claimed_ || own_window_ || session_ != session)
        return nullptr;''', '''const Item* Popup::a11y_tree(bool& is_modal, Vec2& shift, const Item*& opener) const
{
    if (!open_ || !content || own_window_)
        return nullptr;'''),
])

patch('dil/runtime/dil_a11y.h', [
('''// own, topmost last. While a modal one is up, the page and every layer under
// it are left out, so swiping cannot leave it. `session` is the frames' input
// session the tree is for: null for the main window, a Window's own for a
// Window's content (dil_window.h).
std::vector<Node> tree(Item& root, const void* session = nullptr);''', '''// own, topmost last -- each one opened from inside `root` (a Window's content
// reads its own). While a modal one is up, the page and every layer under it
// are left out, so swiping cannot leave it.
std::vector<Node> tree(Item& root);'''),
('''bool rebuild(Item& root, std::vector<Node>& out, const void* session = nullptr);

// The same, saying which pane opened or closed and where focus belongs.
bool rebuild(Item& root, std::vector<Node>& out, Change& change, const void* session = nullptr);''',
 '''bool rebuild(Item& root, std::vector<Node>& out);

// The same, saying which pane opened or closed and where focus belongs.
bool rebuild(Item& root, std::vector<Node>& out, Change& change);'''),
])

patch('dil/runtime/dil_a11y.cpp', [
('''std::vector<Node> tree(Item& root, const void* session)
{
    std::vector<Node> out;
    std::vector<overlay::A11yLayer> layers;
    overlay::a11y_layers(session, layers);''', '''std::vector<Node> tree(Item& root)
{
    std::vector<Node> out;
    std::vector<overlay::A11yLayer> layers;
    overlay::a11y_layers(root, layers);'''),
('''bool rebuild(Item& root, std::vector<Node>& out, const void* session)
{
    Change ignored;
    return rebuild(root, out, ignored, session);
}

bool rebuild(Item& root, std::vector<Node>& out, Change& change, const void* session)
{
    change = Change{};
    std::vector<Node> fresh = tree(root, session);''', '''bool rebuild(Item& root, std::vector<Node>& out)
{
    Change ignored;
    return rebuild(root, out, ignored);
}

bool rebuild(Item& root, std::vector<Node>& out, Change& change)
{
    change = Change{};
    std::vector<Node> fresh = tree(root);'''),
])
print('patched')
