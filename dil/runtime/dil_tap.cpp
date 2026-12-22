// DIL device runtime: TapHandler, and so `onClicked`.
//
// Its own translation unit, so a screen with nothing to tap links none of it.

#include "dil/runtime/dil.h"

namespace dil {
namespace {

// Whether the point has travelled past the drag threshold since it went down.
bool travelled(const Ctx& c, const EventPoint& p)
{
    const float t  = drag_threshold(c);
    const float dx = p.pos.x - p.press_pos.x;
    const float dy = p.pos.y - p.press_pos.y;
    return dx * dx + dy * dy > t * t;
}

} // namespace

float TapHandler::threshold_ms() const
{
    if (long_press_threshold >= 0.0f)
        return long_press_threshold;
    return accept_press ? 400.0f : 800.0f;
}

// `pressed` is a property a screen can bind to, so a change in it is announced.
void TapHandler::set_pressed(int32_t id)
{
    const bool was = point_ >= 0;
    point_ = id;
    if ((point_ >= 0) != was && on_pressed_changed)
        on_pressed_changed(pressed_changed_ctx);
}

void TapHandler::give_up(EventPoint& p)
{
    set_pressed(-1);
    held_       = 0.0f;
    long_fired_ = false;
    ungrab(p);
}

void TapHandler::handle_press(const Ctx& c, EventPoint& p)
{
    if (point_ >= 0)
        return;   // one finger at a time

    held_       = 0.0f;
    long_fired_ = false;
    set_pressed(p.id);

    // DragThreshold holds the point passively, so a list underneath can take a
    // drag away; every other policy makes the point this handler's at once.
    if (policy == Policy::DragThreshold)
        grab_passive(p);
    else
        grab_exclusive(c, p);

    if (accept_press)
        p.accepted = true;
}

void TapHandler::handle_move(const Ctx& c, EventPoint& p)
{
    if (p.id != point_)
        return;

    switch (policy)
    {
    case Policy::DragThreshold:
        // A drag, not a tap: let whatever scrolls or drags have it.
        if (travelled(c, p))
            give_up(p);
        break;
    case Policy::WithinBounds:
        if (!contains(p.pos))
            give_up(p);
        break;
    default:
        break;   // ReleaseWithinBounds and DragWithinBounds keep the point
    }
}

void TapHandler::handle_hold(const Ctx& c, EventPoint& p)
{
    if (p.id != point_)
        return;

    held_ = (float)(c.time - p.press_frame);
    const float threshold = threshold_ms();
    const bool  waiting   = !long_fired_ && threshold > 0.0f;
    // timeHeld is a reading that grows while the finger is down:
    // every frame while something reads it. Nothing reading it, only the frame
    // the long press is due in -- a held button no longer redrew the screen at
    // the display's rate for as long as it was held.
    if (held_read_)
        want_next_frame();
    else if (waiting && held_ * 1000.0f < threshold)
        want_frame_at(p.press_frame + (double)threshold / 1000.0);
    if (!waiting)
        return;
    if (held_ * 1000.0f < threshold)
        return;

    long_fired_ = true;
    if (on_long_pressed)
        on_long_pressed(long_pressed_ctx);
}

void TapHandler::handle_release(const Ctx& c, EventPoint& p)
{
    if (p.id != point_)
        return;

    // Held past the threshold, it was a long press and not a tap
    // TapHandler has it (m_longPressed). The TapHandler `onClicked` writes
    // clicks after a hold unless onPressAndHold took it, as MouseArea does.
    const bool was_long = long_fired_ && (!accept_press || on_long_pressed);
    set_pressed(-1);
    held_       = 0.0f;
    long_fired_ = false;

    const bool moved  = policy == Policy::DragThreshold && travelled(c, p);
    const bool inside = contains(p.pos);
    if (moved || !inside)
    {
        taps_ = 0;
        return;
    }
    if (was_long)
        return;   // taps_ as it was, and so tapCount

    // A second tap soon after the first, and near it, is a double tap. "Near"
    // is twice the drag threshold, so two taps by one finger count even when
    // the finger does not land in exactly the same place.
    const float slop = drag_threshold(c) * 2.0f;
    const float dx   = p.pos.x - last_tap_x_;
    const float dy   = p.pos.y - last_tap_y_;
    const bool  near  = dx * dx + dy * dy <= slop * slop;
    const bool  quick = (c.time - last_tap_) * 1000.0 <= (double)double_tap_interval;
    taps_ = (near && quick) ? taps_ + 1 : 1;

    last_tap_   = c.time;
    last_tap_x_ = p.pos.x;
    last_tap_y_ = p.pos.y;

    if (on_tapped)
        on_tapped(tap_ctx);
    if (taps_ == 2 && on_double_tapped)
        on_double_tapped(double_tapped_ctx);
}

void TapHandler::handle_cancel(const Ctx&, EventPoint& p)
{
    if (p.id != point_)
        return;
    set_pressed(-1);
    held_       = 0.0f;
    long_fired_ = false;
}

} // namespace dil
