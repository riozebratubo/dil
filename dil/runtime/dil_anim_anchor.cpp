// DIL animation elements: AnchorAnimation. See dil_animation.h.
//
// It moves nothing itself. It hands each item an AnchorMotion -- where the item
// was when the state changed, and how far along it is -- and the container
// holding the item blends that with where the item's anchors put it, as it
// places it. So what the anchors follow can move while the item does, and what
// follows the item follows it on the way.

#include "dil/runtime/dil_animation.h"

namespace dil {

void AnchorAnimation::set_items(Item* const* items, int count)
{
    items_.assign(items, items + count);
    motions_.assign((size_t)count, AnchorMotion{});
}

// The frame the state changes in, before the new anchors are laid out: where
// each item is now, held there until the animation first ticks.
void AnchorAnimation::prime()
{
    for (size_t i = 0; i < items_.size(); ++i)
    {
        Item* const it = items_[i];
        if (!it->anchors || !it->parent)
            continue;
        // Every parent an AnchorChanges can use places children by x and y.
        const Vec2    o = static_cast<ItemContainer*>(it->parent)->child_origin();
        AnchorMotion& m = motions_[i];
        m.from = Rect{ it->frame.x - o.x, it->frame.y - o.y, it->frame.w, it->frame.h };
        m.k    = 0.0f;
        m.live = true;
        it->anchors->motion = &m;
        relayout(it);
    }
    primed_  = true;
    live_    = true;
    layout_  = true;
    elapsed_ = 0.0f;
}

void AnchorAnimation::halted()
{
    if (live_)
        release();
}

void AnchorAnimation::begin(bool)
{
    if (!primed_)
        prime();   // started some other way than by a state change
    primed_  = false;
    elapsed_ = 0.0f;
}

void AnchorAnimation::put(float k)
{
    for (size_t i = 0; i < motions_.size(); ++i)
    {
        motions_[i].k = k;
        if (motions_[i].live)
            rearrange(items_[i]->parent);   // it places the item, from here to its anchors
    }
}

// The items go back to their anchors alone; the component lays them out once
// more to put them there.
void AnchorAnimation::release()
{
    for (size_t i = 0; i < items_.size(); ++i)
    {
        motions_[i].live = false;
        Item* const it   = items_[i];
        if (it->anchors && it->anchors->motion == &motions_[i])
            it->anchors->motion = nullptr;
        relayout(it);
    }
    live_   = false;
    layout_ = true;
}

float AnchorAnimation::advance(float d)
{
    elapsed_ += d;
    if (ms <= 0.0f || elapsed_ >= ms)
    {
        finish();
        return ms <= 0.0f ? elapsed_ : elapsed_ - ms;
    }
    const float p = elapsed_ / ms;
    put(backward() ? 1.0f - ease(easing, 1.0f - p) : ease(easing, p));
    return -1.0f;
}

void AnchorAnimation::finish()
{
    put(1.0f);
    release();
}

} // namespace dil
