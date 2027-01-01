#pragma once

// EditableToolBar's runtime, inline: included by dil_toolbar.h only.

#include "dil/runtime/dil_tip.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_set>

namespace dil {

namespace toolbar_detail {

// Every element's EditableToolBar.*, by its item.
inline std::unordered_map<const Item*, ToolPieceAttached*>& table()
{
    static std::unordered_map<const Item*, ToolPieceAttached*> t;
    return t;
}

inline std::unordered_map<const void*, std::unique_ptr<ToolBarState>>& states()
{
    static std::unordered_map<const void*, std::unique_ptr<ToolBarState>> s;
    return s;
}

// The frame-task hook: every bar told of a change hears it now. (Owners
// first: a control told may make or drop bars.)
inline void run_told()
{
    std::vector<const void*> owners;
    for (const auto& [owner, st] : states())
        if (st && st->pending())
            owners.push_back(owner);
    for (const void* o : owners)
    {
        const auto it = states().find(o);
        if (it != states().end() && it->second)
            it->second->fire_();
    }
}

inline int index_of(const std::vector<std::string>& v, const std::string& k)
{
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == k)
            return (int)i;
    return -1;
}

inline bool has(const std::vector<std::string>& v, const std::string& k) { return index_of(v, k) >= 0; }

inline bool holds(const std::vector<Item*>& v, const Item* it)
{
    return std::find(v.begin(), v.end(), it) != v.end();
}

// A write of a piece's place in the order (its key, whether it is pinned...):
// the row orders its children again. Its words: only the control is told.
inline void written(Item& it, bool order)
{
    for (auto& [owner, st] : states())
    {
        (void)owner;
        BoxLayout* const r = st ? st->row() : nullptr;
        if (!r || static_cast<Item*>(r) != it.parent)
            continue;
        if (order)
            r->reorder();
        st->words_changed();
        return;
    }
}

inline ToolPieceAttached* piece(Item& it) { return toolbar_piece(&it); }

// Layout.* margins along the row: both sides, and the one before.
inline float side_margins(const Item* it)
{
    const LayoutAttached* L = it->layout;
    return L ? L->margin(L->left_margin) + L->margin(L->right_margin) : 0.0f;
}
inline float left_margin(const Item* it)
{
    const LayoutAttached* L = it->layout;
    return L ? L->margin(L->left_margin) : 0.0f;
}

// A child's room in the row, margins and all, as BoxLayout::arrange() works it out.
inline float width_of(const Ctx& c, Item* it, float cross)
{
    Constraints con;
    con.max_w    = kUnbounded;
    con.max_h    = cross;
    const Size s = it->measure(c, con);
    float      w = s.w;
    if (it->layout && it->layout->pref_w >= 0.0f)
        w = it->layout->pref_w;
    w = std::max(w, it->min_w);
    if (it->max_w < w)
        w = it->max_w;
    return w + side_margins(it);
}

// Placed across the row as BoxLayout::arrange() places a child.
inline Rect across(const Ctx& c, Item* it, float x, float w, Rect content)
{
    Constraints con;
    con.max_w    = w;
    con.max_h    = content.h;
    const Size s = it->measure(c, con);
    float      h = content.h;
    float      y = content.y;
    if (it->align != Align::Stretch)
    {
        h = std::min(std::max(s.h, it->min_h), content.h);
        if (it->align == Align::Center)
            y += (content.h - h) * 0.5f;
        else if (it->align == Align::End)
            y += content.h - h;
    }
    return Rect{ x, y, w, h };
}

inline bool stretches(const Item* it)
{
    return it->stretch > 0.0f || (it->layout && it->layout->fill_w == 1);
}

// The least a child that stretches is shrunk to when the row is short of
// room, margins and all: what it leaves the pieces before any goes into ⋯.
inline float min_width_of(const Item* it) { return std::max(0.0f, it->min_w) + side_margins(it); }

// A press on the backdrop behind the end items: taken, and nothing done.
class Blocker final : public PointerHandler
{
public:
    Blocker() : PointerHandler(Kind::Tap) { buttons = kLeftButton | kRightButton | kMiddleButton; }
    void handle_press(const Ctx&, EventPoint& p) override { p.accepted = true; }
};

// An item's words in a menu: its EditableToolBar.text, its tip, else empty.
inline std::string words_of(const ToolPieceAttached* p)
{
    if (!p)
        return std::string();
    if (!p->text.empty())
        return p->text;
    if (p->item && p->item->tip && !p->item->tip->text.empty())
        return p->item->tip->text;
    return std::string();
}

inline void place(const Ctx& c, Item* it, Rect r)
{
    Constraints con;
    con.max_w = r.w;
    con.max_h = r.h;
    it->measure(c, con);
    it->arrange_to(c, r);
}

} // namespace toolbar_detail

// ---- EditableToolBar.* ------------------------------------------------------------

