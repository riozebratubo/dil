// DIL animation elements: SequentialAnimation and ParallelAnimation. See
// dil_animation.h.

#include "dil/runtime/dil_animation.h"

namespace dil {

// ---- SequentialAnimation ----------------------------------------------------

float SequentialAnimation::duration() const
{
    float sum = 0.0f;
    for (const Animation* k : kids_)
    {
        const float t = k->total();
        if (t < 0.0f)
            return -1.0f;
        sum += t;
    }
    return sum;
}

void SequentialAnimation::begin(bool backward)
{
    at_ = 0;
    if (!kids_.empty())
        kid(0)->rewind(backward);
}

float SequentialAnimation::advance(float ms)
{
    while (at_ < kids_.size())
    {
        const float left = kid(at_)->run(ms);
        if (left < 0.0f)
            return -1.0f;
        ms = left;
        if (++at_ < kids_.size())
            kid(at_)->rewind(backward());
    }
    return ms;
}

void SequentialAnimation::finish()
{
    while (at_ < kids_.size())
    {
        kid(at_)->run_to_end();
        if (++at_ < kids_.size())
            kid(at_)->rewind(backward());
    }
}

// ---- ParallelAnimation ------------------------------------------------------

float ParallelAnimation::duration() const
{
    float most = 0.0f;
    for (const Animation* k : kids_)
    {
        const float t = k->total();
        if (t < 0.0f)
            return -1.0f;
        if (t > most)
            most = t;
    }
    return most;
}

void ParallelAnimation::begin(bool backward)
{
    done_.assign(kids_.size(), 0);
    for (Animation* k : kids_)
        k->rewind(backward);
}

float ParallelAnimation::advance(float ms)
{
    // The pass ends with its last child, and what that child left over is
    // what the pass leaves: the least left over of those ending now.
    float least = ms;
    bool  all   = true;
    for (size_t i = 0; i < kids_.size(); ++i)
    {
        if (done_[i])
            continue;
        const float left = kids_[i]->run(ms);
        if (left < 0.0f)
        {
            all = false;
            continue;
        }
        done_[i] = 1;
        if (left < least)
            least = left;
    }
    return all ? least : -1.0f;
}

void ParallelAnimation::finish()
{
    for (size_t i = 0; i < kids_.size(); ++i)
        if (!done_[i])
        {
            kids_[i]->run_to_end();
            done_[i] = 1;
        }
}

} // namespace dil
