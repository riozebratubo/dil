// DIL device runtime: Item and Rectangle, the containers that place each child
// where the child says.
//
// Every Rectangle is one of these, so this is linked by nearly every screen;
// it is a file of its own so that the free-placement rules -- anchors
// included -- are read in one place.

#include "dil/runtime/dil.h"
#include "dil/render/dil_font.h"

#include <algorithm>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef DIL_PREVIEW
#include "dil/runtime/dil_reflect.h"
#define DIL_COUNT_ARRANGE() (++counters().arranges)
#else
#define DIL_COUNT_ARRANGE() ((void)0)
#endif

namespace dil {

namespace {

// Numbers each arrange of a container that holds anchored children. One
// counter for all of them: a nested container takes numbers of its own, and
// each Anchors is only ever compared with the pass of the container that owns
// the item. Wrapping around after four billion passes places nothing twice.
uint32_t g_pass = 0;

// The items a ParentAnimation's `via` holds. Few at once, so a list.
struct Transit
{
    Item*          item;
    ItemContainer* home;
    int            at;
    const void*    owner;
};
std::vector<Transit> g_transits;

// What the container placing `it` adds to its x and y: nothing, or the way
// from its own corner to its home's, while `it` is on its way there.
Vec2 transit_offset(const ItemContainer& in, const Item* it)
{
    for (const Transit& t : g_transits)
        if (t.item == it)
            return t.home->child_origin() - in.child_origin();
    return Vec2();
}

} // namespace

void transit_begin(Item* it, ItemContainer* via, ItemContainer* home, int at, const void* owner)
{
    transit_drop(it);
    move_item(it, via, -1);
    g_transits.push_back(Transit{ it, home, at, owner });
}

void transit_end(const void* owner)
{
    for (size_t i = 0; i < g_transits.size();)
    {
        if (g_transits[i].owner != owner)
        {
            ++i;
            continue;
        }
        const Transit t = g_transits[i];
        g_transits.erase(g_transits.begin() + (std::ptrdiff_t)i);
        move_item(t.item, t.home, t.at);
    }
}

void transit_forget(const void* owner)
{
    for (size_t i = g_transits.size(); i-- > 0;)
        if (g_transits[i].owner == owner)
            g_transits.erase(g_transits.begin() + (std::ptrdiff_t)i);
}

void transit_drop(const Item* it)
{
    for (size_t i = 0; i < g_transits.size(); ++i)
        if (g_transits[i].item == it)
        {
            g_transits.erase(g_transits.begin() + (std::ptrdiff_t)i);
            return;
        }
}

ItemContainer* transit_home(const Item* it)
{
    for (const Transit& t : g_transits)
        if (t.item == it)
            return t.home;
    return nullptr;
}

// The extent of the children, from this item's own top-left. Each is measured
// against what this item was offered -- already narrowed by its own width and
// height in Item::measure() -- which is what a child's percentages and `fill`
// resolve against.
//
// A child anchored on an axis is left out of the extent on that axis: where it
// goes comes from this item's size, so counting it would be a loop. Except a
// child held only by its leading edge to this item's own -- `anchors.top:
// parent.top`, `anchors.left: parent.left` -- which sits at its margin whatever
// size this item ends up: childrenRect counts it there, and a banner
// sized `height: childrenRect.height + 20` round such a child was 20 tall
// with its text cut away (an app's "Search: ..." bar). So is a child held
// by that edge to a sibling's top or bottom (left or right) whose own place is
// one of these: a Close button under a ScrollView, in a body sized
// `childrenRect.height + 20`, was left out, and the popup round it ended at
// the ScrollView with the button hanging below (an app's comms log).
Size ItemContainer::measure_content(const Ctx& c, Constraints con)
{
    Constraints child;
    child.max_w     = con.max_w;
    child.max_h     = con.max_h;
    child.reference = true;

    float right = 0.0f, bottom = 0.0f;
    // A Popup's content item with one child: that child's implicit size.
    if (popup_content)
    {
        Item* only = nullptr;
        int   n    = 0;
        for (Item* it : children)
            if (it->laid_out())
            {
                only = it;
                ++n;
            }
        if (n == 1 && only->anchors && (only->anchors->horizontal() || only->anchors->vertical()))
        {
            const Size s = only->implicit_size(c);
            return { s.w, s.h };
        }
    }
    // Each child's state, in one record: on the stack for the handful most
    // containers hold -- six vectors a call, for every container that holds
    // anything, was most of what making a delegate copy spent in the heap.
    struct Kid
    {
        Item* it;
        Size  size;
        float lead_at[2];
        char  measured;
        char  lead_state[2];   // 0 not yet, 1 being worked out (a loop of siblings: NaN), 2 known
    };
    constexpr size_t  kOnStack = 16;
    Kid               on_stack[kOnStack];
    std::vector<Kid>  on_heap;
    size_t            kid_count = 0;
    for (Item* it : children)
        kid_count += it->laid_out() ? 1 : 0;
    if (kid_count > kOnStack)
        on_heap.resize(kid_count);
    Kid* const kids = kid_count > kOnStack ? on_heap.data() : on_stack;
    {
        size_t k = 0;
        for (Item* it : children)
            if (it->laid_out())
                kids[k++] = Kid{ it, Size{}, { 0.0f, 0.0f }, 0, { 0, 0 } };
    }
    // A child that fills an item sized by its content counts at its own
    // content size -- implicit size of a control whose content item
    // fills it, a Pane's column -- and still fills whatever size the item
    // ends up with when it is arranged. Measured against the offered size
    // instead, it would grow the item to all the room offered.
    auto size_of = [&](size_t i) {
        Kid& k = kids[i];
        if (!k.measured)
        {
            Constraints cc = child;
            if (w_mode == SizeMode::Content && k.it->w_mode == SizeMode::Fill)
                cc.max_w = kUnbounded;
            if (h_mode == SizeMode::Content && k.it->h_mode == SizeMode::Fill)
                cc.max_h = kUnbounded;
            k.size     = k.it->measure(c, cc);
            k.measured = 1;
        }
        return k.size;
    };
    auto is_this = [&](const AnchorRef& r) { return r.item == this || r.item == anchor_parent(); };
    // Each child's index, to find a sibling an anchor names by its address --
    // and each child's lead on each axis once worked out: a chain of siblings
    // anchored one below the next walked the whole chain, scanning every
    // child at each link, for every child (O(n^3); review 2026-11-02f).
    std::vector<std::pair<const Item*, size_t>> index;
    auto index_of = [&](const Item* it) -> size_t {
        if (index.empty())
        {
            index.reserve(kid_count);
            for (size_t k = 0; k < kid_count; ++k)
                index.emplace_back(kids[k].it, k);
            std::sort(index.begin(), index.end());
        }
        const auto at = std::lower_bound(index.begin(), index.end(), std::make_pair(it, (size_t)0));
        return at != index.end() && at->first == it ? at->second : kid_count;
    };
    // Where a child's leading edge on an axis is whatever size this item ends
    // up: placed by x or y; held by that edge, and nothing else on the axis,
    // to this item's own; or to a sibling's line whose own place is such.
    // NAN when it moves with this item's size. Right to left the left anchor
    // follows the right edge, which moves with the width, so it is not one
    // there.
    auto lead = [&](auto& self, size_t i, bool vert) -> float {
        char&  state = kids[i].lead_state[vert ? 1 : 0];
        float& memo  = kids[i].lead_at[vert ? 1 : 0];
        if (state == 2)
            return memo;
        if (state == 1)
            return NAN;   // siblings anchored round in a loop
        state = 1;
        const float at = [&]() -> float {
            Item* const it = kids[i].it;
            const Anchors* const a = it->anchors;
            if (!(a && (vert ? a->vertical() : a->horizontal())))
                return vert ? it->y : it->x;
            const AnchorRef& r = vert ? a->top : a->left;
            if (!r.item || (vert ? (a->bottom.item || a->vcenter.item || a->baseline.item)
                                 : (a->right.item || a->hcenter.item || it->mirrored())))
                return NAN;
            const float m = a->margin(vert ? a->top_margin : a->left_margin);
            if (is_this(r))
                return r.line == (vert ? AnchorLine::Top : AnchorLine::Left) ? m : NAN;
            const size_t j = index_of(r.item);
            if (j >= kid_count || j == i)
                return NAN;
            const float from = self(self, j, vert);
            if (isnan(from))
                return NAN;
            const Size  s    = size_of(j);
            const float span = vert ? s.h : s.w;
            switch (r.line)
            {
            case AnchorLine::Top:
            case AnchorLine::Left:    return from + m;
            case AnchorLine::Bottom:
            case AnchorLine::Right:   return from + span + m;
            case AnchorLine::VCenter:
            case AnchorLine::HCenter: return from + span * 0.5f + m;
            default:                  return NAN;
            }
        }();
        state = 2;
        memo  = at;
        return at;
    };
    for (size_t i = 0; i < kid_count; ++i)
    {
        Item* const it = kids[i].it;
        const bool ah = it->anchors && it->anchors->horizontal();
        const bool av = it->anchors && it->anchors->vertical();
        const float lh = lead(lead, i, false);
        const float lv = lead(lead, i, true);
        if (ah && av && isnan(lh) && isnan(lv))
            continue;
        const Size s = size_of(i);
        if (!isnan(lh))
            right = fmaxf(right, lh + s.w);
        if (!isnan(lv))
            bottom = fmaxf(bottom, lv + s.h);
        // Centred on one axis and nothing else on it: wherever the centre
        // lands, the parent has to be at least as big as the child to hold
        // it. This is how a control grows with its content -- ItemDelegate
        // and MenuItem centre their content row vertically, and the size is the
        // control from the contentItem plus paddings; before this a content
        // row taller than the 48 dp minimum overhung into the next row.
        if (av && it->anchors->vcenter.item && !it->anchors->top.item
            && !it->anchors->bottom.item && !it->anchors->baseline.item)
            bottom = fmaxf(bottom, s.h);
        if (ah && it->anchors->hcenter.item && !it->anchors->left.item && !it->anchors->right.item)
            right = fmaxf(right, s.w);
    }
    return { right, bottom };
}

//-----------------------------------------------------------------------------
// Incremental layout
//-----------------------------------------------------------------------------
//
// A pass measures from the root down and arranges from the root down, as it
// always has; what changed is that it stops wherever nothing has.
//
// Every item keeps the last two sizes measure() worked out and the
// constraints each was asked with -- two, because a layout asks a child once
// while measuring itself and again, often differently, while arranging it --
// and where it was last arranged. relayout() drops what an item kept and
// marks it and everything holding it as needing arranging again; nothing
// else does. So an item nothing marked answers measure() from what it kept
// when asked the same thing, and arrange_to() leaves it where it is when it is
// given the same rectangle. A 1 s clock changing one Text lays out that Text,
// what holds it and whatever those move, not the pages it is not on.
//
// What marks an item:
//  - generated code, for every property it writes that changes the layout: a
//    binding, a handler, a state, an animation, an alias (dil_emit.cpp);
//  - a container gaining or losing a child (add(), move_item(), what a
//    Repeater or a created Component does);
//  - runtime state of an item's own that its size depends on: an editor's
//    text, a picture landing (watch_content()), an anchor animation's
//    progress;
//  - layout_begin(), for the scale, the px (the preview's zoom) or a font: everything, by
//    moving the generation every item's memo is checked against.
//
// Marking walks to the root every time rather than stopping at an item
// already marked: an item a pass never reaches -- a hidden child -- stays
// marked while its parent is arranged and cleared, and the walk is what
// reaches the parent again. A mark made while a pass is running (a view
// making a delegate in its arrange()) survives the pass: an item clears its
// own before it arranges, so a mark from below lands after that.
//
// A frame that moved without its size changing -- a sibling grew, and this
// one shifted along -- is shifted: its frame, and those of
// all it holds, move by the same amount, as do where each was placed, so the
// next pass finds them where it puts them. Only where every item under it says
// it may be (shifts_by_frame()): one whose arrange() does work of its own
// about where it is -- a Flickable's content, a path's places -- is arranged
// again under the old measurements instead.
//
// The check (set_layout_check()) runs a whole-tree pass after each incremental
// one and records every item the two put in different places: what a missing
// mark looks like.

namespace {

bool     g_incremental = true;
uint32_t g_layout_gen  = 1;   // never 0, which is what "nothing kept" is

bool                        g_check    = false;
bool                        g_checking = false;
std::vector<LayoutMismatch> g_mismatches;

std::vector<Item*> g_content_watch;
std::vector<Item*> g_place_watch;

void unwatch_in(std::vector<Item*>& v, Item* it)
{
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == it)
        {
            v[i] = v.back();
            v.pop_back();
            return;
        }
}

// What an item hands down as it is arranged, as one value to compare.
uint8_t mirror_bits(bool mirrored, bool pass_mirror, bool pass_inherit)
{
    return (uint8_t)((mirrored ? 1u : 0u) | (pass_mirror ? 2u : 0u) | (pass_inherit ? 4u : 0u));
}

// The item that has to hear about `it`: whatever holds it, or failing that,
// whatever arranges it without holding it.
Item* layout_up(const Item* it)
{
    return it->parent ? it->parent : it->layout_owner;
}

} // namespace

