// DIL device runtime: dragging something onto something else -- `Drag`
// attached property and its DropArea.
//
// Rules which the user chose over anything friendlier: a drag starts
// when `Drag.active` goes true and is only a drop when `Drag.drop()` is called.
// Letting `active` go false without it cancels, and nothing is dropped. So a
// screen usually writes
//
//     DragHandler { onActiveChanged: { if !active { chip.Drag.drop() } } }
//
// Drags from other apps come in through the host's drop target
// (external_drag_*) and land on a DropArea with no `keys`.
// `Drag.dragType: Drag.Automatic` drags out to them: the
// drag is handed to the host at the next frame (DragOut, dil.h), and is the
// platform's from then until the host says it ended.
//
// Its own translation unit, so a screen that drags nothing links none of it.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_local_path.h"

#include <cstdlib>

namespace dil {

int drag_action_for(int supported, int proposed, int modifiers)
{
    const bool ctrl  = (modifiers & keys::ControlModifier) != 0;
    const bool shift = (modifiers & keys::ShiftModifier) != 0;
    const bool alt   = (modifiers & keys::AltModifier) != 0;
    int        want  = proposed;
    if ((ctrl && shift) || alt)
        want = LinkAction;
    else if (ctrl)
        want = CopyAction;
    else if (shift)
        want = MoveAction;
    if (want & supported)
        return want;
    if (proposed & supported)
        return proposed;
    for (int a : { (int)CopyAction, (int)MoveAction, (int)LinkAction })
        if (a & supported)
            return a;
    return IgnoreAction;
}

void drag_finished(Item*, DragAttached& d, int action)
{
    if (d.on_drag_finished)
        d.on_drag_finished(d.drag_finished_ctx, action);
}

bool Item::drag_attached_active() const
{
    return drag && drag->active;
}

namespace {

// The one drag in progress. There is only ever one: a second finger dragging a
// second thing is a gesture nobody has asked for, and there is no answer for it
// either.
Item*         g_source = nullptr;
DragAttached* g_drag   = nullptr;

// A drop asked for but not yet landed. It waits for the end of the frame,
// because `Drag.drop()` is called from a handler -- before the bindings that
// place the dragged thing have been recomputed -- and a drop has to land where
// the screen shows the thing, not where it was when the frame began.
Item*         g_drop_item = nullptr;
DragAttached* g_drop_drag = nullptr;

// Every DropArea that exists, in the order they were made -- which for a screen
// written top to bottom is the order they are painted in, so the last one that
// contains the drag is the one on top.
//
// Constructed on first use: a component the app holds as a global builds its
// DropAreas before this file's initialisers have run, and a plain vector here
// would be emptied out from under them.
std::vector<DropArea*>& areas()
{
    static std::vector<DropArea*> v;
    return v;
}

bool keys_match(const std::vector<std::string>& wanted, const std::vector<std::string>& carried)
{
    if (wanted.empty())
        return true;   // a DropArea that named no keys takes anything
    for (const std::string& w : wanted)
        for (const std::string& c : carried)
            if (w == c)
                return true;
    return false;
}

// Where a dragged item is held: its own corner plus its hot spot, in screen px
// -- where that point is drawn, when something scales or turns the item.
Vec2 held_at(const Item& it, const DragAttached& d)
{
    const Rect at = it.drawn(Rect{ it.frame.x + d.hot_x, it.frame.y + d.hot_y, 0.0f, 0.0f });
    return Vec2(at.x, at.y);
}

// Whether a point of the screen is on `a` as it shows: on it where it is drawn
// (to_local(): inside something scaled or turned its frame is somewhere
// else), and inside everything that clips it. The areas are looked through as
// a list, not found by going down the tree as a press is, so nothing else cut
// them: the part of an area a Flickable had scrolled out under a tool bar
// took the drag held over the bar, and the drop; and an area in a holder
// scaled to fit the window took them where it would be unscaled (review
// 2026-11-13g).
bool shows_at(const Item& a, Vec2 at)
{
    if (!a.frame.contains(a.to_local(at)))
        return false;
    for (const Item* it = a.parent; it; it = it->parent)
        if (it->clips() && !it->frame.contains(it->to_local(at)))
            return false;
    return true;
}

// Whether `a` is shown in `window` (null: the app's own). With no Window
// element there is only the one, and nothing to look up.
bool in_window(const DropArea& a, const WindowState* window)
{
    const WindowOfHook of = window_of_hook();
    return !of || of(&a) == window;
}

// The topmost DropArea under `at` in `window` that takes these keys, or null.
// Another app's drag carries no keys and is taken only where none are asked
// for. One that refused this drag as it entered (onEntered's `drag.accepted =
// false`) is passed over, a refused DragEnter goes to what is beneath:
// the area under it is the one the drag is over (review 2026-11-20).
DropArea* area_under(Vec2 at, const std::vector<std::string>& keys, bool external = false,
                     const WindowState* window = nullptr)
{
    for (size_t i = areas().size(); i-- > 0;)
    {
        DropArea* const a = areas()[i];
        // effective_visible(), not its own flag: inside a hidden item, or a
        // page its StackLayout is not showing, it keeps `visible` and the
        // frame it last had, and took drops meant for what is on screen there.
        if (!a->refused() && a->effective_visible() && a->effective_enabled() && shows_at(*a, at) &&
            (external ? a->accept_keys.empty() : keys_match(a->accept_keys, keys)) && in_window(*a, window))
            return a;
    }
    return nullptr;
}

// Another app's drag: where it is, and a drop waiting for the next tick.
struct External
{
    bool                     active = false;
    Vec2                     at{ -1.0e9f, -1.0e9f };
    const WindowState*       window = nullptr;
    bool                     dropping = false;
    Vec2                     drop_at{ 0.0f, 0.0f };
    const WindowState*       drop_window = nullptr;
    bool                     drop_ours = false;   // the drop is our own Automatic drag's
    std::vector<std::string> drop_keys;           // ...and what it carried
    std::vector<std::string> files;
    std::string              text;
    // What the drag allows and which keys are held (the drop target's word),
    // and the action the area under it would take (IgnoreAction: none).
    int                      supported = CopyAction | MoveAction | LinkAction;
    int                      modifiers = 0;
    int                      action    = IgnoreAction;
    int                      drop_supported = 0;   // ...as they were when it was let go
    int                      drop_proposed  = IgnoreAction;
    std::vector<std::string> carried;              // its files, where the host reads them early
};

External& ext()
{
    static External e;
    return e;
}

// An Automatic drag out of the app: the one there can be.
struct Out
{
    Item*                    item = nullptr;
    DragAttached*            drag = nullptr;
    std::vector<std::string> keys;   // the MIME types it carries: its keys over our own windows
};

Out& out()
{
    static Out o;
    return o;
}

// Whether an Automatic drag of ours is the platform's now.
bool out_active()
{
    return out().drag && out().drag->out == 2;
}

// What the drag in progress allows, and the action it proposes with the keys
// held: another app's (`outside`) by what its drop target says, ours out on
// the platform by the keys the drop target says are held, ours in the app by
// the keys the app has seen.
void current_actions(bool outside, int& supported, int& proposed)
{
    if (outside)
    {
        supported = ext().supported;
        proposed  = drag_action_for(supported, CopyAction, ext().modifiers);
    }
    else if (g_drag)
    {
        supported = g_drag->supported_actions;
        proposed  = drag_action_for(supported, g_drag->proposed_action,
                                    g_drag->out == 2 ? ext().modifiers : input::held_modifiers());
    }
    else
    {
        supported = 0;
        proposed  = IgnoreAction;
    }
}

// The action `a` takes the drag with: its verdict once it has heard the drag
// (its handlers may have accepted another, or refused it), the proposed one
// before.
int action_of(const DropArea& a, bool outside)
{
    int supported = 0, proposed = IgnoreAction;
    current_actions(outside, supported, proposed);
    if (a.contains_drag())
        return a.verdict();
    return outside && a.preferred_action ? drag_action_for(supported, a.preferred_action, ext().modifiers) : proposed;
}

// What a drag that came from us carries, as another app sees it: its files
// (file: URLs as paths) and its text.
void out_payload(const DragAttached& d, std::vector<std::string>& files, std::string& text)
{
    for (const std::string& u : d.urls)
        if (u.compare(0, 7, "file://") == 0)
        {
            std::string p;
            p += dil::percent_decoded(u, 7);   // checked escapes (review 2026-11-08)
            const size_t slash = p.find('/');   // file://host/path: the host goes
            p = slash == std::string::npos ? p : p.substr(slash);
#if defined(_WIN32)
            if (p.size() > 2 && p[0] == '/' && p[2] == ':')
                p.erase(0, 1);   // file:///C:/x is C:/x
#endif
            files.push_back(p);
        }
    const auto t = d.mime_data.find("text/plain");
    if (t != d.mime_data.end())
        text = t->second;
    else if (!d.urls.empty() && files.empty())
        text = d.urls.front();
}

// The external drop, landed by the first DropArea to tick, as drag_land() is.
void external_land()
{
    External& e = ext();
    if (!e.dropping)
        return;
    e.dropping = false;
    std::vector<std::string> files;
    std::string              text;
    files.swap(e.files);
    text.swap(e.text);
    if (DropArea* const onto = area_under(e.drop_at, e.drop_keys, !e.drop_ours, e.drop_window))
        onto->take_external_drop(e.drop_at, files, text, e.drop_supported, e.drop_proposed);
    // The drop target's word on the keys held till here: what took the drop asked.
    input::set_drag_modifiers(-1);
    e.carried.clear();
}

// The platform said our Automatic drag is over, with the action it was taken
// with: the element is not dragged, and hears how it ended.
void out_ended_action(int action)
{
    Out& o = out();
    if (o.drag)
    {
        o.drag->out    = 0;
        o.drag->active = false;
        drag_finished(o.item, *o.drag, action);
    }
    if (g_source == o.item)
    {
        g_source = nullptr;
        g_drag   = nullptr;
    }
    o.item = nullptr;
    o.drag = nullptr;
    o.keys.clear();
    ext().active = false;
    ext().at     = Vec2(-1.0e9f, -1.0e9f);
    if (!ext().dropping)
        input::set_drag_modifiers(-1);
    wake_host();
}

// A host that says only whether it was dropped: a copy, then (what such a
// host offers).
void out_ended(bool dropped)
{
    out_ended_action(dropped ? (int)CopyAction : (int)IgnoreAction);
}

// DragOut::over: the host's word that our drag is over our own window, as a
// drop target would say it.
void out_over(int what, Vec2 at)
{
    if (what == 1)
    {
        if (!ext().active)
            external_drag_enter(at);
        else
            external_drag_move(at);
    }
    else if (what == 2)
        external_drag_leave();
    else if (what == 3)
        external_drag_drop(at, {}, std::string());
}

// The frame after `Drag.active` went true on an Automatic drag: handed to the
// host, from the top of a frame and before anything of it has run. A host
// that cannot take it leaves it in the app, as Drag.Internal's.
void out_start()
{
    Out& o = out();
    if (!o.drag || o.drag->out != 1)
        return;
    const DragOutHost host = drag_out_host();
    DragOut           d;
    for (const auto& kv : o.drag->mime_data)
        d.data.push_back(kv);
    d.urls   = o.drag->urls;
    d.window = window_of_hook() ? window_of_hook()(o.item) : nullptr;
    d.ended        = &out_ended;
    d.ended_action = &out_ended_action;
    d.supported    = o.drag->supported_actions;
    d.over         = &out_over;
    o.drag->out = 2;
    if (!host || !host(d))
    {
        o.drag->out = 0;   // in the app, then
        o.item      = nullptr;
        o.drag      = nullptr;
        o.keys.clear();
    }
}

} // namespace

//-----------------------------------------------------------------------------
// The drag
//-----------------------------------------------------------------------------

bool drag_active()
{
    return g_source != nullptr;
}

Vec2 drag_position()
{
    if (!g_source || !g_drag)
        return Vec2(-1.0e9f, -1.0e9f);
    // The platform's: where it is over one of our windows, as the drop target
    // says, and nowhere while it is over someone else's.
    if (g_drag->out == 2)
        return ext().active ? ext().at : Vec2(-1.0e9f, -1.0e9f);
    return held_at(*g_source, *g_drag);
}

const std::vector<std::string>& drag_keys()
{
    static const std::vector<std::string> none;
    if (g_drag && g_drag->out == 2)
        return out().keys;
    return g_drag ? g_drag->keys : none;
}

Item* drag_source()
{
    return g_source;
}

namespace {

// An item going away while it is dragged, or waiting to land: the drag is over
// (destroying it cancels the drag). Nothing is dropped; the
// DropArea it was over hears it leave at its next tick.
void item_gone(Item* it)
{
    if (g_drop_item == it)
    {
        g_drop_item = nullptr;
        g_drop_drag = nullptr;
    }
    if (g_source == it)
    {
        g_source = nullptr;
        g_drag   = nullptr;
    }
    Out& o = out();
    if (o.item == it)
    {
        o.item = nullptr;
        o.drag = nullptr;
        o.keys.clear();
    }
}

} // namespace

// What `Drag.active: true` compiles to. Writing it false without a drop is
// cancel: every DropArea hears that the drag has left.
void drag_set_active(Item& it, DragAttached& d, bool on)
{
    set_drag_item_gone_hook(&item_gone);
    // The platform's until it says it ended.
    if (d.out == 2)
        return;
    if (!on && d.out == 1)
    {
        d.out = 0;   // let go before it was handed over: it never leaves
        out()     = Out{};
    }
    d.active = on;
    if (on)
    {
        g_source = &it;
        g_drag   = &d;
        // Handed to the host at the top of the next frame: from here, inside
        // a handler or a binding, a host whose drag loop is modal (OLE's)
        // would run it inside the frame.
        if (d.drag_type == 1 && d.out == 0)
        {
            Out& o = out();
            if (o.drag && o.drag != &d)
                o.drag->out = 0;
            o.item = &it;
            o.drag = &d;
            o.keys.clear();
            for (const auto& kv : d.mime_data)
                o.keys.push_back(kv.first);
            if (!d.urls.empty())
                o.keys.push_back("text/uri-list");
            d.out = 1;
            add_frame_task_hook(&out_start);
            wake_host();
        }
        return;
    }
    if (g_source != &it)
        return;
    g_source = nullptr;
    g_drag   = nullptr;
}

void drag_drop(Item& it, DragAttached& d)
{
    set_drag_item_gone_hook(&item_gone);
    // An Automatic drag is dropped where the platform's pointer lets go, not
    // here; one not yet handed over ends as a drop would,
    // inside the app.
    if (d.out == 2)
        return;
    if (d.out == 1)
    {
        d.out = 0;
        out() = Out{};
    }
    // Dropping names the item being dropped, so it does not matter whether the
    // binding that sets `Drag.active` has been recomputed yet: a gesture whose
    // press, moves and release all arrive in one frame -- which is how an
    // injected swipe reaches a phone -- would otherwise drop nothing.
    g_drop_item = &it;
    g_drop_drag = &d;

    d.active = false;
    if (g_source == &it)
    {
        g_source = nullptr;
        g_drag   = nullptr;
    }
}

void drag_cancel(Item& it, DragAttached& d)
{
    if (d.out == 2)
        return;   // the platform's to cancel: Escape, or letting go over nothing
    if (g_drop_item == &it)
    {
        g_drop_item = nullptr;
        g_drop_drag = nullptr;
    }
    drag_set_active(it, d, false);
}

// Lands a drop that was asked for earlier in the frame, now that the layout has
// put the dragged thing where the screen shows it. Called by the first DropArea
// to tick; with no DropArea in the tree there is nothing to land on anyway.
void drag_land()
{
    if (!g_drop_item || !g_drop_drag)
        return;

    Item&         it = *g_drop_item;
    DragAttached& d  = *g_drop_drag;
    g_drop_item = nullptr;
    g_drop_drag = nullptr;

    // In the window the dragged thing is shown in: a Window's own DropAreas,
    // which the default (the app's own) never found. A drag cannot cross into
    // another window without the platform's help (Drag.Automatic).
    const WindowOfHook of = window_of_hook();
    const Vec2      at   = held_at(it, d);
    DropArea* const onto = area_under(at, d.keys, false, of ? of(&it) : nullptr);
    const int       action =
        onto ? onto->take_drop(at, d.supported_actions, drag_action_for(d.supported_actions, d.proposed_action, input::held_modifiers()))
             : (int)IgnoreAction;
    drag_finished(&it, d, action);
}

//-----------------------------------------------------------------------------
// Another app's drag
//-----------------------------------------------------------------------------

void external_drag_enter(Vec2 at, const WindowState* window)
{
    ext().active = true;
    ext().at     = at;
    ext().window = window;
    wake_host();
}

void external_drag_move(Vec2 at, const WindowState* window)
{
    if (ext().at.x != at.x || ext().at.y != at.y || ext().window != window)
        wake_host();
    ext().at     = at;
    ext().window = window;
}

void external_drag_leave()
{
    ext().active = false;
    ext().at     = Vec2(-1.0e9f, -1.0e9f);
    ext().carried.clear();
    input::set_drag_modifiers(-1);
    wake_host();
}

void external_drag_carries(const std::vector<std::string>& files)
{
    ext().carried = files;
}

std::vector<std::string> external_drag_files()
{
    if (out_active())
    {
        std::vector<std::string> files;
        std::string              text;
        out_payload(*out().drag, files, text);
        return files;
    }
    return ext().carried;
}

bool external_drag_over(Vec2 at, const WindowState* window)
{
    const bool      ours = out_active();
    DropArea* const a    = ours ? area_under(at, out().keys, false, window) : area_under(at, {}, true, window);
    ext().action         = a ? action_of(*a, !ours) : (int)IgnoreAction;
    return ext().action != IgnoreAction;
}

bool external_drag_active()
{
    return ext().active;
}

void external_drag_actions(int supported, int modifiers)
{
    External& e = ext();
    if (e.supported != supported || e.modifiers != modifiers)
        wake_host();   // the areas hear the new proposal at their next tick
    e.supported = supported;
    e.modifiers = modifiers;
    input::set_drag_modifiers(modifiers);
}

int external_drag_action()
{
    return ext().action;
}

bool external_drag_drop(Vec2 at, const std::vector<std::string>& files, const std::string& text,
                        const WindowState* window)
{
    External& e = ext();
    e.active = false;
    e.at     = Vec2(-1.0e9f, -1.0e9f);
    wake_host();
    // Our own Automatic drag let go over one of our windows: it lands as ours,
    // with what it carries as files and text, whatever the platform made of it.
    const bool      ours = out_active();
    DropArea* const onto = area_under(at, ours ? out().keys : std::vector<std::string>(), !ours, window);
    e.action             = onto ? action_of(*onto, !ours) : (int)IgnoreAction;
    if (e.action == IgnoreAction)
    {
        e.carried.clear();
        input::set_drag_modifiers(-1);
        return false;
    }
    current_actions(!ours, e.drop_supported, e.drop_proposed);
    e.dropping    = true;
    e.drop_at     = at;
    e.drop_window = window;
    e.drop_ours   = ours;
    e.drop_keys   = ours ? out().keys : std::vector<std::string>();
    e.files.clear();
    e.text.clear();
    if (ours)
        out_payload(*out().drag, e.files, e.text);
    else
    {
        e.files = files;
        e.text  = text;
    }
    return true;
}

//-----------------------------------------------------------------------------
// DropArea
//-----------------------------------------------------------------------------

DropArea::DropArea()
{
    areas().push_back(this);
}

DropArea::~DropArea()
{
    for (size_t i = areas().size(); i-- > 0;)
        if (areas()[i] == this)
            areas().erase(areas().begin() + (long)i);
}

// Whether the drag is over it is worked out once a frame, with everything else
// that moves on its own. `containsDrag` is polled like any other reading, so a
// binding that reads it is recomputed in the frame it changes.
void DropArea::tick(const Ctx& c)
{
    scale_ = c.scale > 0.0f ? c.scale : 1.0f;
    // Whatever was dropped this frame lands first, so nothing is still "over"
    // an area it has already been dropped onto.
    drag_land();
    external_land();

    // Ours, or else another app's: there is only ever one pointer dragging.
    // Ours out on the platform is over whichever window the drop target says.
    const bool outside = !drag_active() && ext().active;
    const bool platform = outside || (g_drag && g_drag->out == 2);
    const Vec2 at      = outside ? ext().at : drag_position();
    // An in-app drag is over this window only when its source is shown here:
    // coordinates are each window's own, so one at the same place in another
    // window is not over this area.
    const WindowOfHook       of   = window_of_hook();
    const WindowState* const here = platform ? ext().window : (of && g_source ? of(g_source) : nullptr);
    // Under the drag at all (where it is, its keys, its window)...
    const bool under = laid_out() && effective_enabled() && shows_at(*this, at) &&
                       (outside ? accept_keys.empty() : drag_active() && keys_match(accept_keys, drag_keys())) &&
                       in_window(*this, here);
    // ...a refusal lasts until the drag leaves it, and while it holds the drag
    // is not over this one (review 2026-11-20: the next move accepted it again)...
    if (!under)
        refused_ = false;
    // ...and the drag is over one area: the topmost under it that has not
    // refused it; it goes to one item. Nested areas: the inner one
    // has it, and the outer only once the inner refuses it.
    static const std::vector<std::string> kNoKeys;
    const bool over = under && !refused_ &&
                      area_under(at, outside ? kNoKeys : drag_keys(), outside, here) == this;

    // What the drag allows and proposes now: the handlers hear it as the drag
    // enters, and again as it moves or the keys held change the proposal.
    int supported = 0, proposed = IgnoreAction;
    if (over)
    {
        current_actions(outside, supported, proposed);
        if (outside && preferred_action)
            proposed = drag_action_for(supported, preferred_action, ext().modifiers);
    }

    const Vec2 in = to_local(at);   // in its own coordinates, as its frame is
    if (over != contains_drag_)
    {
        contains_drag_ = over;
        if (over)
        {
            offer(supported, proposed);
            if (on_entered)
                on_entered(entered_ctx, (in.x - frame.x) / scale_, (in.y - frame.y) / scale_);
            // Refused as it entered: not this area's drag. containsDrag stays
            // false, and no move, exit or drop is heard here until it leaves
            // and comes back; the area beneath takes it from the next tick.
            if (!drop_accepted)
            {
                contains_drag_ = false;
                refused_       = true;
                last_proposed_ = -1;
                wake_host();
                ItemContainer::tick(c);
                return;
            }
        }
        else if (on_exited)
            on_exited(exited_ctx);
    }
    else if (over && (at.x != last_x_ || at.y != last_y_ || proposed != last_proposed_ || supported != supported_))
    {
        offer(supported, proposed);
        if (on_position_changed)
            on_position_changed(position_changed_ctx, (in.x - frame.x) / scale_, (in.y - frame.y) / scale_);
    }

    last_x_        = at.x;
    last_y_        = at.y;
    last_proposed_ = over ? proposed : -1;

    ItemContainer::tick(c);
}

int DropArea::take_drop(Vec2 at, int supported, int proposed)
{
    contains_drag_ = false;
    refused_       = false;
    last_proposed_ = -1;
    at             = to_local(at);
    offer(supported, proposed);
    if (on_dropped)
        on_dropped(dropped_ctx, (at.x - frame.x) / scale_, (at.y - frame.y) / scale_);
    return verdict();
}

int DropArea::take_external_drop(Vec2 at, const std::vector<std::string>& files, const std::string& text,
                                 int supported, int proposed)
{
    contains_drag_ = false;
    refused_       = false;
    last_proposed_ = -1;
    at             = to_local(at);
    if (preferred_action && !ext().drop_ours)
        proposed = drag_action_for(supported, preferred_action, ext().modifiers);
    offer(supported, proposed);
    if (on_dropped)
        on_dropped(dropped_ctx, (at.x - frame.x) / scale_, (at.y - frame.y) / scale_);
    // Refused by onDropped (drop.accepted = false): nothing is taken.
    const int action = verdict();
    if (action == IgnoreAction)
        return action;
    if (!files.empty() && on_dropped_files)
        on_dropped_files(dropped_files_ctx, files);
    if (!text.empty() && on_dropped_text)
        on_dropped_text(dropped_text_ctx, text);
    return action;
}

} // namespace dil
