// DIL animation: a Behavior's animation tree moving a property. See dil_anim.h.
//
// Its own translation unit, so a UI whose Behaviors are all plain curves links
// none of it.

#include "dil/runtime/dil_anim.h"

namespace dil {

void AnimTree::set(const float* v, int n)
{
    Anim::set(v, n);
    if (tree_ && root_)
        root_->stop();
    tree_ = false;
    held_ = false;
}

void AnimTree::to(const float* v, int n, AnimSpec spec)
{
    // A reused copy taking its new row (AnimSnapScope): there at once, its tree
    // stopped -- what it shows is another row, not a change to animate.
    if (anim_snapping() && !spec.is_hold())
    {
        if (tree_ && root_)
            root_->stop();
        tree_  = false;
        held_  = false;
        Anim::set(v, n);
        wrote_ = true;
        return;
    }

    // A transition's: aimed, and moved by it.
    if (spec.is_hold())
    {
        if (!has_)
        {
            set(v, n);
            return;
        }
        if (tree_ && root_)
            root_->stop();
        tree_    = false;
        running_ = false;
        n_       = (uint8_t)n;
        for (int i = 0; i < n; ++i)
            to_[i] = v[i];
        held_   = true;
        holder_ = spec.holder;
        return;
    }

    // Aimed again where it is already going, a held value stays held: the
    // transition carries on.
    if (held_)
    {
        bool same = n == n_;
        for (int i = 0; same && i < n; ++i)
            same = to_[i] == v[i];
        if (same && holder_ && holder_->running())
            return;
        held_ = false;
        if (same)
        {
            // Its transition was stopped short: straight to where it was sent.
            for (int i = 0; i < n; ++i)
                cur_[i] = to_[i];
            wrote_ = true;
            return;
        }
        // From where the transition left it.
        if (spec.ms > 0.0f && spec.iterations != 0)
        {
            move(v, n, spec);
            return;
        }
        if (!(spec.ms < 0.0f && root_))
        {
            Anim::set(v, n);
            return;
        }
        for (int i = 0; i < n; ++i)
            to_[i] = cur_[i] + 1.0f;   // unlike `v`, so the Behavior's tree starts below
    }

    // A curve: a jump, or a transition's animation taking over.
    if (spec.ms >= 0.0f || !root_)
    {
        if (tree_ && root_)
        {
            root_->stop();
            tree_ = false;
            // From where the tree left it, along the transition's curve, whatever
            // the tree was heading for.
            if (has_ && spec.ms > 0.0f && spec.iterations != 0)
            {
                move(v, n, spec);
                return;
            }
            // A jump (its Behavior switched off, a snap): straight to `v`.
            // Anim::to compares `v` with to_, which still holds where the
            // tree was heading: sent there again, it kept the value where the
            // tree was stopped, for good -- an app's task buttons, eased from
            // 0 to their places as a bar's rows were made anew after a sleep,
            // stayed 87% of the way there, each over the next (2026-12-06).
            Anim::set(v, n);
            wrote_ = true;
            return;
        }
        Anim::to(v, n, spec);
        return;
    }

    bool same = has_ && n == n_;
    for (int i = 0; same && i < n; ++i)
        same = to_[i] == v[i];
    if (same)
        return;

    if (!has_)
    {
        set(v, n);
        return;
    }

    n_ = (uint8_t)n;
    for (int i = 0; i < n; ++i)
        to_[i] = v[i];
    running_ = false;   // the curve, if one was running, gives way to the tree
    tree_    = true;
    root_->restart();
}

bool AnimTree::step(float dt)
{
    if (held_ || wrote_)
    {
        const bool moved = wrote_;
        wrote_ = false;
        if (held_)
            return moved;
        if (moved && !tree_ && !Anim::running())
            return true;   // settled by to() since the last step
    }
    if (!tree_)
        return Anim::step(dt);
    const bool moved = root_->tick(dt, true);
    if (!root_->running())
        tree_ = false;
    return moved;
}

bool AnimTree::running() const
{
    if (held_)
        return false;   // the transition holding it is what runs
    return tree_ ? root_->running() : Anim::running();
}

void AnimTree::held_write_cb(void* self, const float* v)
{
    AnimTree* const t = static_cast<AnimTree*>(self);
    if (!t->held_)
        return;
    for (int i = 0; i < t->n_; ++i)
        t->cur_[i] = v[i];
    t->wrote_ = true;
}

void AnimTree::held_jump_cb(void* self)
{
    AnimTree* const t = static_cast<AnimTree*>(self);
    if (!t->held_)
        return;
    for (int i = 0; i < t->n_; ++i)
        t->cur_[i] = t->to_[i];
    t->wrote_ = true;
}

void AnimTree::write_cb(void* self, const float* v)
{
    AnimTree* const t = static_cast<AnimTree*>(self);
    for (int i = 0; i < t->n_; ++i)
        t->cur_[i] = v[i];
}

void AnimTree::read_cb(void* self, float* v)
{
    const AnimTree* const t = static_cast<AnimTree*>(self);
    for (int i = 0; i < t->n_; ++i)
        v[i] = t->cur_[i];
}

bool AnimTree::target_cb(void* self, float* v)
{
    const AnimTree* const t = static_cast<AnimTree*>(self);
    for (int i = 0; i < t->n_; ++i)
        v[i] = t->to_[i];
    return true;
}

} // namespace dil
