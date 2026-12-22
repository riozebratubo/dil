// DIL animation elements: ParentAnimation. See dil_animation.h.
//
// Its animations run as a ParallelAnimation's do; the x and y a ParentChange
// gives are moved by them from where the item was on the screen, which the
// component sees to when it moves the item. What is its own is `via`: while it
// runs, an item a ParentChange moves is held there -- painted with via's
// children, above what via is above -- and goes where the state puts it when
// the animation ends, or is stopped.

#include "dil/runtime/dil_animation.h"

#include <algorithm>

namespace dil {

ParentAnimation::~ParentAnimation()
{
    transit_forget(this);
}

void ParentAnimation::set_items(Item* const* items, int count)
{
    items_.assign(items, items + count);
}

void ParentAnimation::prime()
{
    ParallelAnimation::prime();
    armed_ = true;
}

bool ParentAnimation::route(Item* it, ItemContainer* home, int at)
{
    if (!armed_ || !via || via == home ||
        std::find(items_.begin(), items_.end(), it) == items_.end())
        return false;
    transit_begin(it, via, home, at, this);
    return true;
}

void ParentAnimation::land()
{
    armed_ = false;
    transit_end(this);
}

void ParentAnimation::halted()
{
    ParallelAnimation::halted();
    land();
}

float ParentAnimation::advance(float d)
{
    const float left = ParallelAnimation::advance(d);
    if (left >= 0.0f)
        land();
    return left;
}

void ParentAnimation::finish()
{
    ParallelAnimation::finish();
    land();
}

} // namespace dil
