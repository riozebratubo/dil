// DIL device runtime: WheelHandler and HoverHandler, the two a touch screen
// never produces. One translation unit for both, because a screen that wants
// one usually wants the other: they are what a desktop or a phone with a mouse
// attached adds, and a phone without one links neither.

#include "dil/runtime/dil.h"

namespace dil {

//-----------------------------------------------------------------------------
// WheelHandler
//-----------------------------------------------------------------------------

bool WheelHandler::handle_wheel(const Ctx& c, const InputEvent& e)
{
    const float n = vertical ? e.wheel_y : e.wheel_x;
    if (n == 0.0f)
        return false;
    // Ctrl+wheel to zoom, the plain wheel to scroll: as a pointer handler's
    // wantsPointerEvent, the held keys must be exactly the accepted ones.
    if (accepted_modifiers != (int)0xfe000000 &&
        (e.modifiers & ~(int)0x20000000) != accepted_modifiers)   // keypad bit aside
        return false;

    // A notch counts as fifteen degrees of a wheel, and so does this.
    // `invertible: false` turns back only a wheel the system inverted
    // (natural scrolling, an inverted event). DIL's wheel events carry
    // no such flag, so every wheel counts as one that was not inverted. It
    // used to negate every wheel, the wrong way.
    (void)invertible;
    rotation_ += n * 15.0f;

    // Where the pointer is, in dp from the corner of the item the handler is
    // on, as WheelEvent and every other handler report say. It was the
    // screen pixel: neither the item's nor in dp.
    if (on_wheel)
    {
        Vec2 p(e.x, e.y);
        if (parent)
        {
            p = parent->to_local(p);
            p = Vec2(p.x - parent->frame.x, p.y - parent->frame.y);
        }
        const float s = c.scale > 0.0f ? c.scale : 1.0f;
        on_wheel(wheel_ctx, e.wheel_x, e.wheel_y, p.x / s, p.y / s);
    }

    return accepts;
}

//-----------------------------------------------------------------------------
// HoverHandler
//-----------------------------------------------------------------------------

HoverHandler::HoverHandler() : PointerHandler(Kind::Hover)
{
    wants_hover = true;
    devices     = (uint8_t)PointerDevice::Mouse | (uint8_t)PointerDevice::Stylus;
}

void HoverHandler::handle_hover(const Ctx&, Vec2 p, bool inside)
{
    // From the corner of the item the handler is on, as the controls that read
    // `point` take it: a popup's window keeps room for its shadow round the
    // card, and a ComboBox's list lit the row after the one under the pointer.
    // Worked out when the pointer moves, not at every pass: an item that moves
    // under a resting pointer is not the pointer moving, and must not take the
    // highlight from the keys.
    if (p.x != raw_x_ || p.y != raw_y_)
    {
        raw_x_ = p.x;
        raw_y_ = p.y;
        px_    = parent ? p.x - parent->frame.x : p.x;
        py_    = parent ? p.y - parent->frame.y : p.y;
    }

    if (inside == hovered_)
        return;
    hovered_ = inside;
    if (on_hovered_changed)
        on_hovered_changed(hovered_changed_ctx);
}

} // namespace dil