namespace {
// P1: the paint stamps' clock ("Paint caches" in dil.cpp). Never 0.
uint32_t g_paint_clock = 1;

uint32_t next_paint_stamp()
{
    if (++g_paint_clock == 0)
        g_paint_clock = 1;
    return g_paint_clock;
}
} // namespace

namespace {
unsigned long long g_relayouts = 0;
void (*g_relayout_probe)(void*) = nullptr;
}
unsigned long long relayout_count() { return g_relayouts; }
void set_relayout_probe(void (*probe)(void*)) { g_relayout_probe = probe; }

void relayout(Item* it)
{
    ++g_relayouts;
    if (g_relayout_probe)
        g_relayout_probe(nullptr);
#ifdef DIL_PREVIEW
    ++counters().relayouts;
#endif
    // What changes the layout changes the drawing: the same walk stamps it
    // (P1), so every recording holding the item is made again.
    if (it)
        it->relayout_self_ = true;
    const uint32_t stamp = next_paint_stamp();
    // Bounded, so that an owner pointing back into the item's own subtree
    // cannot hang a frame.
    for (int depth = 0; it && depth < 4096; ++depth, it = layout_up(it))
    {
        it->memo_gen_      = 0;
        it->memo_n_        = 0;
        it->arrange_dirty_ = true;
        it->paint_stamp_   = stamp;
    }
}

