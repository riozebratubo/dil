// DIL animation elements: PauseAnimation, PropertyAction and ScriptAction. See
// dil_animation.h.

#include "dil/runtime/dil_animation.h"

namespace dil {

float PauseAnimation::advance(float d)
{
    elapsed_ += d;
    return elapsed_ >= ms ? elapsed_ - ms : -1.0f;
}

float ActionAnimation::advance(float ms)
{
    if (!done_)
    {
        done_ = true;
        if (fn)
            fn(fn_ctx);
    }
    return ms;
}

void ActionAnimation::finish()
{
    advance(0.0f);
}

} // namespace dil
