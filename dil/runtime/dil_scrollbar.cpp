// DIL device runtime: ScrollBar and ScrollIndicator.
//
// Its own translation unit, so a Flickable that carries no bar links none of it:
// the Flickable reaches its bars only through Item's own virtual functions.

#include "dil/runtime/dil.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace dil {
namespace {

Color faded(Color col, float alpha)
{
    const uint32_t a = (uint32_t)((float)((col.v >> 24) & 0xFFu) * alpha + 0.5f);
    return Color((col.v & 0x00FFFFFFu) | (a << 24));
}

} // namespace

ScrollBar::ScrollBar()
{
    w_mode = SizeMode::Content;
    h_mode = SizeMode::Content;
    grab_.wants_hover = true;   // hovered, when hoverEnabled
    grab_.attach(*this);
    // Its fade runs on the clock, with nothing written: watched (P1), by
    // what it draws from (paint_sig()).
    watch_paint();
}

// What it draws from -- its fade, where it and its handle are, held or
// hovered, its colours and its parts' own stamps -- so a recording holding a
// bar at rest is kept. It answered "changed" every frame before, which threw
// away every recording above every list with a bar, each frame anything
// animated (an app's logs list under a ripple, 2026-10-20).
uint64_t ScrollBar::paint_sig() const
{
    auto bits = [](float f) {
        uint32_t u;
        memcpy(&u, &f, sizeof u);
        return (uint64_t)u;
    };
    uint64_t h = paint_mix(0, bits(alpha_));
    if (!flick_ || alpha_ <= 0.0f)
        return h;   // nothing drawn
    const Rect hr = handle_rect();
    for (const float f : { frame.x, frame.y, frame.w, frame.h, hr.x, hr.y, hr.w, hr.h })
        h = paint_mix(h, bits(f));
    h = paint_mix(h, (uint64_t)pressed() | ((uint64_t)hovered_ << 1));
    h = paint_mix(h, ((uint64_t)color.v << 32) | pressed_color.v);
    h = paint_mix(h, track_color.v);
    if (background_item)
        h = paint_mix(h, background_item->paint_stamp_);
    if (content_item)
        h = paint_mix(h, content_item->paint_stamp_);
    return h;
}

ScrollBar::~ScrollBar()
{
    if (!flick_)
        return;
    if (flick_->bar_v_ == this)
        flick_->bar_v_ = nullptr;
    if (flick_->bar_h_ == this)
        flick_->bar_h_ = nullptr;
}

void ScrollBar::attach_to(Flickable& f, bool vertical)
{
    flick_    = &f;
    vertical_ = vertical;
    (vertical ? f.bar_v_ : f.bar_h_) = this;

    // Not a child, but inside it: a disabled Flickable disables its bars.
    parent = &f;
}

void ScrollBar::move_to(Flickable& f)
{
    if (flick_ == &f)
        return;
    if (flick_)
        (vertical_ ? flick_->bar_v_ : flick_->bar_h_) = nullptr;
    standalone_ = false;
    attach_to(f, vertical_);
}

void ScrollBar::attach_standalone(Flickable& f, bool vertical)
{
    flick_      = &f;
    vertical_   = vertical;
    standalone_ = true;
    (vertical ? f.bar_v_ : f.bar_h_) = this;
    // Its parent is whatever holds it; the Flickable only drives it.
}

// Standalone, as thick as its background asks (implicitWidth: 10), or
// as it is given, else its default; along the axis, nothing of its own.
Size ScrollBar::measure_content(const Ctx& c, Constraints con)
{
    if (!standalone_)
        return { 0.0f, 0.0f };
    const float dp    = c.scale > 0.0f ? c.scale : 1.0f;
    float       thick = default_thickness * dp;
    if (background_item)
    {
        const Size s = background_item->implicit_size(c);
        const float t = vertical_ ? s.w : s.h;
        if (t > 0.0f)
            thick = t;
    }
    (void)con;
    return vertical_ ? Size{ thick, 0.0f } : Size{ 0.0f, thick };
}

