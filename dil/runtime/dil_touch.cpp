// DIL device runtime: MultiPointTouchArea.
//
// Its own translation unit, so a screen without one links none of it.

#include "dil/runtime/dil.h"

namespace dil {

MultiPointTouchArea::MultiPointTouchArea()
{
    area_.item_like = true;
    // Only a left press counts as a touch surrogate: the app's own
    // right-click-to-pick MouseArea sits above this one (higher z) and takes
    // the right button first, so a plain `buttons = 0xFF` here would still
    // never see one -- but leaving it explicit says why, rather than relying
    // on z-order alone.
    area_.buttons = kLeftButton;
    area_.attach(*this);
}

MultiPointTouchArea::Area::Area(MultiPointTouchArea& a) : PointerHandler(Kind::MouseArea), a_(a) {}

TouchPoint MultiPointTouchArea::Area::from(const Ctx& c, const EventPoint& p, bool pressed_now) const
{
    TouchPoint t;
    t.pointId = p.id;
    t.pressed = pressed_now;
    // In the area's own coordinates (to_local()), as a MouseArea's are:
    // inside something scaled or turned these were the screen's.
    const Vec2 now = a_.to_local(p.pos), down = a_.to_local(p.press_pos), was = a_.to_local(p.last_pos);
    t.x         = (now.x - a_.frame.x) / c.scale;
    t.y         = (now.y - a_.frame.y) / c.scale;
    t.startX    = (down.x - a_.frame.x) / c.scale;
    t.startY    = (down.y - a_.frame.y) / c.scale;
    t.previousX = (was.x - a_.frame.x) / c.scale;
    t.previousY = (was.y - a_.frame.y) / c.scale;
    return t;
}

std::vector<TouchPoint> MultiPointTouchArea::Area::snapshot(const Ctx& c) const
{
    std::vector<TouchPoint> pts;
    pts.reserve((size_t)a_.count_);
    for (int i = 0; i < a_.count_; ++i)
        if (EventPoint* p = point_by_id(a_.ids_[i]))
            pts.push_back(from(c, *p, true));
    return pts;
}

void MultiPointTouchArea::Area::fire(TouchFn fn, void* ctx, std::vector<TouchPoint> pts) const
{
    if (fn)
        fn(ctx, pts);
}

void MultiPointTouchArea::Area::handle_press(const Ctx& c, EventPoint& p)
{
    if (a_.count_ >= a_.maximum_touch_points || a_.count_ >= kMaxPoints)
        return;
    if (p.device != PointerDevice::Touch && !(a_.mouse_enabled && p.device == PointerDevice::Mouse))
        return;

    // Refused (another handler holds the point and keeps it), the point is not
    // this area's: kept in ids_ regardless, its release and cancel went to the
    // holder, so its slot stayed taken -- touchPoints said a finger was down
    // that had long gone, and enough of them used up maximumTouchPoints.
    if (!grab_exclusive(c, p))
        return;
    a_.ids_[a_.count_++] = p.id;
    p.accepted = true;

    fire(a_.on_pressed, a_.pressed_ctx, { from(c, p, true) });
    fire(a_.on_touch_updated, a_.touch_updated_ctx, snapshot(c));
}

void MultiPointTouchArea::Area::handle_move(const Ctx& c, EventPoint& p)
{
    for (int i = 0; i < a_.count_; ++i)
        if (a_.ids_[i] == p.id)
        {
            fire(a_.on_touch_updated, a_.touch_updated_ctx, snapshot(c));
            return;
        }
}

void MultiPointTouchArea::Area::handle_release(const Ctx& c, EventPoint& p)
{
    for (int i = 0; i < a_.count_; ++i)
        if (a_.ids_[i] == p.id)
        {
            const TouchPoint released = from(c, p, false);
            a_.ids_[i] = a_.ids_[--a_.count_];
            fire(a_.on_released, a_.released_ctx, { released });
            // The shape: touchUpdated follows a release too, with the
            // now-smaller set -- Keyboard.dil relies on this to end a note
            // with no onReleased handler of its own (see dil_touch.h).
            fire(a_.on_touch_updated, a_.touch_updated_ctx, snapshot(c));
            return;
        }
}

void MultiPointTouchArea::Area::handle_cancel(const Ctx& c, EventPoint& p)
{
    for (int i = 0; i < a_.count_; ++i)
        if (a_.ids_[i] == p.id)
        {
            const TouchPoint canceled = from(c, p, false);
            a_.ids_[i] = a_.ids_[--a_.count_];
            fire(a_.on_canceled, a_.canceled_ctx, { canceled });
            return;
        }
}

} // namespace dil
