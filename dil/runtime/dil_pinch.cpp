// DIL device runtime: PinchHandler.
//
// Its own translation unit, so a screen that never pinches links none of it.

#include "dil/runtime/dil.h"

#include <math.h>

namespace dil {

namespace {

float wrap_degrees(float d)
{
    while (d > 180.0f)  d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

} // namespace

// What the points say right now: their centroid, how far they are from it on
// average, and the angle of each about it. False once one of them has gone.
bool PinchHandler::measure(float& span, float* angles, float& cx, float& cy) const
{
    if (count_ <= 0)
        return false;
    const EventPoint* pts[kMaxPoints];
    float             sx = 0.0f, sy = 0.0f;
    for (int i = 0; i < count_; ++i)
    {
        pts[i] = point_by_id(points_[i]);
        if (!pts[i])
            return false;
        sx += pts[i]->pos.x;
        sy += pts[i]->pos.y;
    }
    cx = sx / (float)count_;
    cy = sy / (float)count_;
    float dist = 0.0f;
    for (int i = 0; i < count_; ++i)
    {
        const float dx = pts[i]->pos.x - cx;
        const float dy = pts[i]->pos.y - cy;
        dist += sqrtf(dx * dx + dy * dy);
        if (angles)
            angles[i] = atan2f(dy, dx) * 57.29577951308232f;
    }
    span = dist / (float)count_;
    return true;
}

void PinchHandler::begin(const Ctx& c)
{
    float span = 0.0f, cx = 0.0f, cy = 0.0f;
    if (!measure(span, nullptr, cx, cy) || span <= 0.0f)
        return;

    // Every point belongs to the pinch now, so a list underneath stops following
    // whichever of them it was watching. One whose holder will not let it go
    // (a MouseArea with preventStealing, dragging a point) leaves the pinch
    // inactive: active anyway, it zoomed while the other went on
    // moving under the same finger.
    for (int i = 0; i < count_; ++i)
        if (EventPoint* p = point_by_id(points_[i]))
            if (!grab_exclusive(c, *p))
                return;

    active_          = true;
    active_scale_    = 1.0f;
    active_rotation_ = 0.0f;
    base_scale_      = 1.0f;
    base_rotation_   = 0.0f;
    base_tx_         = 0.0f;
    base_ty_         = 0.0f;
    tx_              = 0.0f;
    ty_              = 0.0f;
    restart();
    if (target)
    {
        t_x0_     = target->x;
        t_y0_     = target->y;
        t_s0_     = target->scale;
        t_r0_     = target->rotation;
        t_pivot0_ = target->origin_point();
        // The limits are on the target's scale and rotation as they are now,
        // not on what earlier gestures added up to: a target that starts
        // scaled, or that the app put back ("Reset zoom"), went past
        // maximumScale under the fingers and then had a dead zone coming
        // back -- or could not be zoomed at all (review 2026-11-21d #1). A
        // 6's persistentScale follows the target the same way.
        kept_scale_    = t_s0_ > 0.0f ? t_s0_ : 1.0f;
        kept_rotation_ = t_r0_;
    }

    if (on_active_changed)
        on_active_changed(active_changed_ctx);
}

// From the points down now: what the gesture has come to is kept, and it goes
// on from here, so a finger landing or lifting moves nothing by itself.
void PinchHandler::restart()
{
    base_scale_    = active_scale_;
    base_rotation_ = active_rotation_;
    base_tx_       = tx_;
    base_ty_       = ty_;
    turn_          = 0.0f;
    measure(start_span_, start_angles_, start_cx_, start_cy_);
    cx_ = start_cx_;
    cy_ = start_cy_;
}

void PinchHandler::update(const Ctx&)
{
    float span = 0.0f, cx = 0.0f, cy = 0.0f;
    float angles[kMaxPoints];
    if (!active_ || !measure(span, angles, cx, cy))
        return;
    // Points that have met say nothing about the scale or the angle: such a
    // frame is passed over, the last spread kept. Taken in, it dropped the
    // scale to the minimum, and a spread of 0 kept by it stopped every update
    // after it until a finger landed or lifted (review 2026-11-22d #7). One
    // kept from a restart() while they met is measured again from here.
    if (span < 0.5f)
        return;
    if (start_span_ < 0.5f)
    {
        start_span_ = span;
        for (int i = 0; i < count_; ++i)
            start_angles_[i] = angles[i];
        return;
    }

    // Step by step: this update's
    // change multiplied in, and what that comes to held within the limits.
    // Worked out from the whole gesture's spread instead, fingers opened past
    // maximumScale had to close all that way again before the picture shrank
    // (review 2026-11-21d #1). start_span_ is the last update's spread.
    active_scale_ = fit(active_scale_ * span / start_span_, minimum_scale / kept_scale_,
                        maximum_scale / kept_scale_);
    start_span_ = span;

    // The turn since the last update, added up: each finger's change is the
    // short way round, which a frame's worth of movement always is, and the
    // sum goes past half a turn and on as the fingers do. Measured from where
    // they started instead, it wrapped at 180 degrees -- and with fingers that
    // wrapped on different frames, the average snapped the target round (so
    // the deltas are summed).
    float delta = 0.0f;
    for (int i = 0; i < count_; ++i)
    {
        delta += wrap_degrees(angles[i] - start_angles_[i]);
        start_angles_[i] = angles[i];
    }
    // Held within the limits the same way, step by step.
    turn_ += delta / (float)count_;
    active_rotation_ = fit(active_rotation_ + delta / (float)count_, minimum_rotation - kept_rotation_,
                           maximum_rotation - kept_rotation_);

    tx_ = base_tx_ + (cx - start_cx_);
    ty_ = base_ty_ + (cy - start_cy_);
    cx_ = cx;
    cy_ = cy;

    if (target)
        move_target();
    if (on_updated)
        on_updated(updated_ctx);
}

// The target scaled and turned about its transformOrigin, and moved so that
// the point that was under the fingers as the gesture began is under them now.
void PinchHandler::move_target()
{
    const float s1 = fit(t_s0_ * active_scale_, minimum_scale, maximum_scale);
    const float r1 = fit(t_r0_ + active_rotation_, minimum_rotation, maximum_rotation);
    const float k  = t_s0_ != 0.0f ? s1 / t_s0_ : 1.0f;

    // v: from the turning point to where the fingers' centroid was, as the
    // translation so far counts it. Turned and scaled with the item, it says
    // where that point of the item has gone; the item moves the difference.
    const Vec2  v(cx_ - tx_ - t_pivot0_.x, cy_ - ty_ - t_pivot0_.y);
    const Vec2  rv = Mat2D::rotation(r1 - t_r0_).map(v);
    float dx = tx_ + v.x - k * rv.x;
    float dy = ty_ + v.y - k * rv.y;

    // That is on the screen; the target's x and y are in its parent's
    // coordinates, which a parent that is scaled or turned has its own of
    // (see DragHandler::handle_move).
    if (const Item* in = target->parent)
    {
        const Vec2 zero = in->to_local(Vec2(0.0f, 0.0f)), by = in->to_local(Vec2(dx, dy));
        dx = by.x - zero.x;
        dy = by.y - zero.y;
    }

    if (x_axis)
        target->x = fit(t_x0_ + dx, x_min, x_max);
    if (y_axis)
        target->y = fit(t_y0_ + dy, y_min, y_max);
    target->scale    = s1;
    target->rotation = r1;
    relayout(target);
    request_layout();
    if (on_target_moved)
        on_target_moved(target_moved_ctx);
}

void PinchHandler::end()
{
    const bool was = active_;

    kept_scale_    *= active_scale_;
    kept_rotation_ += active_rotation_;
    active_scale_    = 1.0f;
    active_rotation_ = 0.0f;
    base_scale_      = 1.0f;
    base_rotation_   = 0.0f;
    active_          = false;

    if (was && on_active_changed)
        on_active_changed(active_changed_ctx);
}

void PinchHandler::handle_press(const Ctx& c, EventPoint& p)
{
    if (count_ >= kMaxPoints)
        return;
    for (int i = 0; i < count_; ++i)
        if (points_[i] == p.id)
            return;

    points_[count_++] = p.id;
    grab_passive(p);
    cx_ = p.pos.x;
    cy_ = p.pos.y;

    // Fingers already down inside the item that this one never heard of -- an
    // item above took their press (a MouseArea over the whole canvas) and
    // nothing under it heard it -- are the pinch's too, which hands a
    // handler every point of the touch when a new one lands.
    if (count_ < minimum_point_count)
    {
        EventPoint* down[kMaxPoints];
        const int   n = points_down(down, kMaxPoints);
        for (int i = 0; i < n && count_ < kMaxPoints; ++i)
        {
            EventPoint& o    = *down[i];
            bool        have = false;
            for (int k = 0; k < count_; ++k)
                have = have || points_[k] == o.id;
            if (have || !contains(o.pos))
                continue;
            points_[count_++] = o.id;
            grab_passive(o);
        }
    }

    if (active_)
    {
        // One more finger: within the counts it joins the gesture, past them
        // it ends it.
        if (wants_active())
        {
            if (EventPoint* q = point_by_id(p.id))
                grab_exclusive(c, *q);
            restart();
        }
        else
            end();
    }
    else if (wants_active())
        begin(c);
}

void PinchHandler::handle_move(const Ctx& c, EventPoint& p)
{
    bool ours = false;
    for (int i = 0; i < count_; ++i)
        ours = ours || points_[i] == p.id;
    if (!ours)
        return;
    // Enough fingers down but not its own yet (a holder that would not let one
    // go when the last landed): asked again as they move.
    if (!active_ && wants_active())
        begin(c);
    update(c);
}

void PinchHandler::handle_release(const Ctx& c, EventPoint& p)
{
    int at = -1;
    for (int i = 0; i < count_; ++i)
        if (points_[i] == p.id)
            at = i;
    if (at < 0)
        return;
    for (int i = at; i + 1 < count_; ++i)
        points_[i] = points_[i + 1];
    points_[--count_] = -1;

    // One fewer: the gesture goes on from the points left while there are
    // enough of them, and ends when there are not. Those left keep their place,
    // so a finger landing later starts a new pinch with them.
    if (active_)
    {
        if (wants_active())
            restart();
        else
            end();
    }
    else if (wants_active())
        begin(c);
}

void PinchHandler::handle_cancel(const Ctx& c, EventPoint& p)
{
    handle_release(c, p);
}

} // namespace dil
