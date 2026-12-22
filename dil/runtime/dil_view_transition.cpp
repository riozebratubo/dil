// DIL: a positioner's add, move and populate transitions. See
// dil_view_transition.h.

#include "dil/runtime/dil_view_transition.h"

#include <math.h>

#include <utility>

namespace dil {

namespace {

ViewTransitioner* vt(void* s) { return static_cast<ViewTransitioner*>(s); }

// The five things a transition moves, as the functions a property animation
// calls: one set per thing, each handed the transitioner.
#define DIL_VT_PROP(n)                                                              \
    void w##n(void* s, const float* v) { vt(s)->write(n, v[0]); }                   \
    void r##n(void* s, float* v)       { v[0] = vt(s)->read(n); }                   \
    bool t##n(void* s, float* v)       { return vt(s)->target(n, v); }
DIL_VT_PROP(0)
DIL_VT_PROP(1)
DIL_VT_PROP(2)
DIL_VT_PROP(3)
DIL_VT_PROP(4)
#undef DIL_VT_PROP

const AnimProp kProps[5] = {
    { w0, r0, t0, 0 }, { w1, r1, t1, 0 }, { w2, r2, t2, 0 }, { w3, r3, t3, 0 }, { w4, r4, t4, 0 },
};

} // namespace

const AnimProp* ViewTransitioner::props()
{
    return kProps;
}

void ViewTransitioner::write(int which, float v)
{
    if (cur_ && which >= 0 && which < 5)
        cur_->shown[which] = v;
}

float ViewTransitioner::read(int which) const
{
    return cur_ && which >= 0 && which < 5 ? cur_->shown[which] : 0.0f;
}

// Where a property goes when the animation does not say: x and y to where the
// positioner puts the item, and the rest to the item's own value.
bool ViewTransitioner::target(int which, float* v) const
{
    if (!cur_)
        return false;
    const Item* it = cur_->item;
    switch (which)
    {
    case X:        v[0] = cur_->dest[0]; return true;
    case Y:        v[0] = cur_->dest[1]; return true;
    case Opacity:  v[0] = it->opacity;   return true;
    case Scale:    v[0] = it->scale;     return true;
    case Rotation: v[0] = it->rotation;  return true;
    default:       return false;
    }
}

void ViewTransitioner::set(int which, float v)
{
    write(which, v);
}

bool ViewTransitioner::step(float dt)
{
    for (Run& r : runs_)
    {
        r.elapsed += dt * 1000.0f;
        r.carry_elapsed += dt * 1000.0f;
    }
    if (runs_.empty())
        return false;
    want_next_frame();
    return true;
}

ViewTransitioner::Run* ViewTransitioner::run_of(const Item* it)
{
    const auto at = run_at_.find(it);
    return at == run_at_.end() ? nullptr : &runs_[at->second];
}

const ViewTransitioner::Run* ViewTransitioner::run_of(const Item* it) const
{
    const auto at = run_at_.find(it);
    return at == run_at_.end() ? nullptr : &runs_[at->second];
}

void ViewTransitioner::reindex_runs()
{
    run_at_.clear();
    for (size_t i = 0; i < runs_.size(); ++i)
        run_at_[runs_[i].item] = i;
}

// The last run is moved into its place: nothing goes by the runs' order, and
// moving down everything after it made many runs ending on one frame O(N^2)
// (review 2026-11-22d #4).
void ViewTransitioner::erase_run(size_t i)
{
    run_at_.erase(runs_[i].item);
    const size_t last = runs_.size() - 1;
    if (i != last)
    {
        runs_[i]               = std::move(runs_[last]);
        run_at_[runs_[i].item] = i;
    }
    runs_.pop_back();
}

//-----------------------------------------------------------------------------
// A ListView's: told what to play, rather than working it out
//-----------------------------------------------------------------------------

bool ViewTransitioner::has(int kind) const
{
    return kind >= 0 && kind < 8 && trans[kind] && trans[kind]->enabled;
}

void ViewTransitioner::start(Item* it, int kind, int index, Vec2 from, Vec2 dest, float scale)
{
    if (!has(kind))
        return;
    scale_ = scale > 0.0f ? scale : 1.0f;
    float to[2] = { dest.x / scale_, dest.y / scale_ };
    Seen  was{ it, from.x / scale_, from.y / scale_, true, true };
    added_.clear();
    added_shared_.reset();
    begin(it, (uint8_t)kind, index, to, &was);
    cur_ = nullptr;
}

bool ViewTransitioner::shown(Item* it, Vec2 dest, Vec2& at)
{
    Run* const r = run_of(it);
    if (!r)
        return false;
    r->dest[0] = dest.x / scale_;
    r->dest[1] = dest.y / scale_;
    play(*r);
    at = Vec2(r->shown[X] * scale_, r->shown[Y] * scale_);
    if (r->ended)
    {
        erase_run((size_t)(r - runs_.data()));
        at = dest;
    }
    return true;
}

bool ViewTransitioner::running(const Item* it) const
{
    const Run* r = run_of(it);
    return r && !r->ended;
}

void ViewTransitioner::forget(const Item* it)
{
    const auto at = run_at_.find(it);
    if (at != run_at_.end())
        erase_run(at->second);
}

ViewTransitioner::Seen* ViewTransitioner::seen_of(const Item* it)
{
    const auto at = seen_at_.find(it);
    return at == seen_at_.end() ? nullptr : &seen_[at->second];
}

// Before the positioner places anything: which of its children are new --
// never laid out here, or not laid out the last time -- and which it no longer
// holds at all, which are forgotten.
void ViewTransitioner::scan(const Ctx& c, const Positioner& p)
{
    scale_     = c.scale > 0.0f ? c.scale : 1.0f;
    first_     = !populated_;
    populated_ = true;
    added_.clear();
    added_shared_.reset();

    const std::vector<Item*>& kids = p.children;
    std::unordered_map<const Item*, size_t> held;
    held.reserve(kids.size());
    for (const Item* k : kids)
        held.emplace(k, 0);
    size_t w = 0;
    for (size_t i = 0; i < seen_.size(); ++i)
        if (held.count(seen_[i].item))
        {
            seen_[i].mark = false;
            seen_[w++]    = seen_[i];
        }
    seen_.resize(w);
    seen_at_.clear();
    for (size_t i = 0; i < seen_.size(); ++i)
        seen_at_[seen_[i].item] = i;
    size_t kept = 0;
    for (size_t i = 0; i < runs_.size(); ++i)
        if (held.count(runs_[i].item))
        {
            if (kept != i)
                runs_[kept] = std::move(runs_[i]);
            ++kept;
        }
    runs_.resize(kept);
    reindex_runs();

    for (size_t i = 0; i < kids.size(); ++i)
    {
        if (!kids[i]->laid_out())
            continue;
        const Seen* s = seen_of(kids[i]);
        if (!s || !s->laid)
            added_.push_back((int)i);
    }
}

// A run for `it`, replacing any it has: what moves starts where the item is
// shown now -- where an earlier run left it, where it was last laid out, or,
// for an item the positioner has never placed, its corner, as items
// start at 0, 0 -- and what does not move is where it will be.
void ViewTransitioner::begin(Item* it, uint8_t kind, int index, float dest[2], const Seen* was)
{
    Run* const old = run_of(it);

    Run n;
    n.item    = it;
    n.kind    = kind;
    n.index   = index;
    n.dest[0] = dest[0];
    n.dest[1] = dest[1];
    if (!added_shared_)
        added_shared_ = std::make_shared<const std::vector<int>>(added_);
    n.targets = added_shared_;

    const uint8_t moved = moves[kind];
    for (int w = 0; w < 5; ++w)
    {
        const bool  moves_it = (moved & (1u << w)) != 0;
        float       own      = 0.0f;
        switch (w)
        {
        case X:        own = dest[0];      break;
        case Y:        own = dest[1];      break;
        case Opacity:  own = it->opacity;  break;
        case Scale:    own = it->scale;    break;
        default:       own = it->rotation; break;
        }
        float from = own;
        if (moves_it)
        {
            if (old)
                from = old->shown[w];
            else if (w == X)
                from = was ? was->x : 0.0f;
            else if (w == Y)
                from = was ? was->y : 0.0f;
        }
        n.start[w] = n.shown[w] = from;
    }

    // What the run being replaced still moves and this one does not -- a
    // populate's fade, caught by a move -- goes on as it was going.
    if (old && !old->ended)
    {
        const uint8_t looks = (1u << Opacity) | (1u << Scale) | (1u << Rotation);
        const uint8_t left  = (uint8_t)(moves[old->kind] & looks & ~moved);
        if (left && old->kind != kind)
        {
            n.carry_kind    = old->kind;
            n.carry_mask    = left;
            n.carry_index   = old->index;
            n.carry_elapsed = old->elapsed;
            n.carry_targets = old->targets;
            for (int w = 0; w < 5; ++w)
                n.carry_start[w] = old->start[w];
        }
        else if (old->carry_mask & ~moved)
        {
            // Already carrying one: it carries on.
            n.carry_kind    = old->carry_kind;
            n.carry_mask    = (uint8_t)(old->carry_mask & ~moved);
            n.carry_index   = old->carry_index;
            n.carry_elapsed = old->carry_elapsed;
            n.carry_targets = old->carry_targets;
            for (int w = 0; w < 5; ++w)
                n.carry_start[w] = old->carry_start[w];
        }
    }

    if (old)
        *old = std::move(n);
    else
    {
        run_at_[it] = runs_.size();
        runs_.push_back(std::move(n));
    }
    want_next_frame();
}

Vec2 ViewTransitioner::place(Item* it, int index, Vec2 at)
{
    float dest[2] = { at.x / scale_, at.y / scale_ };

    Seen* s = seen_of(it);
    if (first_)
    {
        if (trans[Populate] && trans[Populate]->enabled && !run_of(it))
            begin(it, Populate, index, dest, nullptr);
    }
    else if (!s || !s->laid)
    {
        if (trans[Add] && trans[Add]->enabled)
            begin(it, Add, index, dest, s);
    }
    // Moved by more than half a pixel: less is the dp of the same place worked
    // out again at another scale (the preview fitting its zoom to the window),
    // which a move transition would replay from the start for nothing.
    else if (fabsf(s->x - dest[0]) * scale_ > 0.5f || fabsf(s->y - dest[1]) * scale_ > 0.5f)
    {
        if (trans[Move] && trans[Move]->enabled)
            begin(it, Move, index, dest, s);
        else if (Run* r = run_of(it))
        {
            r->dest[0] = dest[0];   // still on its way: to where it goes now
            r->dest[1] = dest[1];
        }
    }

    if (s)
    {
        s->x    = dest[0];
        s->y    = dest[1];
        s->mark = true;
    }
    else
    {
        seen_at_[it] = seen_.size();
        seen_.push_back(Seen{ it, dest[0], dest[1], true, false });
    }

    Run* const r = run_of(it);
    if (!r)
        return at;
    play(*r);
    return Vec2(r->shown[X] * scale_, r->shown[Y] * scale_);
}

// The transition from the start up to where this item has got to, writing into
// its run. Once it has ended the item is where the positioner puts it.
// One transition, from the start up to `elapsed` ms, into `into`'s shown
// values: what is left of it in ms, or 0 and more once it has ended (or there
// is none).
float ViewTransitioner::play_one(Run& into, uint8_t kind, int index, float elapsed,
                                 const std::shared_ptr<const std::vector<int>>& targets)
{
    static const std::vector<int> none;
    Transition* const t = trans[kind];
    if (!t)
        return 0.0f;
    cur_ = &into;
    if (setup)
    {
        ViewTransitionInfo info;
        info.index   = index;
        info.x       = into.dest[0];
        info.y       = into.dest[1];
        info.targets = targets ? targets.get() : &none;
        setup(setup_ctx, info);
    }
    // Animation's run(ms): Transition's own run() starts it as a state
    // change does.
    t->rewind(false);
    const float left = t->Animation::run(elapsed);
    cur_ = nullptr;
    return left;
}

void ViewTransitioner::play(Run& r)
{
    // What this run shows of the item that is not its place (taken here: the carried part is
    // put down below).
    const uint8_t dil_looks = (uint8_t)((moves[r.kind] | r.carry_mask) &
                                        ((1u << Opacity) | (1u << Scale) | (1u << Rotation)));
    // What the replaced run still moves, first: from where it had begun, for
    // as long as it lasts, and only for what it carries.
    bool carried = true;
    if (r.carry_mask)
    {
        Run c;
        c.item    = r.item;
        c.dest[0] = r.dest[0];
        c.dest[1] = r.dest[1];
        for (int w = 0; w < 5; ++w)
            c.shown[w] = c.start[w] = r.carry_start[w];
        carried = play_one(c, r.carry_kind, r.carry_index, r.carry_elapsed, r.carry_targets) >= 0.0f;
        for (int w = 0; w < 5; ++w)
            r.start[w] = (r.carry_mask & (1u << w)) ? c.shown[w] : r.start[w];
        if (carried)
            r.carry_mask = 0;   // where it ended is where this run holds it
    }

    for (int w = 0; w < 5; ++w)
        r.shown[w] = r.start[w];

    const float left = play_one(r, r.kind, r.index, r.elapsed, r.targets);
    if (left >= 0.0f && carried)
    {
        r.ended    = true;
        r.shown[X] = r.dest[0];
        r.shown[Y] = r.dest[1];
    }
    // An opacity, scale or rotation it moves is swapped in only while the item paints, and
    // nothing said the item changed: after two clean frames its container earned a paint
    // cache and replayed it, so a populate fade froze part-way (until 2026-12-08, found
    // porting view transitions to rdil).
    if (dil_looks && r.item)
        repaint(r.item);
}

// After placing: what was not laid out this time is not shown, and a run that
// has ended, or whose item is not shown, is over.
void ViewTransitioner::done()
{
    for (Seen& s : seen_)
        s.laid = s.mark;
    size_t kept = 0;
    for (size_t i = 0; i < runs_.size(); ++i)
    {
        const Seen* s = seen_of(runs_[i].item);
        if (runs_[i].ended || !s || !s->laid)
            continue;
        if (kept != i)
            runs_[kept] = std::move(runs_[i]);
        ++kept;
    }
    if (kept != runs_.size())
    {
        runs_.resize(kept);
        reindex_runs();
    }
}

void ViewTransitioner::swap()
{
    for (Run& r : runs_)
    {
        const uint8_t m = moves[r.kind] | r.carry_mask;
        if (m & (1u << Opacity))
            std::swap(r.item->opacity, r.shown[Opacity]);
        if (m & (1u << Scale))
            std::swap(r.item->scale, r.shown[Scale]);
        if (m & (1u << Rotation))
            std::swap(r.item->rotation, r.shown[Rotation]);
    }
}

} // namespace dil