inline ToolPieceAttached::~ToolPieceAttached()
{
    if (!item)
        return;
    auto&      t  = toolbar_detail::table();
    const auto it = t.find(item);
    if (it != t.end() && it->second == this)
        t.erase(it);
    // A piece that goes (a Repeater's delegate, a model row): no bar keeps
    // pointing at it until its row is next laid out -- a drag ended
    // meanwhile would write the opacity of a freed item, a pointer moved
    // would read its frame, and its address made again would pass for it.
    for (auto& [owner, st] : toolbar_detail::states())
    {
        (void)owner;
        if (st)
            st->forget_(item);
    }
}

inline void ToolPieceAttached::attach(Item& it)
{
    item                         = &it;
    toolbar_detail::table()[&it] = this;
}

inline ToolPieceAttached* toolbar_piece(const Item* it)
{
    if (!it)
        return nullptr;
    auto&      t = toolbar_detail::table();
    const auto f = t.find(it);
    return f == t.end() ? nullptr : f->second;
}

#define DIL_PIECE_FIELD(name, type, order)                        \
    inline void toolbar_piece_##name(Item& it, type v)            \
    {                                                             \
        ToolPieceAttached* p = toolbar_detail::piece(it);         \
        if (!p || p->name == v)                                   \
            return;                                               \
        p->name = v;                                              \
        toolbar_detail::written(it, order);                       \
    }

DIL_PIECE_FIELD(key, const std::string&, true)
DIL_PIECE_FIELD(action, const std::string&, false)
DIL_PIECE_FIELD(text, const std::string&, false)
DIL_PIECE_FIELD(group_text, const std::string&, false)
DIL_PIECE_FIELD(glyph, const std::string&, false)
DIL_PIECE_FIELD(family, const std::string&, false)
DIL_PIECE_FIELD(icon, const std::string&, false)
DIL_PIECE_FIELD(deletable, bool, true)
DIL_PIECE_FIELD(pinned, bool, true)
DIL_PIECE_FIELD(enabled, bool, false)
DIL_PIECE_FIELD(overflow, bool, true)

#undef DIL_PIECE_FIELD

inline void toolbar_piece_dil_role(Item& it, int v)
{
    ToolPieceAttached* p = toolbar_detail::piece(it);
    if (!p || p->role == v)
        return;
    p->role = v;
    toolbar_detail::written(it, true);
}

// ---- the order ------------------------------------------------------------------

namespace toolbar {

inline bool is_div(const std::string& k) { return k == "div"; }

inline std::vector<std::string> merge(const std::vector<std::string>& order, const std::vector<std::string>& known,
                                      const std::vector<std::string>& defaults, const std::vector<std::string>& fixed)
{
    using toolbar_detail::has;
    using toolbar_detail::index_of;
    if (order.empty())
        return defaults;
    std::unordered_set<std::string> avail;
    for (const std::string& k : defaults)
        if (!is_div(k))
            avail.insert(k);
    const std::unordered_set<std::string> knew(known.begin(), known.end());

    std::vector<std::string>        out;
    std::unordered_set<std::string> seen;
    for (const std::string& k : order)
    {
        if (is_div(k))
            out.push_back(k);
        else if (avail.count(k) && seen.insert(k).second)
            out.push_back(k);
    }
    // Pieces it never knew of (a later version's), and those that may not be
    // deleted: after the piece before them in the default order, or first.
    for (size_t d = 0; d < defaults.size(); ++d)
    {
        const std::string& k = defaults[d];
        if (is_div(k) || seen.count(k))
            continue;
        if (knew.count(k) && !has(fixed, k))
            continue;   // deleted
        int at = 0;
        for (size_t p = d; p-- > 0;)
        {
            const int i = is_div(defaults[p]) ? -1 : index_of(out, defaults[p]);
            if (i >= 0)
            {
                at = i + 1;
                break;
            }
        }
        out.insert(out.begin() + at, k);
        seen.insert(k);
    }
    return out;
}

inline std::vector<std::string> known_of(const std::vector<std::string>& defaults)
{
    std::vector<std::string> out;
    for (const std::string& k : defaults)
        if (!is_div(k))
            out.push_back(k);
    return out;
}

inline std::vector<std::string> moved(const std::vector<std::string>& keys, int from, int to)
{
    if (from < 0 || from >= (int)keys.size())
        return keys;
    std::vector<std::string> out = keys;
    const std::string        k   = out[(size_t)from];
    out.erase(out.begin() + from);
    to = std::max(0, std::min(to, (int)out.size()));
    out.insert(out.begin() + to, k);
    return out;
}

inline std::vector<std::string> removed(const std::vector<std::string>& keys, int at)
{
    if (at < 0 || at >= (int)keys.size())
        return keys;
    std::vector<std::string> out = keys;
    out.erase(out.begin() + at);
    return out;
}

inline std::vector<std::string> inserted(const std::vector<std::string>& keys, int at, const std::string& key)
{
    std::vector<std::string> out = keys;
    if (key.empty() || (!is_div(key) && toolbar_detail::has(out, key)))
        return out;
    const int pos = at < 0 || at >= (int)out.size() ? (int)out.size() : at + 1;
    out.insert(out.begin() + pos, key);
    return out;
}

inline std::vector<std::string> inserted_at(const std::vector<std::string>& keys, int pos, const std::string& key)
{
    std::vector<std::string> out = keys;
    if (key.empty() || (!is_div(key) && toolbar_detail::has(out, key)))
        return out;
    pos = std::max(0, std::min(pos, (int)out.size()));
    out.insert(out.begin() + pos, key);
    return out;
}

inline std::vector<std::string> deleted(const std::vector<std::string>& keys, const std::vector<std::string>& defaults,
                                        const std::vector<std::string>& fixed)
{
    using toolbar_detail::has;
    std::vector<std::string> out;
    for (const std::string& k : defaults)
        if (!is_div(k) && !has(fixed, k) && !has(keys, k) && !has(out, k))
            out.push_back(k);
    return out;
}

inline int count_divs(const std::vector<std::string>& keys)
{
    int n = 0;
    for (const std::string& k : keys)
        n += is_div(k) ? 1 : 0;
    return n;
}

} // namespace toolbar

