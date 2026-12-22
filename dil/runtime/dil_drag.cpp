// DIL device runtime: DragHandler.
//
// Its own translation unit, so a screen that drags nothing links none of it.

#include "dil/runtime/dil.h"

namespace dil {

void DragHandler::handle_press(const Ctx&, EventPoint& p)
{
    if (point_ >= 0)
        return;   // one finger; two are a pinch

    point_    = p.id;
    active_   = false;
    active_x_ = 0.0f;
    active_y_ = 0.0f;
    cx_       = p.pos.x;
    cy_       = p.pos.y;
    px_       = p.pos.x;
    py_       = p.pos.y;
    vx_       = 0.0f;
    vy_       = 0.0f;

    // Passively, so a ScrollView underneath still hears the press: whichever of
    // the two passes its threshold first takes the gesture.
    grab_passive(p);
}

void DragHandler::handle_move(const Ctx& c, EventPoint& p)
{
    if (p.id != point_)
        return;

    cx_ = p.pos.x;
    cy_ = p.pos.y;
    vx_ = p.velocity.x;
    vy_ = p.velocity.y;

    if (!active_)
    {
        // Only movement along an axis this handler follows counts, so a
        // horizontal drag never starts a vertical-only one.
        const float t  = threshold >= 0.0f ? threshold : drag_threshold(c);
        const float dx = x_axis ? p.pos.x - p.press_pos.x : 0.0f;
        const float dy = y_axis ? p.pos.y - p.press_pos.y : 0.0f;
        if (dx * dx + dy * dy <= t * t)
            return;
        if (!grab_exclusive(c, p))
            return;

        // From here rather than from the press, so what follows the drag does
        // not jump by the threshold the moment it starts.
        active_ = true;
        ox_     = p.pos.x;
        oy_     = p.pos.y;
        if (target)
        {
            tx0_ = target->x;
            ty0_ = target->y;
        }
        if (on_active_changed)
            on_active_changed(active_changed_ctx);
        return;
    }

    if (p.exclusive != this)
        return;

    active_x_ = x_axis ? p.pos.x - ox_ : 0.0f;
    active_y_ = y_axis ? p.pos.y - oy_ : 0.0f;

    // The target follows, from where it was as the drag started -- by what
    // the finger went in the coordinates the target's x and y are in, its
    // parent's: half as far inside a parent drawn twice the size, along the
    // parent's own axes inside one that is turned (map the point into the
    // parent too). It was the distance on the screen, so a thing dragged in a
    // zoomed or turned holder ran ahead of the finger or off beside it.
    if (target)
    {
        float mx = p.pos.x - ox_, my = p.pos.y - oy_;
        if (const Item* in = target->parent)
        {
            const Vec2 from = in->to_local(Vec2(ox_, oy_)), to = in->to_local(p.pos);
            mx = to.x - from.x;
            my = to.y - from.y;
        }
        if (x_axis)
            target->x = fit(tx0_ + mx, x_min, x_max);
        if (y_axis)
            target->y = fit(ty0_ + my, y_min, y_max);
        relayout(target);
        request_layout();
        if (on_target_moved)
            on_target_moved(target_moved_ctx);
    }
    if (on_translation_changed)
        on_translation_changed(translation_changed_ctx);
}

// What this drag moved joins what earlier ones did, which is what
// `translation` is; `activeTranslation` goes back to nothing.
void DragHandler::finish(bool keep)
{
    const bool was = active_;
    if (keep)
    {
        kept_x_ += active_x_;
        kept_y_ += active_y_;
    }
    active_   = false;
    active_x_ = 0.0f;
    active_y_ = 0.0f;
    point_    = -1;

    if (was && on_active_changed)
        on_active_changed(active_changed_ctx);
}

void DragHandler::handle_release(const Ctx&, EventPoint& p)
{
    if (p.id != point_)
        return;
    vx_ = p.velocity.x;   // how it was moving as it left
    vy_ = p.velocity.y;
    finish(true);
}

void DragHandler::handle_cancel(const Ctx&, EventPoint& p)
{
    if (p.id != point_)
        return;
    vx_ = 0.0f;   // a taken-away point was not flicked
    vy_ = 0.0f;
    finish(true);
}

} // namespace dil