void rearrange(Item* it)
{
    const uint32_t stamp = next_paint_stamp();
    for (int depth = 0; it && depth < 4096; ++depth, it = layout_up(it))
    {
        it->arrange_dirty_ = true;
        it->paint_stamp_   = stamp;
    }
}

void repaint(Item* it)
{
    // To the root every time, as relayout() walks: an item a frame never
    // draws (a hidden page) keeps an old stamp while what holds it is
    // recorded, and only a walk that does not stop reaches the holder.
    const uint32_t stamp = next_paint_stamp();
    for (int depth = 0; it && depth < 4096; ++depth, it = layout_up(it))
        it->paint_stamp_ = stamp;
}

void relayout_all()
{
#ifdef DIL_PREVIEW
    ++counters().relayout_alls;
#endif
    if (++g_layout_gen == 0)
        g_layout_gen = 1;
    // Everything laid out again may draw differently anywhere (P1).
    repaint_all();
}

void set_incremental_layout(bool on)
{
    g_incremental = on;
    relayout_all();
}

bool incremental_layout()
{
    return g_incremental;
}

uint32_t layout_generation()
{
    return g_layout_gen;
}

uint64_t layout_mark_clock()
{
    // Every relayout(), rearrange() and repaint() takes a paint stamp, and
    // relayout_all() a generation: the two together move with any mark.
    return ((uint64_t)g_layout_gen << 32) | (uint64_t)g_paint_clock;
}