bool ScrollBar::active() const
{
    if (pressed() || active_override)
        return true;
    return flick_ && (vertical_ ? flick_->moving_v() : flick_->moving_h());
}

float ScrollBar::size() const
{
    if (!flick_)
        return 1.0f;
    return vertical_ ? flick_->visible_height_ratio() : flick_->visible_width_ratio();
}

float ScrollBar::position() const
{
    if (!flick_)
        return 0.0f;
    return vertical_ ? flick_->visible_y_position() : flick_->visible_x_position();
}

// Along the viewport's right edge, or its bottom one, inside its padding. As
// thick as the bar's `width` (or `height`) says, else its default.
void ScrollBar::arrange(const Ctx& c, Rect placed)
{
    if (!flick_)
    {
        frame = Rect{};
        return;
    }
    // Standalone: where its container put it, anchors and all.
    if (standalone_)
    {
        const float dp = c.scale > 0.0f ? c.scale : 1.0f;
        frame        = placed;
        pad_         = padding >= 0.0f ? padding : 0.0f;
        grab_.margin = 8.0f * dp;
        arrange_parts(c);
        return;
    }

    if (!flick_)
        return;   // its Flickable went (~Flickable): nothing to ride on
    const float dp = c.scale > 0.0f ? c.scale : 1.0f;
    pad_ = padding >= 0.0f ? padding : 2.0f * dp;

    // As thick as written, else as its parts ask (implicitWidth, from
    // the background's or the handle's), else its default.
    const bool given = vertical_ ? (w_mode == SizeMode::Affine && w_off > 0.0f)
                                 : (h_mode == SizeMode::Affine && h_off > 0.0f);
    float thick = given ? (vertical_ ? w_off : h_off) : default_thickness * dp;
    if (!given && (background_item || content_item))
    {
        float asked = 0.0f;
        if (background_item)
        {
            const Size s = background_item->implicit_size(c);
            asked = vertical_ ? s.w : s.h;
        }
        if (content_item)
        {
            const Size s = content_item->implicit_size(c);
            asked = fmaxf(asked, (vertical_ ? s.w : s.h) + 2.0f * part_padding);
        }
        if (asked > 0.0f)
            thick = asked;
    }
    Rect vp = flick_->viewport_;

    // A view filled by a control whose scrolling part clips short of the
    // view (a TextArea's text stops inside its pinned box: view_clip) keeps
    // the bar it was lent within that same span, not along the whole view.
    if (flick_->children.size() == 1 && flick_->children[0]->fills_view)
        if (const std::vector<Item*>* kids = flick_->children[0]->child_list())
            for (const Item* k : *kids)
                if (k->view_clip && k->has_view_clip_rect)
                {
                    const Rect& r  = k->view_clip_rect;
                    const float y0 = fmaxf(vp.y, r.y), y1 = fminf(vp.y + vp.h, r.y + r.h);
                    const float x0 = fmaxf(vp.x, r.x), x1 = fminf(vp.x + vp.w, r.x + r.w);
                    if (y1 > y0 && x1 > x0)
                        vp = Rect{ x0, y0, x1 - x0, y1 - y0 };
                    break;
                }

    // Right to left, a vertical bar runs down the left edge
    // (x 0 when mirrored).
    if (vertical_)
        frame = Rect{ mirrored() ? vp.x + pad_ : vp.x + vp.w - thick - pad_, vp.y + pad_, thick,
                      fmaxf(0.0f, vp.h - 2.0f * pad_) };
    else
        frame = Rect{ vp.x + pad_, vp.y + vp.h - thick - pad_,
                      fmaxf(0.0f, vp.w - 2.0f * pad_), thick };

    // A bar is thin and a finger is not.
    grab_.margin = 8.0f * dp;
    arrange_parts(c);
}

// The background over the track, and its contentItem over the handle.
void ScrollBar::arrange_parts(const Ctx& c)
{
    if (background_item)
        background_item->arrange(c, frame);
    if (content_item)
        content_item->arrange(c, handle_rect());
}

