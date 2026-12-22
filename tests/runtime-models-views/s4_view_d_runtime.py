"""v9 stage 4, slice D runtime: a ListView's add, remove, move, displaced and
populate transitions; ListView.onAdd / onRemove; ListView.delayRemove."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

# ---- the interface a view drives its transitions through ------------------------------
h = Patch('dil/runtime/dil_view.h')
h.rep(r'''namespace dil {

// What generated code gives a view for the copies of its delegate block.''', r'''namespace dil {

// What a ListView plays its transitions through: dil::ViewTransitioner, which
// only a view that has transitions links. Positions are content px, along and
// across the view as x and y are for a vertical one.
class ListTransitions
{
public:
    enum Kind : int
    {
        Add = 0, Move = 1, Populate = 2, Remove = 3,
        Displaced = 4, AddDisplaced = 5, RemoveDisplaced = 6, MoveDisplaced = 7,
    };

    virtual ~ListTransitions() {}

    // Whether a transition of that kind was written.
    virtual bool has(int kind) const = 0;

    // A run for `it`, from `from` to `dest`, replacing any it has; `from` is
    // ignored for an item that is already on its way, which starts from where
    // it is shown.
    virtual void start(Item* it, int kind, int index, Vec2 from, Vec2 dest, float scale) = 0;

    // Where `it`, placed at `dest`, is shown now: false when it is not on its
    // way. Plays the run up to now.
    virtual bool shown(Item* it, Vec2 dest, Vec2& at) = 0;

    virtual bool running(const Item* it) const = 0;
    virtual void forget(const Item* it) = 0;

    // Time moves on; true while anything is on its way.
    virtual bool advance(float dt) = 0;

    // Around painting and taps: the opacity, scale and rotation runs show.
    virtual void swap_shown() = 0;
};

// What generated code gives a view for the copies of its delegate block.''')
h.rep(r'''    void  (*section_text)(void* copy, const std::string& text) = nullptr;
};''', r'''    void  (*section_text)(void* copy, const std::string& text) = nullptr;

    // ListView.onAdd and onRemove: a copy made for an inserted row, and a copy
    // whose row went, told once the recompute is over. Null without handlers.
    void (*added)(void* copy) = nullptr;
    void (*removing)(void* copy) = nullptr;
};''')
h.rep(r'''    int section_count() const { return (int)heads_.size() + (sticky_ ? 1 : 0) + (next_label_ ? 1 : 0); }''', r'''    int section_count() const { return (int)heads_.size() + (sticky_ ? 1 : 0) + (next_label_ ? 1 : 0); }

    // ---- transitions ------------------------------------------------------------
    //
    // A row inserted plays `add`, a row removed `remove` before its copy goes,
    // a moved row `move`, the rows an insert, removal or move pushes along
    // `addDisplaced`, `removeDisplaced` or `moveDisplaced` -- or `displaced`
    // when the one for that change is not written -- and the rows first shown
    // `populate`. A copy whose row went stays, out of the rows, while its
    // `remove` plays and while ListView.delayRemove holds it.
    ListTransitions* transitions = nullptr;

    void set_delay_remove(void* copy, bool on);
    bool delay_remove(void* copy) const;

    // Runs ListView.onAdd and onRemove for what the last recompute changed.
    // True when any ran.
    bool run_events();

    int dying_count() const { return (int)dying_.size(); }

    void paint(const Ctx& c) override;
    void hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out) override;''')
h.rep(r'''    void   place_labels(const Ctx& c, float pos);
''', r'''    void   place_labels(const Ctx& c, float pos);
    float  content_pos(int row) const;
    void   note_positions(const ModelOp& op);
    void   retire(size_t at);
    void   place_dying(const Ctx& c, float pos);
''')
h.rep(r'''    void*       next_label_ = nullptr;
    std::string next_text_;''', r'''    void*       next_label_ = nullptr;
    std::string next_text_;

    // Transitions: where each copy was before the rows changed, and which run
    // it is due; copies made for inserted rows; copies whose rows went.
    struct Was
    {
        void* copy = nullptr;
        float at   = 0.0f;    // content px along the view
        int   kind = 0;
    };
    std::vector<Was>   was_;
    std::vector<int>   added_rows_;
    std::vector<void*> to_announce_;   // onAdd, next run_events()
    struct Dying
    {
        void* copy    = nullptr;
        float at      = 0.0f;
        float size    = 0.0f;
        bool  delay   = false;
        bool  told    = false;         // onRemove has run
        bool  started = false;         // its remove transition has begun
    };
    std::vector<Dying> dying_;
    bool               populated_ = false;''')
h.save()

c = Patch('dil/runtime/dil_view.cpp')
# where a row is along the content, and noting positions before rows change
c.rep(r'''//-----------------------------------------------------------------------------
// Sections
//-----------------------------------------------------------------------------''', r'''//-----------------------------------------------------------------------------
// Transitions
//-----------------------------------------------------------------------------

float ListView::content_pos(int row) const
{
    if (row < 0 || (size_t)row >= starts_.size())
        return 0.0f;
    float at = starts_[(size_t)row];
    const int hi = head_index(row);
    if (hi >= 0)
        at += heads_[(size_t)hi].size;
    return at;
}

// Before a change moves rows: where each copy is, and which run it is due if
// its place changes. Rows inserted are remembered, to play `add` once they
// have copies.
void ListView::note_positions(const ModelOp& op)
{
    if (!transitions)
        return;
    auto remap = [&](int r) {
        const int k = op.last - op.first + 1;
        switch (op.kind)
        {
        case ModelOp::Insert: return r >= op.first ? r + k : r;
        case ModelOp::Remove: return r > op.last ? r - k : (r >= op.first ? -1 : r);
        case ModelOp::Move:
            if (r >= op.first && r <= op.last)
                return op.to + (r - op.first);
            if (r > op.last)
                r -= k;
            return r >= op.to ? r + k : r;
        default: return r;
        }
    };
    for (int& r : added_rows_)
        r = remap(r);
    for (size_t i = added_rows_.size(); i-- > 0;)
        if (added_rows_[i] < 0)
            added_rows_.erase(added_rows_.begin() + (long)i);
    if (op.kind == ModelOp::Insert)
        for (int r = op.first; r <= op.last; ++r)
            added_rows_.push_back(r);

    for (const Live& l : live_)
    {
        const int moved_row = op.kind == ModelOp::Move && l.row >= op.first && l.row <= op.last;
        int kind = op.kind == ModelOp::Insert ? ListTransitions::AddDisplaced
                 : op.kind == ModelOp::Remove ? ListTransitions::RemoveDisplaced
                 : moved_row                   ? ListTransitions::Move
                                               : ListTransitions::MoveDisplaced;
        if (kind != ListTransitions::Move && !transitions->has(kind))
            kind = ListTransitions::Displaced;
        bool seen = false;
        for (Was& w : was_)
            if (w.copy == l.copy)
            {
                w.kind = kind;   // where it was before the first change still stands
                seen   = true;
            }
        if (!seen && (size_t)l.row < starts_.size())
        {
            Was w;
            w.copy = l.copy;
            w.at   = content_pos(l.row);
            w.kind = kind;
            was_.push_back(w);
        }
    }
}

// A copy whose row went: kept while `remove` plays or onRemove may delay it,
// and dropped otherwise.
void ListView::retire(size_t at)
{
    const bool keep = transitions ? transitions->has(ListTransitions::Remove) || delegate.removing
                                  : delegate.removing != nullptr;
    if (!keep)
    {
        release(at, false);
        return;
    }
    Dying d;
    d.copy = live_[at].copy;
    d.at   = content_pos(live_[at].row);
    d.size = row_size(live_[at].row);
    dying_.push_back(d);
    live_.erase(live_.begin() + (long)at);
}

void ListView::set_delay_remove(void* copy, bool on)
{
    for (Dying& d : dying_)
        if (d.copy == copy)
        {
            d.delay = on;
            want_next_frame();
            return;
        }
}

bool ListView::delay_remove(void* copy) const
{
    for (const Dying& d : dying_)
        if (d.copy == copy)
            return d.delay;
    return false;
}

bool ListView::run_events()
{
    bool ran = false;
    if (delegate.added)
    {
        const std::vector<void*> now = std::move(to_announce_);
        to_announce_.clear();
        for (void* copy : now)
            for (const Live& l : live_)
                if (l.copy == copy)
                {
                    delegate.added(copy);
                    ran = true;
                    break;
                }
    }
    to_announce_.clear();
    for (size_t i = 0; i < dying_.size(); ++i)
        if (!dying_[i].told)
        {
            dying_[i].told = true;
            if (delegate.removing)
            {
                delegate.removing(dying_[i].copy);
                ran = true;
            }
        }
    if (ran || !dying_.empty())
        stale_ = true;
    return ran;
}

// Copies whose rows went, where they were, until they may go.
void ListView::place_dying(const Ctx& c, float pos)
{
    const Rect vp = viewport_;
    for (size_t i = dying_.size(); i-- > 0;)
    {
        Dying& d = dying_[i];
        Item* const it = delegate.item ? delegate.item(d.copy) : nullptr;
        if (!it)
        {
            dying_.erase(dying_.begin() + (long)i);
            continue;
        }
        if (d.told && transitions && transitions->has(ListTransitions::Remove) && !d.started)
        {
            d.started = true;
            const Vec2 here = across() ? Vec2(d.at, 0.0f) : Vec2(0.0f, d.at);
            transitions->start(it, ListTransitions::Remove, -1, here, here, c.scale);
        }
        const bool playing = d.started && transitions && transitions->running(it);
        // Gone once told, not delayed, and done playing.
        if (d.told && !d.delay && !playing)
        {
            if (transitions)
                transitions->forget(it);
            for (size_t k = children.size(); k-- > 0;)
                if (children[k] == it)
                    children.erase(children.begin() + (long)k);
            if (delegate.drop)
                delegate.drop(delegate.scope, d.copy);
            dying_.erase(dying_.begin() + (long)i);
            continue;
        }
        Vec2 at = across() ? Vec2(d.at, 0.0f) : Vec2(0.0f, d.at);
        if (transitions)
            transitions->shown(it, at, at);
        const Size s = it->measured();
        it->parent = this;
        children.push_back(it);
        const float along = across() ? at.x : at.y;
        it->arrange(c, across() ? Rect{ vp.x + along - pos, vp.y + at.y - v_.pos, d.size, s.h }
                                : Rect{ vp.x + at.x - h_.pos, vp.y + along - pos, s.w, d.size });
    }
}

void ListView::paint(const Ctx& c)
{
    if (transitions)
        transitions->swap_shown();
    Flickable::paint(c);
    if (transitions)
        transitions->swap_shown();
}

void ListView::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (transitions)
        transitions->swap_shown();
    Flickable::hit(c, p, out);
    if (transitions)
        transitions->swap_shown();
}

//-----------------------------------------------------------------------------
// Sections
//-----------------------------------------------------------------------------''')
# a restart starts the population again
c.rep(r'''void ListView::restart(int now)
{
    drop_heads();
    release_all();''', r'''void ListView::restart(int now)
{
    drop_heads();
    release_all();
    was_.clear();
    added_rows_.clear();
    to_announce_.clear();
    populated_ = false;''')
c.rep(r'''        if (op.kind == ModelOp::Insert || op.kind == ModelOp::Remove || op.kind == ModelOp::Move)
            follow_rows_changed(op);''', r'''        if (op.kind == ModelOp::Insert || op.kind == ModelOp::Remove || op.kind == ModelOp::Move)
        {
            note_positions(op);
            follow_rows_changed(op);
        }''')
# a removed row's copy is retired rather than released
c.rep(r'''                if (l.row >= op.first && l.row <= op.last)
                    release(at, false);
                else if (l.row > op.last)''', r'''                if (l.row >= op.first && l.row <= op.last)
                    retire(at);
                else if (l.row > op.last)''')
# copies made for inserted rows are announced and play add
c.rep(r'''            if (!copy || !delegate.item)
                continue;
            const Size s = delegate.item(copy)->measure(c, con);

            // A section's first row carries its label, inline, before it.''', r'''            if (!copy || !delegate.item)
                continue;
            if (!added_rows_.empty())
                for (size_t ai = 0; ai < added_rows_.size(); ++ai)
                    if (added_rows_[ai] == r)
                    {
                        added_rows_.erase(added_rows_.begin() + (long)ai);
                        if (delegate.added)
                            to_announce_.push_back(copy);
                        if (transitions && transitions->has(ListTransitions::Add))
                        {
                            Was w;
                            w.copy = copy;
                            w.at   = -1.0f;
                            w.kind = ListTransitions::Add;
                            was_.push_back(w);
                        }
                        break;
                    }
            const Size s = delegate.item(copy)->measure(c, con);

            // A section's first row carries its label, inline, before it.''')
# arranging a live copy: through its run, and starting runs
c.rep(r'''        it->parent = this;
        children.push_back(it);
        if (!it->laid_out())
            continue;
        const Size  s  = it->measured();
        const float at = starts_[(size_t)l.row] - pos + head;
        const float sz = row_size(l.row) - head;
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange(c, across() ? Rect{ vp.x + at, vp.y - v_.pos, sz, s.h }
                                  : Rect{ vp.x - h_.pos, vp.y + at, s.w, sz });
    }''', r'''        it->parent = this;
        children.push_back(it);
        if (!it->laid_out())
            continue;
        const Size s  = it->measured();
        float      at = starts_[(size_t)l.row] - pos + head;
        const float sz = row_size(l.row) - head;
        float      cr = across() ? -v_.pos : -h_.pos;
        if (transitions)
        {
            const float dest = starts_[(size_t)l.row] + head;
            Vec2 to   = across() ? Vec2(dest, 0.0f) : Vec2(0.0f, dest);
            // Due a run: it was somewhere else before the rows changed, it was
            // just inserted, or the rows are being shown for the first time.
            for (size_t wi = 0; wi < was_.size(); ++wi)
                if (was_[wi].copy == l.copy)
                {
                    const Was w = was_[wi];
                    was_.erase(was_.begin() + (long)wi);
                    const bool add = w.kind == ListTransitions::Add;
                    if ((add || w.at != dest) && transitions->has(w.kind))
                    {
                        const Vec2 from = add ? to : (across() ? Vec2(w.at, 0.0f) : Vec2(0.0f, w.at));
                        transitions->start(it, w.kind, l.row, from, to, c.scale);
                    }
                    break;
                }
            if (first_population && transitions->has(ListTransitions::Populate))
                transitions->start(it, ListTransitions::Populate, l.row, to, to, c.scale);
            Vec2 shown = to;
            if (transitions->shown(it, to, shown))
            {
                at = (across() ? shown.x : shown.y) - pos;
                cr += across() ? shown.y : shown.x;
            }
        }
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange(c, across() ? Rect{ vp.x + at, vp.y + cr, sz, s.h }
                                : Rect{ vp.x + cr, vp.y + at, s.w, sz });
    }
    was_.clear();
    place_dying(c, pos);''')
c.rep(r'''    children.clear();
    if (highlight && current_ >= 0 && current_ < rows)''', r'''    const bool first_population = transitions && !populated_ && rows > 0;
    if (rows > 0)
        populated_ = true;
    children.clear();
    if (highlight && current_ >= 0 && current_ < rows)''')
# time moves on for the runs
c.rep(r'''    // The rows changed, a position was asked for, or the current row moved,
    // since the content was placed: placed again before the frame is drawn.
    if (visible && (stale_ || pending_row_ >= 0 || (track_ && !m.gliding)) &&
        (viewport_.w > 0.0f || viewport_.h > 0.0f))
        replace_now(c);''', r'''    // Rows on their way, and copies waiting to go.
    const bool moving = transitions && transitions->advance(c.dt);

    // The rows changed, a position was asked for, the current row moved, or a
    // transition is playing, since the content was placed: placed again before
    // the frame is drawn.
    if (visible && (stale_ || pending_row_ >= 0 || (track_ && !m.gliding) || moving || !dying_.empty()) &&
        (viewport_.w > 0.0f || viewport_.h > 0.0f))
        replace_now(c);''')
c.save()

# ---- the transitioner plays for a list too ---------------------------------------------
vh = Patch('dil/runtime/dil_view_transition.h')
vh.rep(r'''#include "dil/runtime/dil.h"
#include "dil/runtime/dil_animation.h"''', r'''#include "dil/runtime/dil.h"
#include "dil/runtime/dil_animation.h"
#include "dil/runtime/dil_view.h"''')
vh.rep(r'''class ViewTransitioner : public PositionerHook
{
public:
    enum Kind : uint8_t { Add, Move, Populate };
    enum Which : uint8_t { X, Y, Opacity, Scale, Rotation };

    // The three transitions, any of which may be missing, and which of the five
    // each moves: bit 1 << Which.
    Transition* trans[3] = { nullptr, nullptr, nullptr };
    uint8_t     moves[3] = { 0, 0, 0 };''', r'''class ViewTransitioner : public PositionerHook, public ListTransitions
{
public:
    // A positioner's three, and a ListView's five more (v9): the same numbers
    // as ListTransitions::Kind.
    enum Which : uint8_t { X, Y, Opacity, Scale, Rotation };

    // The transitions, any of which may be missing, and which of the five each
    // moves: bit 1 << Which.
    Transition* trans[8] = {};
    uint8_t     moves[8] = {};''')
vh.rep(r'''    // PositionerHook
    void scan(const Ctx& c, const Positioner& p) override;
    Vec2 place(Item* it, int index, Vec2 at) override;
    void done() override;
    void swap() override;''', r'''    // PositionerHook
    void scan(const Ctx& c, const Positioner& p) override;
    Vec2 place(Item* it, int index, Vec2 at) override;
    void done() override;
    void swap() override;

    // ListTransitions (v9): positions in px here, dp in the runs.
    bool has(int kind) const override;
    void start(Item* it, int kind, int index, Vec2 from, Vec2 dest, float scale) override;
    bool shown(Item* it, Vec2 dest, Vec2& at) override;
    bool running(const Item* it) const override;
    void forget(const Item* it) override;
    bool advance(float dt) override { return step(dt); }
    void swap_shown() override { swap(); }''')
vh.rep(r'''    Run*  run_of(const Item* it);''', r'''    Run*  run_of(const Item* it);
    const Run* run_of(const Item* it) const;''')
vh.save()

vc = Patch('dil/runtime/dil_view_transition.cpp')
vc.rep(r'''ViewTransitioner::Run* ViewTransitioner::run_of(const Item* it)
{
    for (Run& r : runs_)
        if (r.item == it)
            return &r;
    return nullptr;
}''', r'''ViewTransitioner::Run* ViewTransitioner::run_of(const Item* it)
{
    for (Run& r : runs_)
        if (r.item == it)
            return &r;
    return nullptr;
}

const ViewTransitioner::Run* ViewTransitioner::run_of(const Item* it) const
{
    for (const Run& r : runs_)
        if (r.item == it)
            return &r;
    return nullptr;
}

//-----------------------------------------------------------------------------
// A ListView's (v9): told what to play, rather than working it out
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
        for (size_t i = 0; i < runs_.size(); ++i)
            if (&runs_[i] == r)
            {
                runs_.erase(runs_.begin() + (std::ptrdiff_t)i);
                break;
            }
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
    for (size_t i = 0; i < runs_.size(); ++i)
        if (runs_[i].item == it)
        {
            runs_.erase(runs_.begin() + (std::ptrdiff_t)i);
            return;
        }
}''')
vc.save()
print('ok')