void layout_begin(const Ctx& c, LayoutEnv& env)
{
    // The density is the scale. The font scale reaches a Text through its
    // `sp` binding, which marks it; what moves here is what no binding sees.
    const uint32_t fonts = font::generation();
    if (!env.seen || env.scale != c.scale || env.px != c.px || env.font_gen != fonts)
    {
        // The first pass lays out everything anyway: every item starts
        // marked. Moving the generation for it would throw away what another
        // screen in the same process kept (the preview's panel).
        if (env.seen)
            relayout_all();
        env.scale    = c.scale;
        env.px       = c.px;
        env.font_gen = fonts;
    }
    env.seen = true;

    if (env.content_rev != content_revision())
    {
        env.content_rev = content_revision();
        for (Item* it : g_content_watch)
            if (it->content_changed())
                relayout(it);
    }

    // A position a finger or a handler moved since the content was placed:
    // placed now, as laying out the whole tree would, rather than at the tick.
    for (Item* it : g_place_watch)
        if (it->placement_stale())
            rearrange(it);
}

void watch_content(Item* it)
{
    g_content_watch.push_back(it);
}

void unwatch_content(Item* it)
{
    unwatch_in(g_content_watch, it);
}

void watch_placement(Item* it)
{
    g_place_watch.push_back(it);
}

void unwatch_placement(Item* it)
{
    unwatch_in(g_place_watch, it);
}

void set_layout_check(bool on)
{
    g_check = on;
}

bool layout_check()
{
    return g_check;
}

void layout_check_begin()
{
    relayout_all();
    g_checking = true;
}

void layout_check_end()
{
    g_checking = false;
}

const std::vector<LayoutMismatch>& layout_mismatches()
{
    return g_mismatches;
}

void clear_layout_mismatches()
{
    g_mismatches.clear();
}

//-----------------------------------------------------------------------------
// Lengths a handler wrote (wrote_px(), dil.h)
//-----------------------------------------------------------------------------

namespace {

struct WrotePx
{
    float* at;
    float  scale;   // the scale *at is in the pixels of
    float  value;   // ...and what it was left at: anything else now is someone else's
};

// Few items have any, so they are kept beside the tree, by item. Never
// destroyed: an item that outlives main() still says it is gone.
std::unordered_map<const Item*, std::vector<WrotePx>>& wrote_px_map()
{
    static auto* const m = new std::unordered_map<const Item*, std::vector<WrotePx>>();
    return *m;
}

} // namespace

void detail::note_wrote_px(Item& it, float* field, float scale)
{
    if (!field || !(scale > 0.0f))
        return;
    std::vector<WrotePx>& v = wrote_px_map()[&it];
    it.wrote_px_ = true;
    for (WrotePx& w : v)
        if (w.at == field)
        {
            w.scale = scale;
            w.value = *field;
            return;
        }
    v.push_back(WrotePx{ field, scale, *field });
}

void detail::rescale_wrote_px(Item& it, float scale)
{
    if (!(scale > 0.0f))
        return;
    const auto f = wrote_px_map().find(&it);
    if (f == wrote_px_map().end())
        return;
    for (WrotePx& w : f->second)
        if (w.scale != scale)
        {
            // Only while it is still what the handler left: a binding of the
            // component it belongs to, an animation or a state may have given
            // it since, at a scale of their own.
            if (*w.at == w.value)
            {
                *w.at *= scale / w.scale;
                w.value = *w.at;
            }
            w.scale = scale;
        }
}