// ---- one bar ---------------------------------------------------------------------

inline ToolBarState::~ToolBarState()
{
    detach();
}

inline void ToolBarState::attach(BoxLayout& row, void* owner, void (*changed)(void*))
{
    row_          = &row;
    owner_        = owner;
    changed_      = changed;
    row.order_ctx = this;
    row.order_fn  = +[](void* s, std::vector<Item*>& kids) { static_cast<ToolBarState*>(s)->order(kids); };
    row.fit_ctx   = this;
    row.fit_fn    = +[](void* s, const Ctx& c, BoxLayout& r, Rect content, int phase) {
        static_cast<ToolBarState*>(s)->fit(c, r, content, phase);
    };
    row.reorder();
}

inline void ToolBarState::detach()
{
    set_dragged(-1);
    pending_ = false;
    changed_ = nullptr;
    if (row_)
    {
        std::vector<Item*>& k = row_->children;
        k.erase(std::remove_if(k.begin(), k.end(), [this](Item* it) { return own_(it); }), k.end());
        row_->order_fn  = nullptr;
        row_->order_ctx = nullptr;
        row_->fit_fn    = nullptr;
        row_->fit_ctx   = nullptr;
        row_->aside.clear();
        relayout(row_);
    }
    row_ = nullptr;
}

inline void ToolBarState::set_keys(const std::vector<std::string>& keys)
{
    if (keys == keys_)
        return;
    // A move while a piece is dragged: it stays the dragged one at its new
    // place (set_dragged's), faded again by order() once the row has it.
    unfade_();
    if (!editing_)
        dragged_ = -1;
    keys_ = keys;
    if (row_)
        row_->reorder();
}

inline void ToolBarState::set_editing(bool on)
{
    if (on == editing_)
        return;
    editing_ = on;
    if (!on)
        set_dragged(-1);
    if (row_)
        row_->reorder();
}

inline void ToolBarState::set_overflow(bool on)
{
    if (on == overflow_)
        return;
    overflow_ = on;
    if (row_)
        row_->reorder();
}

inline void ToolBarState::set_look(const ToolBarLook& look)
{
    if (look == look_)
        return;
    look_     = look;
    look_due_ = true;
    if (row_)
        row_->reorder();
}

inline void ToolBarState::words_changed()
{
    lookup_due_ = true;   // an action written
    tell_();
}

inline void ToolBarState::tell_()
{
    if (!changed_ || pending_)
        return;
    // Never from inside a layout pass: at the top of the next frame, before
    // the screen is built (dil::add_frame_task_hook).
    pending_ = true;
    static const bool hooked = (add_frame_task_hook(&toolbar_detail::run_told), true);
    (void)hooked;
    wake_host();
}

inline void ToolBarState::fire_()
{
    if (!pending_)
        return;
    pending_ = false;
    if (changed_)
        changed_(owner_);
}

inline bool ToolBarState::own_(const Item* it) const
{
    if (!it)
        return false;
    if (backdrop_.item.get() == it)
        return true;
    for (const Own& o : divs_)
        if (o.item.get() == it)
            return true;
    for (const Own& o : outlines_)
        if (o.item.get() == it)
            return true;
    return false;
}