// Where the handle runs: the whole bar, or inside its padding when a
// contentItem is drawn as the handle.
Rect ScrollBar::track() const
{
    return content_item && part_padding > 0.0f ? frame.deflate(part_padding) : frame;
}

// As long as the share of the content that shows, never under minimum_size, and
// at the far end of the track when the view is at the far end of its range.
Rect ScrollBar::handle_rect() const
{
    Rect r = track();
    if (!flick_)
        return r;

    // In shares of the content; position() counts from the left as drawn, and
    // leaves 0..range while the view is dragged past an end.
    const float shows = clampf(size(), 0.0f, 1.0f);
    const float at    = position();
    const float range = 1.0f - shows;
    const float least = clampf(minimum_size, 0.0f, 1.0f);
    const float full  = std::max(shows, least);
    const float past  = at < 0.0f ? -at : std::max(at - range, 0.0f);
    const float long_ = std::max(full - past, least);

    float from = 0.0f;   // share of the track
    if (at > range)
        from = 1.0f - long_;
    else if (at > 0.0f && range > 0.0f)
        from = at / range * (1.0f - long_);

    if (vertical_)
    {
        r.y += from * r.h;
        r.h *= long_;
    }
    else
    {
        r.x += from * r.w;
        r.w *= long_;
    }
    return r;
}

void ScrollBar::scroll_to_handle(float start)
{
    if (!flick_)
        return;

    const Rect  tr   = track();
    const Rect  hr   = handle_rect();
    const float len  = vertical_ ? tr.h : tr.w;
    const float hl   = vertical_ ? hr.h : hr.w;
    const float room = len - hl;
    const float from = vertical_ ? tr.y : tr.x;
    const float u    = room > 0.0f ? clampf((start - from) / room, 0.0f, 1.0f) : 0.0f;

    if (vertical_)
        flick_->set_content_y(u * flick_->max_y());
    else
        // Measured from the left, as the bar is drawn; right to left the
        // content's start is at the right.
        flick_->set_scroll_x(flick_->flip_x ? (1.0f - u) * flick_->max_x() : u * flick_->max_x());
}

void ScrollBar::tick(const Ctx& c)
{
    if (!flick_)
        return;

    const float linger = linger_ms * 0.001f;
    const float fade   = fade_ms * 0.001f;

    float target = 0.0f;
    switch (policy)
    {
    case Policy::AlwaysOff:
        target = 0.0f;
        break;
    case Policy::AlwaysOn:
        target = 1.0f;
        break;
    default:
    {
        // A wheel notch is movement too, for the moment it takes.
        const bool wheeled = flick_->wheel_serial_ != wheel_seen_;
        wheel_seen_        = flick_->wheel_serial_;
        const bool act     = active() || wheeled;

        // Only when there is something to scroll, while it moves or is held,
        // and a moment after -- and a moment after it first shows, so a list
        // that opens with more than fits says so, then lets go. One with a
        // background or contentItem too: such a part keeps its
        // own opacity of 1 until the bar is first active, and stays drawn
        // until then, which an app's lists did not want (2026-10-24).
        //
        // From the frame clock, not by adding up dt: while fast frames
        // turn a spinner nothing here is ticked, and the full frame after
        // them has a dt of one frame, not of all they took. Summed, the bar
        // stayed for as long as an app's Bluetooth scan spun (2026-10-24).
        // Nothing to scroll yet (a list whose rows are still coming) is not
        // the moment after it first shows: that starts when there is.
        if (act || active_at_ < 0.0 || size() >= 0.999f)
            active_at_ = c.time;
        idle_ = (float)(c.time - active_at_);
        target = (size() < 0.999f && idle_ < linger) ? 1.0f : 0.0f;
        break;
    }
    }

    // In at once; out over `fade`.
    alpha_ = target >= alpha_ ? target
           : fmaxf(target, fade > 0.0f ? alpha_ - c.dt / fade : 0.0f);

    // Fading, or showing for a moment after the content stopped.
    if (alpha_ != target)
        want_next_frame();
    else if (policy != Policy::AlwaysOn && alpha_ > 0.0f && !active() && idle_ < linger)
        want_frame_in((double)(linger - idle_));
}