void wrote_px_item_gone(Item* it)
{
    wrote_px_map().erase(it);
}

Size Item::measure(const Ctx& c, Constraints con)
{
    const LayoutTimer layout_timer;
    if (wrote_px_)
        detail::rescale_wrote_px(*this, c.scale);
    const uint32_t gen = g_layout_gen;
    if (g_incremental && memo_gen_ == gen)
    {
        for (uint8_t i = 0; i < memo_n_; ++i)
        {
            const Constraints& k = memo_[i].con;
            if (k.min_w == con.min_w && k.max_w == con.max_w && k.min_h == con.min_h &&
                k.max_h == con.max_h && k.reference == con.reference)
            {
#ifdef DIL_PREVIEW
                ++counters().measure_hits;
#endif
                cached_ = memo_[i].size;
                measure_reused(c, con);
                return cached_;
            }
        }
    }
    else if (memo_gen_ != gen)
    {
        memo_gen_ = gen;
        memo_n_   = 0;
    }

    const Size s = measure_uncached(c, con);

    // Kept unless something marked the item while it was being measured.
    if (g_incremental && memo_gen_ == gen)
    {
        const uint8_t at = memo_n_ < 2 ? memo_n_++ : memo_next_;
        memo_[at]  = MeasureMemo{ con, s };
        memo_next_ = (uint8_t)(at ^ 1u);
    }
    return s;
}

bool Item::shift_ok_(int depth) const
{
    if (!shifts_by_frame() || depth > 512)
        return false;
    if (const std::vector<Item*>* kids = child_list())
        for (const Item* k : *kids)
            if (k && !k->shift_ok_(depth + 1))
                return false;
    return true;
}

void Item::shift_by_(float dx, float dy, uint32_t gen)
{
    frame.x += dx;
    frame.y += dy;
    if (placed_gen_ == gen)
    {
        placed_.x += dx;
        placed_.y += dy;
    }
    if (const std::vector<Item*>* kids = child_list())
        for (Item* k : *kids)
            if (k)
                k->shift_by_(dx, dy, gen);
}

void Item::forget_placed_(int depth)
{
    placed_gen_ = 0;
    if (depth > 512)
        return;
    if (const std::vector<Item*>* kids = child_list())
        for (Item* k : *kids)
            if (k)
                k->forget_placed_(depth + 1);
}

namespace {

// Review 2026-11-14: a place that is not a number -- `x: (w - width) / (n - 1)`
// while n is 1, a width divided by a count still 0 -- is taken as 0. Left as
// it was, the shift below added it to every frame under the item, and a frame
// that is NaN stays NaN whatever is added later: the item's children were
// gone for good though its own place became a number again a frame after.
inline void finite_rect(Rect& r)
{
    if ((r.x + r.y + r.w + r.h) * 0.0f == 0.0f)   // false when any is NaN or infinite
        return;
    if (!(r.x - r.x == 0.0f)) r.x = 0.0f;
    if (!(r.y - r.y == 0.0f)) r.y = 0.0f;
    if (!(r.w - r.w == 0.0f)) r.w = 0.0f;
    if (!(r.h - r.h == 0.0f)) r.h = 0.0f;
}

// Whether a frame at `r` can be moved by adding the move to it: past about a
// million pixels a float has no room for the fraction of a pixel a frame
// stands at, so what was shifted that far and back -- an item parked at
// `x: 1e7`, or written INT_MAX -- came back beside where a fresh layout puts
// it. Such a move is laid out anew instead.
inline bool near_enough_to_shift(const Rect& r)
{
    const float far = 1048576.0f;
    return r.x > -far && r.x < far && r.y > -far && r.y < far;
}

} // namespace

