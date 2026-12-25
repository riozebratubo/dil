// DIL device runtime: MouseArea, the one input element that is an Item.
//
// Its own translation unit, so a screen without one links none of it.

#include "dil/runtime/dil.h"

namespace dil {

MouseArea::MouseArea()
{
    // Before attach(): that is what puts a hover-watching handler on the list.
    area_.wants_hover = true;
    area_.attach(*this);
}

MouseArea::Area::Area(MouseArea& a) : PointerHandler(Kind::MouseArea), a_(a)
{
    // An area grabs the way items do, and it hears every button: which
    // ones it acts on is `acceptedButtons`, checked when a press arrives.
    item_like  = true;
    mouse_area = true;
    buttons    = 0xFF;
}

void MouseArea::set_contains_mouse(bool in, PointerDevice by)
{
    by_mouse_ = in && by != PointerDevice::Touch;
    set_contains_mouse(in);
}

void MouseArea::set_contains_mouse(bool in)
{
    if (!in)
        by_mouse_ = false;
    if (in == contains_mouse_)
        return;
    contains_mouse_ = in;
    if (in)
    {
        if (on_entered)
            on_entered(entered_ctx);
    }
    else if (on_exited)
    {
        on_exited(exited_ctx);
    }
}

bool& MouseArea::drag_filter_children()
{
    return area_.filters;
}

bool MouseArea::drag_filter_children() const
{
    return area_.filters;
}

// A point's speed in `it`'s own axes -- the screen's, turned and scaled as
// to_local() turns a place.
static Vec2 local_velocity(const Item& it, const EventPoint& p)
{
    const Vec2 at = it.to_local(p.pos);
    const Vec2 on = it.to_local(Vec2(p.pos.x + p.velocity.x, p.pos.y + p.velocity.y));
    return Vec2(on.x - at.x, on.y - at.y);
}

void MouseArea::Area::handle_press(const Ctx& c, EventPoint& p)
{
    if (a_.point_ >= 0)
    {
        // Busy with one finger, it is still what lies here for the next: a
        // second finger landing on a button that is held, or on a slider
        // being dragged, went through it and pressed -- and on lifting,
        // clicked -- whatever lay behind (the row behind a row's button).
        // Controls take the point and ignore it. Not an area that only
        // watches a child's press, and not one that hands clicks on anyway.
        if (!a_.filtering_ && !a_.propagate_composed_events && p.id != a_.point_ &&
            (!p.exclusive || p.exclusive == this) && (a_.accepted_buttons & p.button) != 0)
            p.covered = p.accepted = true;
        return;
    }
    if ((a_.accepted_buttons & p.button) == 0)
        return;

    // drag.filterChildren: a press something inside took is watched, and
    // taken over once it is a drag of the target. Nothing else is said of it.
    if (p.exclusive && p.exclusive != this)
    {
        if (!a_.drag_target)
            return;
        a_.filtering_    = true;
        a_.drag_active_  = false;
        a_.drag_from_x_  = a_.drag_target->x;
        a_.drag_from_y_  = a_.drag_target->y;
        a_.drag_press_x_ = p.pos.x;
        a_.drag_press_y_ = p.pos.y;
        a_.point_        = p.id;
        a_.button_       = p.button;
        grab_passive(p);
        return;
    }
    a_.filtering_ = false;

    a_.accepted = true;   // what onPressed may say no with
    a_.drag_active_ = false;
    if (a_.drag_target)
    {
        a_.drag_from_x_  = a_.drag_target->x;
        a_.drag_from_y_  = a_.drag_target->y;
        a_.drag_press_x_ = p.pos.x;
        a_.drag_press_y_ = p.pos.y;
    }
    a_.point_   = p.id;
    a_.button_  = p.button;
    a_.press_mouse_ = p.device == PointerDevice::Mouse;
    a_.inside_  = true;
    a_.held_    = false;
    a_.hold_told_ = false;
    // In the area's own coordinates, as the hover is: inside something
    // scaled or turned, mouseX and the x and y a handler is told were the
    // screen's less the area's corner -- a Slider in a holder drawn twice the
    // size read a press at its middle as its far end.
    {
        const Vec2 at = a_.to_local(p.pos);
        a_.mx_ = at.x;
        a_.my_ = at.y;
    }
    a_.seen_    = true;
    a_.set_contains_mouse(true, p.device);

    if (a_.on_pressed)
        a_.on_pressed(a_.pressed_ctx, a_.mouse_x() / c.scale, a_.mouse_y() / c.scale, (int)p.button);

    // `accepted = false` in the handler: the press goes on to whatever is
    // underneath, and this area hears no more of it.
    if (!a_.accepted)
    {
        a_.point_ = -1;
        // A mouse over it is still over it; a finger is not hovering, and
        // with the press handed on, nothing here would hear it lift to say
        // it left -- a TextField's outline stayed in its hover colour after
        // a tap.
        a_.set_contains_mouse(a_.hover_enabled && p.device == PointerDevice::Mouse && contains(p.pos), p.device);
        return;
    }

    if (!a_.propagate_composed_events)
        p.accepted = true;
    grab_exclusive(c, p);
}

void MouseArea::Area::handle_move(const Ctx& c, EventPoint& p)
{
    if (p.id != a_.point_)
        return;

    {
        const Vec2 at = a_.to_local(p.pos);
        a_.mx_ = at.x;
        a_.my_ = at.y;
    }
    {
        // In the area's own axes, as mouseX and mouseY are: the screen's speed
        // threw a row swiped in a turned holder the wrong way (review 2026-11-13b).
        const Vec2 v = local_velocity(a_, p);
        a_.vx_ = v.x;
        a_.vy_ = v.y;
    }
    a_.seen_ = true;

    // drag.target: past the threshold the target follows the finger.
    if (a_.drag_target)
    {
        const float dx = p.pos.x - a_.drag_press_x_;
        const float dy = p.pos.y - a_.drag_press_y_;
        const float t  = a_.drag_threshold_px >= 0.0f ? a_.drag_threshold_px : drag_threshold(c);
        if (!a_.drag_active_ && ((a_.drag_axis & 1) && fabsf(dx) > t || (a_.drag_axis & 2) && fabsf(dy) > t))
        {
            // Watching a child's press: the drag is this area's now, if the
            // child lets it go.
            if (a_.filtering_)
            {
                if (!grab_exclusive(c, p))
                    return;
                a_.filtering_ = false;
                a_.inside_    = true;
                a_.seen_      = true;
            }
            a_.drag_active_ = true;
            // Smoothed, it starts from here: no jump by the threshold.
            if (a_.drag_smoothed)
            {
                a_.drag_press_x_ = p.pos.x;
                a_.drag_press_y_ = p.pos.y;
            }
        }
        if (a_.filtering_)
            return;
        if (a_.drag_active_)
        {
            float mx = p.pos.x - a_.drag_press_x_;
            float my = p.pos.y - a_.drag_press_y_;
            Item& it = *a_.drag_target;
            // What the finger went in the target's parent's coordinates,
            // which its x and y are in: see DragHandler::handle_move.
            if (const Item* in = it.parent)
            {
                const Vec2 from = in->to_local(Vec2(a_.drag_press_x_, a_.drag_press_y_)), to = in->to_local(p.pos);
                mx = to.x - from.x;
                my = to.y - from.y;
            }
            if (a_.drag_axis & 1)
                it.x = fit(a_.drag_from_x_ + mx, a_.drag_min_x, a_.drag_max_x);
            if (a_.drag_axis & 2)
                it.y = fit(a_.drag_from_y_ + my, a_.drag_min_y, a_.drag_max_y);
            relayout(&it);
            request_layout();
            if (a_.on_target_moved)
                a_.on_target_moved(a_.target_moved_ctx);
        }
    }
    else if (a_.filtering_)
        return;

    const bool in = contains(p.pos);
    if (in != a_.inside_)
    {
        a_.inside_ = in;
        a_.set_contains_mouse(in, p.device);
    }

    if (a_.on_position_changed)
        a_.on_position_changed(a_.position_changed_ctx, a_.mouse_x() / c.scale, a_.mouse_y() / c.scale,
                               (int)a_.button_);
}

void MouseArea::Area::handle_hold(const Ctx& c, EventPoint& p)
{
    // Only with an onPressAndHold to say it to, as MouseArea starts its
    // hold timer only when pressAndHold is connected: with none, a long press
    // is still a click when it lets go.
    // ...or, with propagateComposedEvents, an area beneath that has one.
    if (p.id != a_.point_ || a_.held_ || a_.hold_told_ || a_.press_and_hold_interval <= 0.0f ||
        (!a_.on_press_and_hold && !a_.propagate_composed_events))
        return;
    // Not while it drags its target (`pressed && !dragged`).
    if (a_.drag_active_)
        return;
    if ((c.time - p.press_frame) * 1000.0 < (double)a_.press_and_hold_interval)
    {
        want_frame_at(p.press_frame + (double)a_.press_and_hold_interval / 1000.0);
        return;
    }
    if (!contains(p.pos))
        return;

    // A hold nobody kept is not one: the release still clicks (longPress
    // goes back to false when the event comes back unaccepted).
    a_.hold_told_ = true;
    a_.accepted   = a_.on_press_and_hold != nullptr;
    if (a_.on_press_and_hold)
        a_.on_press_and_hold(a_.press_and_hold_ctx, a_.mouse_x() / c.scale, a_.mouse_y() / c.scale, (int)a_.button_);
    a_.held_ = a_.accepted ||
               (a_.propagate_composed_events &&
                propagate(c, p, &MouseArea::on_press_and_hold, &MouseArea::press_and_hold_ctx));
    a_.accepted = true;
}

// Every other enabled area under
// the point that takes the button and has the handler hears it, top down,
// until one keeps it -- which it does unless its handler says
// `accepted = false`.
bool MouseArea::Area::propagate(const Ctx& c, const EventPoint& p, MouseFn MouseArea::*fn, void* MouseArea::*fn_ctx)
{
    Item* top = &a_;
    while (top->parent)
        top = top->parent;
    std::vector<PointerHandler*> hits;
    top->hit_at(c, p.pos, hits);
    const float s = c.scale > 0.0f ? c.scale : 1.0f;
    for (PointerHandler* h : hits)
    {
        // An area's handler and no other of its kind (PointerHandler::mouse_area):
        // a TextInput's press and a MultiPointTouchArea's are Kind::MouseArea
        // too, and with a text field under the point the cast below read the
        // field as a MouseArea -- its bytes for `acceptedButtons` and for a
        // handler to call (review 2026-11-14c).
        if (h == this || !h->mouse_area || !h->enabled)
            continue;
        MouseArea& m = static_cast<Area*>(h)->a_;
        if ((m.accepted_buttons & a_.button_) == 0 || !(m.*fn))
            continue;
        const Vec2 at = m.to_local(p.pos);
        m.accepted = true;
        (m.*fn)(m.*fn_ctx, (at.x - m.frame.x) / s, (at.y - m.frame.y) / s, (int)a_.button_);
        const bool kept = m.accepted;
        m.accepted = true;
        if (kept)
            return true;
    }
    return false;
}

void MouseArea::Area::handle_release(const Ctx& c, EventPoint& p)
{
    if (p.id != a_.point_)
        return;

    // A child's press watched to the end and never taken: nothing to say.
    if (a_.filtering_)
    {
        a_.filtering_   = false;
        a_.point_       = -1;
        a_.drag_active_ = false;
        return;
    }

    const bool    inside = contains(p.pos);
    const uint8_t button = a_.button_;
    {
        const Vec2 at = a_.to_local(p.pos);
        a_.mx_ = at.x;
        a_.my_ = at.y;
    }
    {
        const Vec2 v = local_velocity(a_, p);   // how it was moving as it left
        a_.vx_ = v.x;
        a_.vy_ = v.y;
    }
    a_.seen_  = true;
    a_.point_ = -1;

    // The order: onReleased
    // while drag.active still reads true, no click if it dragged the target, and
    // only then is the drag over (review 2026-11-02f: letting go of a dragged
    // card clicked it).
    const bool dragged = a_.drag_active_;
    // Where it is let go is where it is: a release can carry a place no move
    // said first (a finger's often does), and onReleased read containsMouse
    // from the last move -- a button let go back over itself said `canceled`
    // and then `clicked`.
    if (inside != a_.inside_)
    {
        a_.inside_ = inside;
        a_.set_contains_mouse(inside, p.device);
    }
    if (a_.on_released)
        a_.on_released(a_.released_ctx, a_.mouse_x() / c.scale, a_.mouse_y() / c.scale, (int)button);

    // A press that turned into a press-and-hold is not also a click.
    if (inside && !a_.held_ && !dragged)
    {
        const float dx    = p.pos.x - a_.last_click_x_;
        const float dy    = p.pos.y - a_.last_click_y_;
        const float slop  = drag_threshold(c) * 2.0f;
        // Two clicks of ONE button: a left click and a quick right click
        // were taken as a double one -- the right click's menu never came.
        const bool  again = button == a_.last_click_button_ && dx * dx + dy * dy <= slop * slop &&
                            (c.time - a_.last_click_) * 1000.0 <= (double)a_.double_click_interval;

        // The second click of a double says doubleClicked INSTEAD of clicked,
        // as MouseArea does with a doubleClicked handler connected
        // (a double click emits no second clicked); with none,
        // two quick clicks are two ordinary clicks.
        const bool doubled = again && a_.on_double_clicked;
        a_.accepted = true;
        if (doubled)
            a_.on_double_clicked(a_.double_clicked_ctx, a_.mouse_x() / c.scale, a_.mouse_y() / c.scale, (int)button);
        else if (a_.on_clicked)
            a_.on_clicked(a_.clicked_ctx, a_.mouse_x() / c.scale, a_.mouse_y() / c.scale, (int)button);

        // propagateComposedEvents: what this area did not keep -- it has no
        // handler for it, or its handler said `accepted = false` -- goes on
        // to the areas under the point (it was read by the compiler and then
        // never looked at: nothing beneath ever heard a click).
        if (a_.propagate_composed_events)
        {
            const bool kept = a_.accepted;
            a_.button_ = button;
            if (doubled)
            {
                if (!kept)
                    propagate(c, p, &MouseArea::on_double_clicked, &MouseArea::double_clicked_ctx);
            }
            else
            {
                if (again)
                    propagate(c, p, &MouseArea::on_double_clicked, &MouseArea::double_clicked_ctx);
                if (!a_.on_clicked || !kept)
                    propagate(c, p, &MouseArea::on_clicked, &MouseArea::clicked_ctx);
            }
        }
        a_.accepted = true;

        // A double click is two clicks, not three: the second one starts over.
        a_.last_click_   = again ? -1.0e9 : c.time;
        a_.last_click_x_ = p.pos.x;
        a_.last_click_y_ = p.pos.y;
        a_.last_click_button_ = button;
    }

    a_.held_        = false;
    a_.hold_told_   = false;
    a_.drag_active_ = false;

    // A finger that lifts is nowhere: only a mouse or a stylus stays over the
    // area, and only when the area follows hovering.
    if (!a_.hover_enabled || p.device == PointerDevice::Touch)
        a_.set_contains_mouse(false);
}

void MouseArea::Area::handle_cancel(const Ctx&, EventPoint& p)
{
    if (p.id != a_.point_)
        return;
    a_.point_       = -1;
    a_.held_        = false;
    a_.drag_active_ = false;
    if (a_.filtering_)
    {
        a_.filtering_ = false;   // only watching: nothing of ours to cancel
        return;
    }
    if (a_.on_canceled)
        a_.on_canceled(a_.canceled_ctx);
    if (!a_.hover_enabled || p.device == PointerDevice::Touch)
        a_.set_contains_mouse(false);
}

void MouseArea::Area::handle_hover(const Ctx&, Vec2 p, bool inside)
{
    // While it holds a press, the press says whether the pointer is inside
    // (handle_move, handle_release). A mouse's own press gets no hover pass
    // at all (mouse_taken), but a finger's does when a mouse rests somewhere
    // in the window: that pass told the area the MOUSE was not over it, so
    // containsMouse went false a frame into the finger's press -- a Button
    // lost `pressed`, a DelayButton never filled, autoRepeat never ran, and
    // the release said canceled and then clicked (review 2026-11-15).
    if (a_.point_ >= 0 && !a_.filtering_)
        return;

    if (!a_.hover_enabled)
    {
        if (a_.point_ < 0)
            a_.set_contains_mouse(false);
        return;
    }

    // Where it is, only while it is over the area: mouseX stays where the
    // pointer last was inside rather than following it out of the item.
    if (inside)
    {
        a_.mx_   = p.x;
        a_.my_   = p.y;
        a_.seen_ = true;
    }
    a_.set_contains_mouse(inside, PointerDevice::Mouse);   // only a mouse or a stylus hovers
}

bool MouseArea::Area::handle_wheel(const Ctx& c, const InputEvent& e)
{
    if (!a_.scroll_gesture_enabled || !a_.on_wheel)
        return false;
    // In dp from the area's corner, as onPressed and the rest say where: it
    // was screen pixels less the corner, twice as far on a 2x screen.
    const Vec2  p = a_.to_local(Vec2(e.x, e.y));
    const float s = c.scale > 0.0f ? c.scale : 1.0f;
    a_.on_wheel(a_.wheel_ctx, e.wheel_x, e.wheel_y, (p.x - a_.frame.x) / s, (p.y - a_.frame.y) / s);
    return true;
}

// `preventStealing`: nothing -- a ScrollView, a Flickable -- may take the
// gesture away while this area holds it.
bool MouseArea::Area::approves_takeover(const PointerHandler&) const
{
    return !a_.prevent_stealing;
}

// An area dragging its `drag.target` keeps the point, as MouseArea keeps
// the mouse from the move its drag starts on (setKeepMouseGrab): a Flickable
// around it does not take the gesture over. That includes the very move that
// takes the point past the threshold along the drag's axis -- the list around
// it hears each move first, and with one threshold for both it took every
// drag that also went along its own axis, so a thing dragged freely on a
// scrolling page never moved at all (review 2026-11-11g).
// A move across the drag's axis is still the list's.
bool MouseArea::Area::yields_point(const PointerHandler& by, const Ctx& c, const EventPoint& p) const
{
    if (!approves_takeover(by))
        return false;
    if (p.id != a_.point_)
        return true;
    // keepAxis: a press gone past the threshold the Flickable uses, along
    // that axis, in the area's own coordinates (as the control's
    // onPositionChanged measures it). With one axis, only while the press has
    // gone further along it than across: what went mostly across is a
    // scroll, which a Switch or a SwipeDelegate leaves alone too -- kept
    // from both, it would move nothing at all.
    if (a_.keep_axis && !a_.filtering_)
    {
        const Vec2  at = a_.to_local(p.pos), down = a_.to_local(p.press_pos);
        const float t  = drag_threshold(c);
        const float ax = fabsf(at.x - down.x), ay = fabsf(at.y - down.y);
        const bool  keep = a_.keep_axis == 1 ? ax > t && ax > ay
                         : a_.keep_axis == 2 ? ay > t && ay > ax
                                             : ax > t || ay > t;
        if (keep)
            return false;
    }
    if (!a_.drag_target || a_.filtering_)
        return true;
    if (a_.drag_active_)
        return false;
    const float dx = p.pos.x - a_.drag_press_x_;
    const float dy = p.pos.y - a_.drag_press_y_;
    const float t  = a_.drag_threshold_px >= 0.0f ? a_.drag_threshold_px : drag_threshold(c);
    return !(((a_.drag_axis & 1) && fabsf(dx) > t) || ((a_.drag_axis & 2) && fabsf(dy) > t));
}

// An area that follows hovering keeps it from what it covers
// (it accepts the hover event): only it and what holds it are hovered.
bool MouseArea::Area::blocks_hover() const
{
    return a_.hover_enabled;
}

} // namespace dil