void ScrollBar::paint(const Ctx& c)
{
    if (!flick_ || alpha_ <= 0.0f || frame.w <= 0.0f || frame.h <= 0.0f)
        return;

    // Its own parts, at its fade: the handle moves with the content, so it
    // is placed again for each frame drawn.
    if (background_item || content_item)
    {
        if (content_item)
            content_item->arrange(c, handle_rect());
        const bool fade = alpha_ < 1.0f;
        if (fade)
            c.dl->push_opacity(alpha_);
        if (background_item && background_item->visible)
            background_item->render(c);
        if (content_item && content_item->visible)
            content_item->render(c);
        if (fade)
            c.dl->pop_opacity();
        return;
    }

    const float round = (vertical_ ? frame.w : frame.h) * 0.5f;

    const Color track = faded(track_color, alpha_);
    if (track.opaque())
        c.dl->add_rect_filled(frame.tl(), frame.br(), track.u32(), round);

    const Rect  hr     = handle_rect();
    const Color handle = faded(pressed() ? pressed_color : color, alpha_);
    if (handle.opaque())
        c.dl->add_rect_filled(hr.tl(), hr.br(), handle.u32(), round);
}

void ScrollBar::hit(const Ctx&, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (!interactive || !visible || !enabled || policy == Policy::AlwaysOff)
        return;
    // Only what shows can be taken hold of (Grab::handle_press). A mouse over
    // a bar that asked for hovering reaches it faded too: `active: hovered ||
    // pressed` is what shows such a bar, and unseen it was never hovered, so
    // once it had faded nothing but scrolling brought it back. It is clear,
    // not gone, and is hovered all the same (review 2026-11-14c).
    if (alpha_ <= 0.01f && !hover_enabled)
        return;
    hit_self(p, out);
}

//-----------------------------------------------------------------------------
// Taking hold of it
//-----------------------------------------------------------------------------

ScrollBar::Grab::Grab(ScrollBar& b) : PointerHandler(Kind::Drag), b_(b)
{
    item_like = true;
}

void ScrollBar::Grab::handle_hover(const Ctx&, Vec2, bool inside)
{
    const bool h = b_.hover_enabled && inside;
    if (h != b_.hovered_)
    {
        b_.hovered_ = h;
        want_next_frame();
    }
}

void ScrollBar::Grab::handle_press(const Ctx& c, EventPoint& p)
{
    // Not one that does not show (hit() lets a hovering mouse through to it).
    if (point_ >= 0 || !b_.flick_ || b_.alpha_ <= 0.01f)
        return;
    // Held first: a press on the track that something else keeps moved the
    // content under it and held nothing (the jump came before the asking).
    if (!grab_exclusive(c, p))
        return;
    point_     = p.id;
    p.accepted = true;

    const Rect  hr = b_.handle_rect();
    // In the bar's own coordinates (to_local()): inside something scaled or
    // turned the screen's put the handle somewhere else along the track.
    const float at = b_.along(b_.to_local(p.pos));
    const float hs = b_.vertical_ ? hr.y : hr.x;
    const float hl = b_.vertical_ ? hr.h : hr.w;

    // On the handle, it is held where it was taken. On the track, the handle
    // jumps under the finger first.
    if (at >= hs && at <= hs + hl)
    {
        grip_ = at - hs;
    }
    else
    {
        grip_ = hl * 0.5f;
        b_.scroll_to_handle(at - grip_);
    }
}

void ScrollBar::Grab::handle_move(const Ctx&, EventPoint& p)
{
    if (p.id == point_)
        b_.scroll_to_handle(b_.along(b_.to_local(p.pos)) - grip_);
}

void ScrollBar::Grab::handle_release(const Ctx&, EventPoint& p)
{
    if (p.id == point_)
        point_ = -1;
}

void ScrollBar::Grab::handle_cancel(const Ctx&, EventPoint& p)
{
    if (p.id == point_)
        point_ = -1;
}

bool ScrollBar::Grab::approves_takeover(const PointerHandler&) const
{
    return point_ < 0;
}

} // namespace dil