void Item::arrange_to(const Ctx& c, Rect r)
{
    const LayoutTimer layout_timer;
    if (wrote_px_)
        detail::rescale_wrote_px(*this, c.scale);
    finite_rect(r);
    const uint8_t mir = mirror_bits(mirrored_, pass_mirror_, pass_inherit_);
    if (g_incremental && !arrange_dirty_ && placed_gen_ == g_layout_gen && placed_ == r &&
        placed_mirror_ == mir)
    {
#ifdef DIL_PREVIEW
        ++counters().arrange_skips;
#endif
        // Where it was, but what holds it may have moved: a TextArea's box,
        // pinned to the ScrollView while the area scrolls under it. Its place
        // in the holder's recording is then new drawing for the holder, or
        // the recording -- the box at its old place in the area -- is
        // replayed where the area went, and the box scrolled with the text
        // (an app's profile text editor, 2026-10-25).
        Item* const up = layout_up(this);
        const Vec2 rel = up ? Vec2(frame.x - up->frame.x, frame.y - up->frame.y) : Vec2(frame.x, frame.y);
        if (up && rel != paint_rel_)
            repaint(up);
        paint_rel_ = rel;
        return;
    }

    // Moved, the same size, nothing changed under it: shifted.
    // Each shift adds the step to every frame under it, and the steps of a
    // move out and back do not cancel in floats: a SwipeDelegate slid open and
    // closed left its label at x 21.999998 for good, a pixel left once text
    // snapped (review 2026-11-24b). Back where the last whole arrange put it,
    // the subtree is arranged anew, so it rests exactly where it began.
    const bool shift_fits = g_incremental && !arrange_dirty_ && placed_gen_ == g_layout_gen &&
                            placed_mirror_ == mir && placed_.w == r.w && placed_.h == r.h &&
                            near_enough_to_shift(placed_) && near_enough_to_shift(r) && shift_ok_(0);
    if (shift_fits && r.x == arranged_at_.x && r.y == arranged_at_.y)
        forget_placed_(0);
    else if (shift_fits)
    {
#ifdef DIL_PREVIEW
        ++counters().arrange_skips;
#endif
        shift_by_(r.x - placed_.x, r.y - placed_.y, g_layout_gen);
        // A move inside what holds it is new drawing only for the holder, as
        // below: what it and all it holds recorded is relative to their corners.
        Item* const up  = layout_up(this);
        const Vec2  rel = up ? Vec2(frame.x - up->frame.x, frame.y - up->frame.y) : Vec2(frame.x, frame.y);
        if (up && rel != paint_rel_)
            repaint(up);
        paint_rel_ = rel;
        return;
    }

    // Cleared before, so that a mark made while it arranges -- by something
    // under it -- is still there afterwards.
    arrange_dirty_ = false;
    placed_        = r;
    placed_mirror_ = mir;
    placed_gen_    = g_layout_gen;
    arranged_at_   = Vec2(r.x, r.y);

    const Rect before = frame;
    arrange(c, r);
    if (g_checking && frame != before && g_mismatches.size() < 256)
        g_mismatches.push_back(LayoutMismatch{ this, before, frame });

    // P1: a new size is new drawing for the item; a move inside what holds
    // it is new drawing only for the holder -- the item's own recording is
    // relative to its corner, which is what lets a scrolled list replay.
    Item* const up  = layout_up(this);
    const Vec2  rel = up ? Vec2(frame.x - up->frame.x, frame.y - up->frame.y) : Vec2(frame.x, frame.y);
    if (frame.w != before.w || frame.h != before.h)
        repaint(this);
    else if (up && rel != paint_rel_)
        repaint(up);
    paint_rel_ = rel;
}

// Where one line of the parent or of a sibling is, in screen px. The parent's
// frame is set at the top of arrange(), and a sibling's by the time anything
// following it asks.
namespace {
uint32_t g_layout_requests = 0;
}

void request_layout()
{
    ++g_layout_requests;
    want_next_frame();
}

uint32_t layout_requests()
{
    return g_layout_requests;
}

Item* anchor_parent()
{
    // Never placed, never drawn: only its address means anything.
    // Made once and never destroyed: as a static object it was destroyed at
    // exit, and ~Item then erased it from the reflection tables
    // (kinds_forget, dil_reflect.cpp) -- statics of their own, already gone
    // whenever this was made before them (a window whose first bar's
    // InsetProbe is the first `parent` anchor). A test program passed and
    // then crashed as it ended (controls audit 2027-01-01).
    static Rectangle* const marker = new Rectangle;
    return marker;
}

namespace {

// Half of `px`, an item's width or height: rounded to a whole unit (dp) as
// hcenter()/vcenter() round it -- width / 2, rounded -- unless the item's
// own anchors.alignWhenCentered says not to.
float half_of(const Item* it, float px, float scale)
{
    if (it->anchors && !it->anchors->align_centered)
        return px * 0.5f;
    const float s = scale > 0.0f ? scale : 1.0f;
    const float h = px / s * 0.5f;
    return (h >= 0.0f ? floorf(h + 0.5f) : ceilf(h - 0.5f)) * s;
}

} // namespace

float ItemContainer::line_of(const AnchorRef& r, float px_scale) const
{
    // A component root's `parent` is whoever places it: this container.
    const Item* const t = r.item == anchor_parent() ? this : r.item;
    const Rect&       f = t->frame;
    switch (r.line)
    {
    case AnchorLine::Left:     return f.x;
    case AnchorLine::Right:    return f.x + f.w;
    case AnchorLine::HCenter:  return f.x + half_of(t, f.w, px_scale);
    case AnchorLine::Top:      return f.y;
    case AnchorLine::Bottom:   return f.y + f.h;
    case AnchorLine::VCenter:  return f.y + half_of(t, f.h, px_scale);
    case AnchorLine::Baseline: return f.y + t->baseline();
    default:                   return 0.0f;
    }
}