inline void ToolBarState::forget_(const Item* it)
{
    if (!it)
        return;
    faded_.erase(std::remove_if(faded_.begin(), faded_.end(), [it](const Faded& f) { return f.item == it; }),
                 faded_.end());
    const auto drop = [it](std::vector<Item*>& v) { v.erase(std::remove(v.begin(), v.end(), it), v.end()); };
    drop(written_);
    drop(last_);
    drop(cls_.ends);
    drop(cls_.markers);
    drop(cls_.loose);
    for (auto& [key, v] : cls_.pieces)
    {
        (void)key;
        drop(v);
    }
    for (auto& v : placed_)
        drop(v);
    if (cls_.more == it)
        cls_.more = nullptr;
    if (cls_.menu == it)
        cls_.menu = nullptr;
    lookup_due_ = true;
    if (row_)
    {
        auto& a = row_->aside;
        a.erase(std::remove_if(a.begin(), a.end(), [it](const BoxLayout::Aside& x) { return x.item == it; }),
                a.end());
        // Ordered again before the row is next measured; whoever holds it
        // takes it out of the row (and relays it out) itself.
        row_->order_due = true;
    }
}

inline ToolBarState::Own ToolBarState::make_(bool divider) const
{
    Own o;
    o.item = std::make_unique<Rectangle>();
    if (divider)
    {
        // A line, centred across; while arranged its Layout margins make it a handle.
        o.layout         = std::make_unique<LayoutAttached>();
        o.item->layout   = o.layout.get();
        o.item->align    = Align::Center;
        o.item->w_mode   = SizeMode::Affine;
        o.item->h_mode   = SizeMode::Affine;
    }
    else
    {
        o.item->w_mode = SizeMode::Fill;
        o.item->h_mode = SizeMode::Fill;
    }
    return o;
}

// The bar's own items, as many as the order needs, in the row.
inline void ToolBarState::keep_own_(std::vector<Item*>& kids)
{
    const size_t want_divs = (size_t)toolbar::count_divs(keys_);
    while (divs_.size() < want_divs)
    {
        divs_.push_back(make_(true));
        look_due_ = true;
    }
    while (outlines_.size() < keys_.size())
    {
        outlines_.push_back(make_(false));
        look_due_ = true;
    }
    if (!backdrop_.item)
    {
        backdrop_         = make_(false);
        backdrop_.blocker = std::make_unique<toolbar_detail::Blocker>();
        backdrop_.blocker->attach(*backdrop_.item);
        look_due_ = true;
    }
    const auto keep = [&](Item* it) {
        it->parent = row_;
        if (!toolbar_detail::holds(kids, it))
            kids.push_back(it);
    };
    for (Own& o : divs_)
        keep(o.item.get());
    for (Own& o : outlines_)
        keep(o.item.get());
    keep(backdrop_.item.get());
}

inline void ToolBarState::size_own_(const Ctx& c)
{
    if (!look_due_ && c.scale == sized_scale_ && editing_ == sized_edit_)
        return;
    const float s    = c.scale;
    const float line = std::max(1.0f, std::round(s));
    const float side = editing_ ? std::max(0.0f, (look_.divider_edit_width * s - line) * 0.5f) : 0.0f;
    for (Own& o : divs_)
    {
        Rectangle& r = *o.item;
        r.color      = look_.divider;
        r.w_off      = line;
        r.h_off      = look_.divider_height * s;
        o.layout->left_margin  = side;
        o.layout->right_margin = side;
        relayout(&r);
    }
    for (Own& o : outlines_)
    {
        Rectangle& r   = *o.item;
        r.color        = Color{};
        r.border       = line;
        r.border_color = look_.outline;
        r.radius       = look_.outline_radius * s;
        repaint(&r);
    }
    if (backdrop_.item)
    {
        backdrop_.item->color = look_.backdrop;
        repaint(backdrop_.item.get());
    }
    sized_scale_ = s;
    sized_edit_  = editing_;
    look_due_    = false;
}

inline void ToolBarState::classify_(const std::vector<Item*>& kids, std::vector<std::string>& defaults,
                                    std::vector<std::string>& fixed)
{
    cls_        = Classed{};
    lookup_due_ = true;
    defaults.clear();
    fixed.clear();
    for (Item* it : kids)
    {
        if (own_(it))
            continue;
        const ToolPieceAttached* p    = toolbar_piece(it);
        const ToolRole           role = p ? (ToolRole)p->role : ToolRole::Piece;
        if (role == ToolRole::More)
            cls_.more = it;
        else if (role == ToolRole::Menu)
            cls_.menu = it;
        else if (role == ToolRole::Marker)
        {
            cls_.markers.push_back(it);
            defaults.push_back("div");
        }
        else if (p && p->pinned)
            cls_.ends.push_back(it);
        else if (!p || p->key.empty())
            cls_.loose.push_back(it);
        else
        {
            auto& v = cls_.pieces[p->key];
            if (v.empty())
                defaults.push_back(p->key);
            v.push_back(it);
            if (!p->deletable && !toolbar_detail::has(fixed, p->key))
                fixed.push_back(p->key);
        }
    }
}

