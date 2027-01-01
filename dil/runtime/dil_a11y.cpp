#include "dil/runtime/dil_a11y.h"
#include "dil/runtime/dil_focus.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_toast.h"

#include <math.h>

#include <map>

namespace dil {
namespace a11y {

namespace {

bool actionable(AccessibleRole role)
{
    switch (role)
    {
    case AccessibleRole::Button:
    case AccessibleRole::CheckBox:
    case AccessibleRole::RadioButton:
    case AccessibleRole::Switch:
    case AccessibleRole::ComboBox:
    case AccessibleRole::Link:
    case AccessibleRole::PageTab:
    case AccessibleRole::MenuItem:
        return true;
    default:
        return false;
    }
}

// Whether `r` shows inside the clip at all. An item with no size of its own
// (an Item holding children that reach outside it) is never ruled out by it.
bool inside(const Rect& r, const Rect& clip)
{
    if (r.w <= 0.0f || r.h <= 0.0f)
        return true;
    return r.x < clip.x + clip.w && r.x + r.w > clip.x && r.y < clip.y + clip.h && r.y + r.h > clip.y;
}

Rect meet(const Rect& a, const Rect& b)
{
    const float x0 = a.x > b.x ? a.x : b.x;
    const float y0 = a.y > b.y ? a.y : b.y;
    const float x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    const float y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return { x0, y0, x1 > x0 ? x1 - x0 : 0.0f, y1 > y0 ? y1 - y0 : 0.0f };
}

const Rect kEverywhere{ -1e30f, -1e30f, 2e30f, 2e30f };

// Depth-first, parents before children -- child_list() already gives items
// in the order the layout places them, which is screen (and swipe) order.
// Only what is on the screen: a page a StackLayout is not showing (shows()),
// and whatever a clipping parent cuts off whole -- a SwipeView's other pages,
// the rows a list has scrolled away -- are not there for a screen reader,
// as Android leaves out views that are not visible to the user.
//
// `turned`: the item, or something holding it, is scaled or turned, so where
// it is on the screen is not where its frame says.
void walk(Item& it, int parent, std::vector<Node>& out, const void* layer = nullptr, Vec2 shift = Vec2(0.0f, 0.0f),
          const Item* opener = nullptr, Rect clip = kEverywhere, bool turned = false)
{
    if (!it.laid_out() || !inside(it.frame, clip))
        return;
    if (it.clips())
        clip = meet(clip, it.frame);
    turned = turned || it.transformed();

    int here = parent;
    if (const AccessibleAttached* a = it.accessible)
    {
        if (a->ignored || a->covered)
            return;

        Node n;
        n.parent      = parent;
        n.role        = a->role;
        n.name        = a->name;
        n.description = a->description;
        // Said once: a box with no label is called by its value, which is its
        // description too (ComboBox).
        if (n.description == n.name)
            n.description.clear();
        n.checkable   = a->checkable;
        n.checked     = a->checked;
        n.enabled     = it.effective_enabled();
        n.clickable   = a->checkable || actionable(a->role);
        n.adjustable  = a->role == AccessibleRole::Slider;
        n.focused     = it.active_focus();
        // What of it shows, as Android reports a view's bounds: a row half
        // scrolled out under a tool bar had its whole frame here, and every
        // host activates a node by a tap in the middle of its bounds -- the
        // middle of such a row is under the bar, so a screen reader's double
        // tap on the row pressed the bar's button instead (and its focus box
        // was drawn over the bar). Review 2026-11-13g.
        n.bounds      = it.frame.w > 0.0f && it.frame.h > 0.0f ? meet(it.frame, clip) : it.frame;
        // ...and where that is on the screen: under a `scale` or a `rotation`
        // (its own or a holder's) the box round its four corners as they are
        // drawn. A button in a holder scaled to twice its size had the bounds
        // of the button unscaled, and the tap in their middle missed it.
        if (turned)
            n.bounds = it.drawn(n.bounds);
        n.bounds.x   += shift.x;
        n.bounds.y   += shift.y;
        n.item        = &it;
        n.layer       = layer;
        n.opener      = opener;
        out.push_back(std::move(n));
        here = (int)out.size() - 1;
        if (parent >= 0)
            out[(size_t)parent].children.push_back(here);
    }

    if (const std::vector<Item*>* kids = it.child_list())
        for (Item* k : *kids)
            if (k && it.shows(k))
                walk(*k, here, out, layer, shift, opener, clip, turned);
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

namespace {

// The walk, and the layers it found -- every open one, those a modal layer
// hides included, which rebuild() needs to tell a pane closed from one covered.
std::vector<Node> tree_with(Item& root, std::vector<overlay::A11yLayer>& layers)
{
    std::vector<Node> out;
    overlay::a11y_layers(root, layers);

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
    // Nothing outside the window: a shut Drawer keeps its panel laid out just
    // past the edge, and a BottomSheet taller than a short window runs off
    // its bottom. Their rows were nodes no one could see, and a tap in the
    // middle of one lands outside the window (controls audit 2027-01-01g).
    const Rect window = root.frame.w > 0.0f && root.frame.h > 0.0f ? root.frame : kEverywhere;
    if (page)
        walk(root, -1, out, nullptr, Vec2(0.0f, 0.0f), nullptr, window);
    for (size_t i = from; i < layers.size(); ++i)
    {
        // A layer's frames are its own; `shift` takes them to the screen.
        Rect clip = window;
        clip.x -= layers[i].shift.x;
        clip.y -= layers[i].shift.y;
        walk(const_cast<Item&>(*layers[i].tree), -1, out, layers[i].layer, layers[i].shift, layers[i].opener, clip);
    }
    return out;
}

// The layers each caller's tree last had, by the vector it keeps the tree in:
// a backend rebuilds into the same one every time.
std::map<const std::vector<Node>*, std::vector<overlay::A11yLayer>>& last_layers()
{
    static std::map<const std::vector<Node>*, std::vector<overlay::A11yLayer>> m;
    return m;
}

} // namespace

std::vector<Node> tree(Item& root)
{
    std::vector<overlay::A11yLayer> layers;
    return tree_with(root, layers);
}

bool rebuild(Item& root, std::vector<Node>& out)
{
    Change ignored;
    return rebuild(root, out, ignored);
}

bool rebuild(Item& root, std::vector<Node>& out, Change& change)
{
    change = Change{};
    std::vector<overlay::A11yLayer> layers;
    std::vector<Node>               fresh = tree_with(root, layers);
    std::vector<overlay::A11yLayer>& was  = last_layers()[&out];

    // The topmost layer before and after. The old top gone from the layers is
    // a pane closed, focus back on what opened it -- checked first, so what
    // shows again under it is not taken for a pane opening. A top that was
    // not open before is a pane opened, focus on its first node.
    const void* top     = layers.empty() ? nullptr : layers.back().layer;
    const void* was_top = was.empty() ? nullptr : was.back().layer;
    auto open_in = [](const std::vector<overlay::A11yLayer>& v, const void* l) {
        for (const overlay::A11yLayer& a : v)
            if (a.layer == l)
                return true;
        return false;
    };
    if (was_top && !open_in(layers, was_top))
    {
        change.closed = true;
        change.focus  = node_of(fresh, was.back().opener);
    }
    else if (top && !open_in(was, top))
    {
        change.opened = true;
        for (size_t i = 0; i < fresh.size(); ++i)
            if (fresh[i].layer == top)
            {
                change.focus = (int)i;
                change.pane  = fresh[i].name;
                break;
            }
    }
    was = layers;

    // An alert that is new, or says something new: the same item with the
    // same text in the last tree has been said already.
    for (const Node& f : fresh)
    {
        if (f.role != AccessibleRole::AlertMessage || f.name.empty())
            continue;
        bool said = false;
        for (const Node& o : out)
            if (o.item == f.item && o.role == AccessibleRole::AlertMessage && o.name == f.name)
            {
                said = true;
                break;
            }
        if (!said)
            change.announce += (change.announce.empty() ? "" : ". ") + f.name;
    }
    // A Toast.show() toast is drawn by dil::end(), no node of any tree: it is
    // said as it comes on screen, as Android says its system toast.
    const std::string toast_text = toast::take_announcement();
    if (!toast_text.empty())
        change.announce += (change.announce.empty() ? "" : ". ") + toast_text;

    bool same = fresh.size() == out.size();
    for (size_t i = 0; same && i < fresh.size(); ++i)
        same = fresh[i].parent      == out[i].parent &&
               fresh[i].role        == out[i].role &&
               fresh[i].name        == out[i].name &&
               fresh[i].description == out[i].description &&
               fresh[i].checkable   == out[i].checkable &&
               fresh[i].checked     == out[i].checked &&
               fresh[i].enabled     == out[i].enabled &&
               fresh[i].clickable   == out[i].clickable &&
               fresh[i].adjustable  == out[i].adjustable &&
               fresh[i].children    == out[i].children;

    // Where they are counts too, to the pixel a host is handed (Android packs
    // ints): with the same nodes moved -- a list scrolled by less than a row,
    // a page that slid in -- "unchanged" left TalkBack's focus box and
    // explore-by-touch on the old rectangles (review 2026-11-02h).
    if (same)
    {
        auto px = [](float v) { return (long)lroundf(v); };
        for (size_t i = 0; i < fresh.size() && !change.moved; ++i)
        {
            const Rect &a = fresh[i].bounds, &b = out[i].bounds;
            change.moved = px(a.x) != px(b.x) || px(a.y) != px(b.y) || px(a.x + a.w) != px(b.x + b.w) ||
                           px(a.y + a.h) != px(b.y + b.h);
        }
    }

    out = std::move(fresh);
    // Something to say is a change too: a host pushes nothing for a tree that
    // is the same, and a toast over an unchanged screen would go unsaid.
    return !same || change.moved || !change.announce.empty();
}

const char* android_class_name(AccessibleRole role)
{
    switch (role)
    {
    case AccessibleRole::Button:       return "android.widget.Button";
    case AccessibleRole::CheckBox:     return "android.widget.CheckBox";
    case AccessibleRole::RadioButton:  return "android.widget.RadioButton";
    case AccessibleRole::Switch:       return "android.widget.Switch";
    case AccessibleRole::StaticText:   return "android.widget.TextView";
    case AccessibleRole::EditableText: return "android.widget.EditText";
    case AccessibleRole::Image:        return "android.widget.ImageView";
    case AccessibleRole::Slider:       return "android.widget.SeekBar";
    case AccessibleRole::ProgressBar:  return "android.widget.ProgressBar";
    case AccessibleRole::ComboBox:     return "android.widget.Spinner";
    case AccessibleRole::Link:         return "android.widget.TextView";
    case AccessibleRole::Header:       return "android.widget.TextView";
    case AccessibleRole::ListItem:     return "android.widget.TextView";
    case AccessibleRole::AlertMessage: return "android.widget.TextView";
    // Android has no class for a tab or a menu's row: a button is what its
    // own are. A dialog and a list have theirs.
    case AccessibleRole::PageTab:      return "android.widget.Button";
    case AccessibleRole::MenuItem:     return "android.widget.Button";
    case AccessibleRole::Dialog:       return "android.app.Dialog";
    case AccessibleRole::List:         return "android.widget.ListView";
    default:                           return "android.view.View";
    }
}

bool adjust_item(const Ctx& c, Item& root, const void* item, int dir)
{
    // Still there, and still a slider: the node the host saw may be a frame
    // old. Compared by address against a fresh walk before it is followed.
    Item* it = nullptr;
    for (const Node& n : tree(root))
        if (n.item == item && n.adjustable && n.enabled)
            it = const_cast<Item*>(n.item);
    if (!it)
        return false;
    it->force_active_focus();
    if (dir == 0)
        return true;   // focus only: the arrows that follow are the user's own
    // What holds the focus now: the control itself, or the part it hands its
    // focus to (an editable SpinBox's field, which passes arrows up).
    Item* from = focus::active(*it);
    if (!from)
        from = it;
    const bool up  = dir > 0;
    const bool rtl = i18n::is_rtl(i18n::current_language());
    // Plus and Minus first, to the control alone (they carry no text, so
    // nothing is typed): a control whose arrows do not mean "more" -- a
    // Tumbler, whose Up is the item before -- says what a step is there.
    if (focus::offer_key(c, *it, *it, up ? keys::Key_Plus : keys::Key_Minus))
        return true;
    if (focus::offer_key(c, *from, *it, up ? keys::Key_Up : keys::Key_Down))
        return true;
    return focus::offer_key(c, *from, *it, up != rtl ? keys::Key_Right : keys::Key_Left);
}

void enable_adjust()
{
    input::set_adjust_handler(+[](const Ctx& c, Item& root, const InputEvent& e) {
        adjust_item(c, root, e.target, e.key);
    });
}

const char* role_name(AccessibleRole role)
{
    switch (role)
    {
    case AccessibleRole::Button:       return "Button";
    case AccessibleRole::CheckBox:     return "CheckBox";
    case AccessibleRole::RadioButton:  return "RadioButton";
    case AccessibleRole::Switch:       return "Switch";
    case AccessibleRole::StaticText:   return "StaticText";
    case AccessibleRole::EditableText: return "EditableText";
    case AccessibleRole::Image:        return "Image";
    case AccessibleRole::Slider:       return "Slider";
    case AccessibleRole::ProgressBar:  return "ProgressBar";
    case AccessibleRole::ComboBox:     return "ComboBox";
    case AccessibleRole::Link:         return "Link";
    case AccessibleRole::Header:       return "Header";
    case AccessibleRole::ListItem:     return "ListItem";
    case AccessibleRole::AlertMessage: return "AlertMessage";
    case AccessibleRole::PageTab:      return "PageTab";
    case AccessibleRole::MenuItem:     return "MenuItem";
    case AccessibleRole::Dialog:       return "Dialog";
    case AccessibleRole::List:         return "List";
    default:                           return "None";
    }
}

} // namespace a11y
} // namespace dil