// rules, one axis at a time. Two anchors on an axis decide the size on
// it, which is also what the item is measured against, so a wrapping Text
// wraps at the width its anchors give it. One anchor keeps the item's own size
// and places it; none leaves it at its x or y.
void ItemContainer::place_anchored(const Ctx& c, Item* it, uint32_t pass)
{
    Anchors& a = *it->anchors;
    if (a.placed == pass)
        return;
    a.placed = pass;

    for (const AnchorRef* r : { &a.left, &a.right, &a.hcenter,
                                &a.top, &a.bottom, &a.vcenter, &a.baseline })
    {
        Item* const t = r->item;
        if (!t || t == this || t == anchor_parent())
            continue;
        // A hidden sibling is where it would be, keeping its geometry.
        const bool unshown = !t->laid_out() && !t->no_layout && t->parent == this;
        if (t->anchors && (t->laid_out() || unshown))
            place_anchored(c, t, pass);
        else if (unshown)
        {
            Constraints con;
            con.max_w     = frame.w;
            con.max_h     = frame.h;
            con.reference = true;
            const Size s = t->measure(c, con);
            t->place_unshown(Rect{ frame.x + t->x, frame.y + t->y, s.w, s.h });
        }
    }

    // ---- horizontal ----
    //
    // Mirrored, an anchored item's left and right swap -- which edge follows,
    // the line it follows, and the margins -- and its centre offset changes
    // sign: `anchors.left: parent.left` becomes `anchors.right: parent.right`.
    it->resolve_mirror(pass_mirror_, pass_inherit_);
    AnchorRef   left   = a.left, right = a.right;
    float       lmargin = a.margin(a.left_margin), rmargin = a.margin(a.right_margin);
    float       hoffset = a.hcenter_offset;
    if (it->mirrored())
    {
        AnchorRef t = left;
        left  = right;
        right = t;
        for (AnchorRef* ref : { &left, &right })
        {
            if (ref->line == AnchorLine::Left)       ref->line = AnchorLine::Right;
            else if (ref->line == AnchorLine::Right) ref->line = AnchorLine::Left;
        }
        const float m = lmargin;
        lmargin = rmargin;
        rmargin = m;
        hoffset = -hoffset;
    }

    const bool  has_l = left.item != nullptr;
    const bool  has_r = right.item != nullptr;
    const bool  has_c = a.hcenter.item != nullptr;
    const float l  = has_l ? line_of(left, c.scale) + lmargin : 0.0f;
    const float r  = has_r ? line_of(right, c.scale) - rmargin : 0.0f;
    const float cx = has_c ? line_of(a.hcenter, c.scale) + hoffset : 0.0f;

    float forced_w = -1.0f;
    if (has_l && has_r)      forced_w = fmaxf(0.0f, r - l);
    else if (has_l && has_c) forced_w = fmaxf(0.0f, (cx - l) * 2.0f);
    else if (has_r && has_c) forced_w = fmaxf(0.0f, (r - cx) * 2.0f);

    // ---- vertical ----
    const bool  has_t = a.top.item != nullptr;
    const bool  has_b = a.bottom.item != nullptr;
    const bool  has_v = a.vcenter.item != nullptr;
    const bool  has_B = a.baseline.item != nullptr;
    const float t  = has_t ? line_of(a.top, c.scale) + a.margin(a.top_margin) : 0.0f;
    const float b  = has_b ? line_of(a.bottom, c.scale) - a.margin(a.bottom_margin) : 0.0f;
    const float cy = has_v ? line_of(a.vcenter, c.scale) + a.vcenter_offset : 0.0f;

    float forced_h = -1.0f;
    if (has_t && has_b)      forced_h = fmaxf(0.0f, b - t);
    else if (has_t && has_v) forced_h = fmaxf(0.0f, (cy - t) * 2.0f);
    else if (has_b && has_v) forced_h = fmaxf(0.0f, (b - cy) * 2.0f);

    Constraints con;
    con.max_w     = forced_w >= 0.0f ? forced_w : frame.w;
    con.max_h     = forced_h >= 0.0f ? forced_h : frame.h;
    con.reference = true;
    const Size  s = it->measure(c, con);
    const float w = forced_w >= 0.0f ? forced_w : s.w;
    const float h = forced_h >= 0.0f ? forced_h : s.h;

    float px;
    if (has_l)      px = l;
    else if (has_r) px = r - w;
    else if (has_c) px = cx - half_of(it, w, c.scale);
    else            px = frame.x + it->x;

    float py;
    if (has_t)      py = t;
    else if (has_b) py = b - h;
    else if (has_v) py = cy - half_of(it, h, c.scale);
    else if (has_B) py = line_of(a.baseline, c.scale) + a.baseline_offset - it->baseline();
    else            py = frame.y + it->y;

    // An AnchorAnimation: from where the item was towards where its anchors
    // put it now, so what it follows can keep moving while it does.
    Rect to{ px, py, w, h };
    if (a.motion && a.motion->live)
    {
        const Vec2         o = child_origin();
        const AnchorMotion m = *a.motion;
        const float        k = m.k;
        to.x = o.x + m.from.x + (px - o.x - m.from.x) * k;
        to.y = o.y + m.from.y + (py - o.y - m.from.y) * k;
        to.w = m.from.w + (w - m.from.w) * k;
        to.h = m.from.h + (h - m.from.h) * k;
    }
    if (it->laid_out())
        it->arrange_to(c, to);
    else
        it->place_unshown(to);
}