inline void ToolBarState::order(std::vector<Item*>& kids)
{
    keep_own_(kids);

    // The written order. A refill hands every child over again in it; a
    // child added on its own comes at the end, and one removed is just gone.
    // Anything else is taken as written.
    if (kids != last_)
    {
        const std::unordered_set<const Item*> now(kids.begin(), kids.end());
        const std::unordered_set<const Item*> before(last_.begin(), last_.end());
        std::vector<Item*>                    kept_last, kept_kids, extra;
        for (Item* it : last_)
            if (now.count(it))
                kept_last.push_back(it);
        bool tail = true;
        for (Item* it : kids)
        {
            if (before.count(it))
            {
                if (!extra.empty())
                    tail = false;
                kept_kids.push_back(it);
            }
            else
                extra.push_back(it);
        }
        if (!last_.empty() && tail && kept_kids == kept_last)
        {
            std::vector<Item*> w;
            for (Item* it : written_)
                if (now.count(it))
                    w.push_back(it);
            w.insert(w.end(), extra.begin(), extra.end());
            written_.swap(w);
        }
        else
            written_ = kids;
    }

    std::vector<std::string> defaults, fixed;
    classify_(written_, defaults, fixed);
    if (defaults != defaults_ || fixed != fixed_)
    {
        defaults_.swap(defaults);
        fixed_.swap(fixed);
        tell_();
    }

    std::vector<Item*>              out;
    std::unordered_set<const Item*> used;
    out.reserve(kids.size());
    const auto take = [&](Item* it) {
        if (it && used.insert(it).second)
            out.push_back(it);
    };

    placed_.assign(keys_.size(), {});
    size_t d = 0;
    for (size_t i = 0; i < keys_.size(); ++i)
    {
        if (toolbar::is_div(keys_[i]))
        {
            if (d < divs_.size())
                placed_[i].push_back(divs_[d++].item.get());
        }
        else if (const auto f = cls_.pieces.find(keys_[i]); f != cls_.pieces.end())
            placed_[i] = f->second;
        for (Item* it : placed_[i])
            take(it);
    }
    for (Item* it : cls_.loose)
        take(it);
    // Over the pieces: the outlines.
    for (Own& o : outlines_)
        take(o.item.get());
    // What is not shown (deleted pieces, dividers to spare, markers): kept,
    // taken out of the row by fit().
    for (Own& o : divs_)
        take(o.item.get());
    for (Item* it : written_)
        if (!own_(it))
        {
            const ToolPieceAttached* p = toolbar_piece(it);
            const ToolRole           r = p ? (ToolRole)p->role : ToolRole::Piece;
            if (r == ToolRole::Marker || (r == ToolRole::Piece && p && !p->pinned))
                take(it);
        }
    take(backdrop_.item.get());
    take(cls_.more);
    for (Item* it : cls_.ends)
        take(it);
    take(cls_.menu);
    for (Item* it : kids)
        take(it);   // none expected
    last_ = out;
    kids.swap(out);
    // The piece dragged, at its place in this order.
    fade_();
}

inline bool ToolBarState::box_of_(int at, Rect& r) const
{
    if (at < 0 || at >= (int)placed_.size() || !row_)
        return false;
    bool  any = false;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    bool  div = false;
    for (const Item* it : placed_[(size_t)at])
    {
        if (!it || !it->laid_out() || !row_->shows(it) || it->frame.w <= 0.0f)
            continue;
        div = div || own_(it);
        const Rect& f = it->frame;
        // With its Layout margins: a divider's handle is its line and them.
        const float l = toolbar_detail::left_margin(it);
        const float a = f.x - l, b = f.x + f.w + (toolbar_detail::side_margins(it) - l);
        if (!any)
        {
            x0 = a, y0 = f.y, x1 = b, y1 = f.y + f.h;
            any = true;
        }
        else
        {
            x0 = std::min(x0, a);
            y0 = std::min(y0, f.y);
            x1 = std::max(x1, b);
            y1 = std::max(y1, f.y + f.h);
        }
    }
    if (!any)
        return false;
    // A divider is as tall as the row while arranged, or as asked.
    if (div && editing_)
    {
        const float h = look_.divider_edit_height >= 0.0f && sized_scale_ > 0.0f
                            ? std::min(content_.h, look_.divider_edit_height * sized_scale_)
                            : content_.h;
        y0 = content_.y + (content_.h - h) * 0.5f;
        y1 = y0 + h;
    }
    r = Rect{ x0, y0, x1 - x0, y1 - y0 };
    return true;
}

inline bool ToolBarState::box(int at, Rect& r) const { return box_of_(at, r); }

inline void ToolBarState::fit(const Ctx& c, BoxLayout& row, Rect content, int phase)
{
    using toolbar_detail::width_of;
    std::vector<BoxLayout::Aside>& aside = row.aside;
    const float                    gap   = row.spacing;
    const auto hide = [&](const Item* it) {
        if (it)
            aside.push_back({ it, false });
    };
    const auto flt = [&](const Item* it) {
        if (it)
            aside.push_back({ it, true });
    };

    // The end items (pinned, then ☰), as the row puts them.
    std::vector<Item*> ends = cls_.ends;
    if (cls_.menu)
        ends.push_back(cls_.menu);

    if (phase == 0)
    {
        content_ = content;
        rtl_     = row.right_to_left != row.mirrored();
        // The children changed since order() last saw them without it being
        // asked again: a refill with nothing added after it (which took the
        // bar's own items out), a child taken out on its own.
        if (row.children != last_)
            order(row.children);
        size_own_(c);

        aside.clear();
        std::unordered_set<const Item*> in_order;
        for (const auto& v : placed_)
            for (const Item* it : v)
                in_order.insert(it);
        for (Item* it : cls_.markers)
            hide(it);
        for (const Own& o : divs_)
            if (!in_order.count(o.item.get()))
                hide(o.item.get());
        for (const auto& [key, v] : cls_.pieces)
            for (Item* it : v)
                if (!in_order.count(it))
                    hide(it);

        // Each piece's room (with the spacing after it), the ends', ⋯'s. A
        // piece that stretches counts at its least: the row shrinks it before
        // anything need go into ⋯.
        const size_t       n = placed_.size();
        std::vector<float> w(n, 0.0f);
        std::vector<char>  cuttable(n, 0), div(n, 0);
        for (size_t i = 0; i < n; ++i)
        {
            div[i]   = toolbar::is_div(keys_[i]) ? 1 : 0;
            bool can = !div[i];
            for (Item* it : placed_[i])
            {
                if (!it->laid_out())
                    continue;
                const bool st = toolbar_detail::stretches(it);
                w[i] += (st ? toolbar_detail::min_width_of(it) : width_of(c, it, content.h)) + gap;
                const ToolPieceAttached* p = toolbar_piece(it);
                if (st || (p && !p->overflow))
                    can = false;
            }
            cuttable[i] = can ? 1 : 0;
        }
        float ends_w = 0.0f;
        for (Item* it : ends)
            if (it->laid_out())
                ends_w += width_of(c, it, content.h) + gap;
        for (Item* it : cls_.loose)
            if (it->laid_out())
                ends_w += width_of(c, it, content.h) + gap;
        const float more_w = cls_.more && cls_.more->laid_out() ? width_of(c, cls_.more, content.h) + gap : 0.0f;
        const float room   = content.w + gap;

        std::vector<char> shown(n, 0), cut(n, 0), on(n, 0), after(n, 0);
        for (size_t i = 0; i < n; ++i)
            shown[i] = w[i] > 0.0f ? 1 : 0;

        // A divider only between two pieces shown, never two together (not
        // while arranged: there every one is a piece to move or delete). One
        // pass back for whether a piece follows, one forward: O(n).
        const auto rule = [&] {
            bool later = false;
            for (size_t i = n; i-- > 0;)
            {
                after[i] = later ? 1 : 0;
                if (shown[i] && !cut[i] && !div[i])
                    later = true;
            }
            float sum  = 0.0f;
            int   last = -1;
            for (size_t i = 0; i < n; ++i)
            {
                on[i] = shown[i] && !cut[i];
                if (!on[i])
                    continue;
                if (div[i] && !editing_ && (last < 0 || div[(size_t)last] || !after[i]))
                {
                    on[i] = 0;
                    continue;
                }
                last = (int)i;
                sum += w[i];
            }
            return sum;
        };

        float sum  = rule();
        bool  more = false;
        if (!editing_ && overflow_ && sum + ends_w > room)
        {
            more = true;
            for (size_t i = n; i-- > 0 && sum + ends_w + more_w > room;)
                if (on[i] && cuttable[i])
                {
                    cut[i] = 1;
                    sum    = rule();
                }
        }

        // ⋯'s rows: each item cut, by its action -- once each (a group whose
        // items give none would list its key once per item).
        std::vector<std::string> cut_list;
        for (size_t i = 0; i < n; ++i)
        {
            if (on[i])
                continue;
            for (Item* it : placed_[i])
                hide(it);
            if (!cut[i])
                continue;
            for (Item* it : placed_[i])
            {
                if (!it->laid_out())
                    continue;
                const ToolPieceAttached* p = toolbar_piece(it);
                const std::string&       a = p && !p->action.empty() ? p->action : keys_[i];
                if (!toolbar_detail::has(cut_list, a))
                    cut_list.push_back(a);
            }
        }
        const bool more_shown = more && !cut_list.empty();
        if (!more_shown)
            hide(cls_.more);
        if (cut_list != cut_)
        {
            cut_.swap(cut_list);
            tell_();
        }

        // Still too long (arranged, overflow off, or nothing left to cut):
        // the end items pinned at the end over the pieces, a backdrop behind
        // them, and what is past them cut at the bar's edge -- not drawn over
        // whatever is beside the bar.
        const bool overfull = sum + ends_w + (more_shown ? more_w : 0.0f) > room;
        bool       block    = more_shown && cls_.more->laid_out();
        for (Item* it : ends)
            block = block || it->laid_out();
        if (overfull && block)
        {
            if (more_shown)
                flt(cls_.more);
            for (Item* it : ends)
                flt(it);
            flt(backdrop_.item.get());
        }
        else
            hide(backdrop_.item.get());
        row.clip = overfull;

        // Arranged: every outline over its piece.
        for (size_t i = 0; i < outlines_.size(); ++i)
            if (editing_ && i < n && on[i])
                flt(outlines_[i].item.get());
            else
                hide(outlines_[i].item.get());
        return;
    }

    // Phase 1: the end items (⋯ when shown, the pinned ones, ☰) at the end
    // of the row -- the right-hand one, the left right to left -- whether the
    // row laid them out after the pieces or they were floated over them;
    // what was floated, placed.
    std::vector<Item*> block;
    if (cls_.more && cls_.more->laid_out() && row.shows(cls_.more))
        block.push_back(cls_.more);
    for (Item* it : ends)
        if (it->laid_out() && row.shows(it))
            block.push_back(it);
    // The edge of the end items nearest the pieces.
    float edge = rtl_ ? content.x : content.x + content.w;
    if (!rtl_)
    {
        float x = content.x + content.w;
        for (size_t j = block.size(); j-- > 0;)
        {
            Item* const it = block[j];
            const float wd = width_of(c, it, content.h);
            // Laid out by the row: only moved right, never over the pieces.
            const float at = row.aside_of(it) ? x - wd : std::max(it->frame.x, x - wd);
            it->arrange_to(c, toolbar_detail::across(c, it, at, wd, content));
            x = at - gap;
        }
        if (!block.empty())
            edge = x + gap;
    }
    else
    {
        // Mirrored: ☰ leftmost, ⋯ nearest the pieces.
        float x = content.x;
        for (size_t j = block.size(); j-- > 0;)
        {
            Item* const it = block[j];
            const float wd = width_of(c, it, content.h);
            const float at = row.aside_of(it) ? x : std::min(it->frame.x, x);
            it->arrange_to(c, toolbar_detail::across(c, it, at, wd, content));
            x = at + wd + gap;
        }
        if (!block.empty())
            edge = x - gap;
    }
    const BoxLayout::Aside* ba = backdrop_.item ? row.aside_of(backdrop_.item.get()) : nullptr;
    if (ba && ba->drawn)
    {
        const Rect& f = row.frame;
        toolbar_detail::place(c, backdrop_.item.get(),
                              rtl_ ? Rect{ f.x, f.y, std::max(0.0f, edge + gap - f.x), f.h }
                                   : Rect{ edge - gap, f.y, std::max(0.0f, f.x + f.w - (edge - gap)), f.h });
    }
    // A piece whose middle is under the end items is not a screen reader's:
    // its box was told whole, and the tap a reader makes in the middle of it
    // pressed the end item drawn over it (controls audit 2027-01-01g).
    {
        const bool over = ba && ba->drawn;
        for (const std::vector<Item*>& items : placed_)
            for (Item* it : items)
                if (it && it->accessible)
                {
                    const float mid = it->frame.x + it->frame.w * 0.5f;
                    it->accessible->covered = over && (rtl_ ? mid < edge + gap : mid > edge - gap);
                }
    }
    if (!editing_)
    {
        if (edit_right_ != -1.0f)
        {
            edit_right_ = -1.0f;
            tell_();
        }
        return;
    }
    for (size_t i = 0; i < outlines_.size(); ++i)
    {
        Item* const             o = outlines_[i].item.get();
        const BoxLayout::Aside* a = row.aside_of(o);
        Rect                    r{};
        if (a && a->drawn && box_of_((int)i, r))
            toolbar_detail::place(c, o, r);
    }
    if (edge != edit_right_)
    {
        edit_right_ = edge;
        tell_();
    }
}