void ItemContainer::arrange(const Ctx& c, Rect final_rect)
{
    DIL_COUNT_ARRANGE();
    frame = final_rect;

    // Measured again against the size actually granted, which is what a
    // child's percentages mean once there is one.
    Constraints child;
    child.max_w     = final_rect.w;
    child.max_h     = final_rect.h;
    child.reference = true;

    // Everything placed by x and y first, so a sibling anchored to one finds
    // it where it is. Anchored children after, each once, the siblings it
    // follows before it.
    //
    // A control that fills a ScrollView (a TextArea) has its frame placed on
    // the view instead, so the frame stays where it is while the text scrolls.
    Rect       view;
    const bool pin = fills_view && parent && parent->view_rect(view);
    bool any_anchored = false;
    // The view inside an item's own anchor margins, as it would be inside the
    // control: a TextArea's box insets itself by `topInset` to make room for
    // its floating label, pinned or not.
    auto pinned_rect = [&view](const Item* it) {
        Rect r = view;
        if (it->anchors)
        {
            const Anchors& a = *it->anchors;
            const float l = a.margin(a.left_margin), rr = a.margin(a.right_margin);
            const float t = a.margin(a.top_margin), b = a.margin(a.bottom_margin);
            r = Rect{ r.x + l, r.y + t, fmaxf(0.0f, r.w - l - rr), fmaxf(0.0f, r.h - t - b) };
        }
        return r;
    };
    for (Item* it : children)
    {
        if (!it->laid_out())
            continue;
        if (it->view_clip)
        {
            // The clip stays on the view while what it cuts moves under it:
            // its recording, relative to its corner, would replay the clip at
            // its old place in it, moving with the text.
            if (pin || it->has_view_clip_rect)
                repaint(it);
            it->has_view_clip_rect = pin;
            if (pin)
                it->view_clip_rect = pinned_rect(it);
        }
        if (pin && it->view_background)
        {
            it->resolve_mirror(pass_mirror_, pass_inherit_);
            it->arrange_to(c, pinned_rect(it));
            continue;
        }
        if (it->anchors)
        {
            any_anchored = true;
            continue;
        }
        const Size s = it->measure(c, child);
        it->resolve_mirror(pass_mirror_, pass_inherit_);   // x itself is never mirrored
        const Vec2 off = g_transits.empty() ? Vec2() : transit_offset(*this, it);
        it->arrange_to(c, Rect{ final_rect.x + it->x + off.x, final_rect.y + it->y + off.y, s.w, s.h });
    }
    if (!any_anchored)
        return;

    const uint32_t pass = ++g_pass;
    if (pin)
        for (Item* it : children)
            if (it->view_background && it->anchors)
                it->anchors->placed = pass;   // placed on the view above
    for (Item* it : children)
        if (it->laid_out() && it->anchors)
            place_anchored(c, it, pass);
}

bool move_item(Item* it, ItemContainer* to, int at)
{
    if (!it || !to || it->parent == to)
        return false;
    // Not into itself or anything it holds: the tree would be a loop (it is
    // refused).
    for (const Item* p = to; p; p = p->parent)
        if (p == it)
            return false;
    if (it->parent)
    {
        relayout(it->parent);
        // Every parent dilc lets a ParentChange use is an ItemContainer.
        std::vector<Item*>& from = static_cast<ItemContainer*>(it->parent)->children;
        for (size_t i = 0; i < from.size(); ++i)
            if (from[i] == it)
            {
                from.erase(from.begin() + (std::ptrdiff_t)i);
                break;
            }
    }
    it->parent = to;
    std::vector<Item*>& into = to->children;
    if (at < 0 || (size_t)at >= into.size())
        into.push_back(it);
    else
        into.insert(into.begin() + at, it);
    relayout(to);
    return true;
}

void ItemContainer::paint(const Ctx& c)
{
    if (!visible)
        return;

    // Behind the children (those with a negative z aside), and outside the
    // clip, as a layout's background is.
    paint_panel_and(c, children);
}

void ItemContainer::tick(const Ctx& c)
{
    // By index: a handler a tick runs -- a Timer's, a Request's -- may create
    // into this container, which moves its children (review 2026-11-02f).
    for (size_t i = 0; i < children.size(); ++i)
        if (Item* const it = children[i]; it->visible)
            it->tick(c);
}

void ItemContainer::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (!laid_out() || !enabled)
        return;

    // A child can reach outside an item that does not clip, and what the finger
    // landed on there is still that child, so the children are asked first
    // wherever the press is. A clipped one shows nothing outside, and takes
    // nothing there either.
    hit_self_and(c, children, p, out);
}

} // namespace dil