inline const ToolPieceAttached* ToolBarState::find_(const std::string& k) const
{
    if (lookup_due_)
    {
        // By action (an item that gives one) and by key (the first item of
        // the piece, one that gives no action of its own first).
        by_action_.clear();
        by_key_.clear();
        for (const auto& [key, v] : cls_.pieces)
            for (const Item* it : v)
            {
                const ToolPieceAttached* p = toolbar_piece(it);
                if (!p)
                    continue;
                if (!p->action.empty())
                    by_action_.emplace(p->action, p);
                const auto f = by_key_.find(p->key);
                if (f == by_key_.end())
                    by_key_.emplace(p->key, p);
                else if (!f->second->action.empty() && p->action.empty())
                    f->second = p;
            }
        lookup_due_ = false;
    }
    if (const auto a = by_action_.find(k); a != by_action_.end())
        return a->second;
    // An item with no action of its own is asked for by its key.
    if (const auto b = by_key_.find(k); b != by_key_.end())
        return b->second;
    return nullptr;
}

inline std::string ToolBarState::text_of(const std::string& k) const
{
    using toolbar_detail::words_of;
    const ToolPieceAttached* p = find_(k);
    // An action of an item's own (a ⋯ row, a model's button): that item's words.
    const bool own_action = p && p->action == k;
    if (!own_action)
    {
        // A piece by its key: its group text, a group's items' words joined.
        if (const auto g = cls_.pieces.find(k); g != cls_.pieces.end())
        {
            std::vector<std::string> parts;
            for (const Item* it : g->second)
            {
                const ToolPieceAttached* q = toolbar_piece(it);
                if (q && !q->group_text.empty())
                    return q->group_text;
                std::string t = words_of(q);
                if (!t.empty() && !toolbar_detail::has(parts, t))
                    parts.push_back(std::move(t));
            }
            if (g->second.size() > 1 && !parts.empty())
            {
                std::string out;
                for (size_t i = 0; i < parts.size(); ++i)
                    out += (i ? ", " : "") + parts[i];
                return out;
            }
        }
    }
    const std::string t = words_of(p);
    return t.empty() ? k : t;
}

inline std::string ToolBarState::glyph_of(const std::string& k) const
{
    const ToolPieceAttached* p = find_(k);
    return p ? p->glyph : std::string();
}

inline std::string ToolBarState::family_of(const std::string& k) const
{
    const ToolPieceAttached* p = find_(k);
    return p ? p->family : std::string();
}

inline std::string ToolBarState::icon_of(const std::string& k) const
{
    const ToolPieceAttached* p = find_(k);
    return p ? p->icon : std::string();
}

inline bool ToolBarState::enabled_of(const std::string& a) const
{
    const ToolPieceAttached* p = find_(a);
    return p && p->enabled && p->item && p->item->enabled;
}

inline bool ToolBarState::deletable(const std::string& k) const
{
    return !k.empty() && !toolbar_detail::has(fixed_, k);
}

inline int ToolBarState::piece_at(float x) const
{
    for (int at = 0; at < (int)placed_.size(); ++at)
    {
        Rect r{};
        if (box_of_(at, r) && x >= r.x && x < r.x + r.w)
            return at;
    }
    return -1;
}

inline int ToolBarState::drop_index(float x, int drag) const
{
    if (drag < 0 || drag >= (int)placed_.size())
        return drag;
    // The other pieces shown, by where they are in the order without the
    // dragged one, and how many of them have their middle left of x.
    std::vector<int> others;
    int              before = 0;
    for (int at = 0; at < (int)placed_.size(); ++at)
    {
        if (at == drag)
            continue;
        Rect r{};
        if (!box_of_(at, r))
            continue;
        others.push_back(at < drag ? at : at - 1);
        // Before x in the row's direction (right to left: right of it).
        const float mid = r.x + r.w * 0.5f;
        if (rtl_ ? mid > x : mid < x)
            ++before;
    }
    if (others.empty())
        return drag;
    if (before == 0)
        return others.front();
    return others[(size_t)before - 1] + 1;
}

inline int ToolBarState::slot_at(float x) const
{
    int best = 0;
    for (int at = 0; at < (int)placed_.size(); ++at)
    {
        Rect r{};
        if (!box_of_(at, r))
            continue;
        if (x >= r.x && x < r.x + r.w)
            return at + 1;
        // Wholly before x in the row's direction: x is after it.
        if (rtl_ ? r.x >= x : r.x + r.w <= x)
            best = at + 1;
    }
    return best;
}

inline void ToolBarState::unfade_()
{
    for (const Faded& f : faded_)
    {
        f.item->opacity = f.opacity;
        repaint(f.item);
    }
    faded_.clear();
}

inline void ToolBarState::fade_()
{
    unfade_();
    if (dragged_ < 0 || dragged_ >= (int)placed_.size())
        return;
    for (Item* it : placed_[(size_t)dragged_])
    {
        faded_.push_back({ it, it->opacity });
        it->opacity = it->opacity * 0.3f;
        repaint(it);
    }
}

inline void ToolBarState::set_dragged(int at)
{
    dragged_ = at < 0 ? -1 : at;
    // The order changed and the row has not had it yet (a move during the
    // drag): placed_ still says where the pieces were, so the piece at `at`
    // there is another one. order() fades the right one.
    if (dragged_ < 0 || (row_ && row_->order_due))
    {
        unfade_();
        return;
    }
    fade_();
}

inline int ToolBarState::dividers_shown() const
{
    int n = 0;
    for (const Own& o : divs_)
        if (row_ && toolbar_detail::holds(row_->children, o.item.get()) && o.item->laid_out() &&
            row_->shows(o.item.get()))
            ++n;
    return n;
}

inline ToolBarState& toolbar_for(const void* owner)
{
    auto& s = toolbar_detail::states()[owner];
    if (!s)
        s = std::make_unique<ToolBarState>();
    return *s;
}

inline void toolbar_drop(const void* owner)
{
    toolbar_detail::states().erase(owner);
}

} // namespace dil
