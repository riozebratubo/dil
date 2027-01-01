// DIL device runtime: Flickable, and the ScrollView built on it.
//
// Its own translation unit, so a screen with nothing to scroll links none of it.

#include "dil/runtime/dil.h"
#include "dil/render/dil_font.h"   // frame_scale()
#include "dil/runtime/dil_fling.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>

#ifdef DIL_PREVIEW
#include "dil/runtime/dil_reflect.h"
#define DIL_COUNT_ARRANGE() (++counters().arranges)
#else
#define DIL_COUNT_ARRANGE() ((void)0)
#endif

namespace dil {
namespace {

// How far past its bounds content can be pulled or thrown, in dp.
constexpr float kOvershootLimit = 150.0f;

// A drag further past the bounds moves the content this share of the finger's
// distance, so pulling it out feels like stretching something.
constexpr float kDragOverResistance = 0.5f;

// Per second: how hard a flick carried past the bounds is braked, as a share of
// its speed, and how fast the content springs back, as a share of the way left.
// These were per-frame Euler steps (v -= v * 18 * dt; pos += way * 10 * dt),
// which depend on the frame rate: at 120 Hz a bounce went further out and came
// back slower than at 60, at a 30 Hz stall shorter and faster. They are exact
// exponentials now, with the rates that give, frame for frame, what the steps
// gave at 60 Hz -- k = 60 ln(1 / (1 - r / 60)) -- so a 60 Hz bounce is the one
// it always was, and every other rate draws the same curve.
constexpr float kOvershootBrake     = 18.0f;    // the distance braked to: v0 / 18, as before
constexpr float kOvershootBrakeRate = 21.4008f;  // 60 ln(1 / 0.7)
constexpr float kReboundRate        = 10.9393f;  // 60 ln(1 / (1 - 10 / 60))

// The longest step the content's motion takes in one frame, in seconds.
constexpr float kMaxStep = 1.0f / 30.0f;

float inside(float pos, float max)
{
    return pos < 0.0f ? 0.0f : (pos > max ? max : pos);
}

// How far into a timed motion -- a glide, a fling -- this frame is, in seconds.
// The first step after it starts takes the frame's dt, held to kMaxStep (a
// finger held still asks for no frames, so that dt can be the whole hold).
// Every step after that reads the frame clock: summed dt is what the clock
// says only while every frame is a full one at its own dt, and a frame that
// came late -- a stall while rows load, the full frame after fast frames,
// which has only one frame's dt ("Fast frames" in dil.h) -- left the
// motion behind, a coast that took longer than its curve. OverScroller reads
// the wall clock the same way. A clock that does not move (a host that keeps
// no time) still steps by dt.
float motion_time(const Ctx& c, double& clock, bool& clocked, float t, float dt)
{
    if (!clocked)
    {
        clocked = true;
        clock   = c.time - (double)(t + dt);
        return t + dt;
    }
    const float by_clock = (float)(c.time - clock);
    return by_clock > t ? by_clock : t + dt;
}

// The distance a stretch past a bound takes up: a finger pulling the content
// past an end moves it kDragOverResistance as far, and so does one pushing it
// back, so the content is back at the bound exactly when the finger is back
// where it crossed. Only the pull out was resisted before: pulled 100 px out
// (50 shown) and pushed back, the content was in at the bound halfway back and
// went on to scroll 50 px further than the finger had moved overall. A move
// that crosses a bound is split at it. `lo`..`hi` are the bounds.
float stretched(float pos, float d, float lo, float hi, float k)
{
    if (pos < lo)
    {
        const float back = (lo - pos) / k;   // finger distance back to the bound
        if (d <= back)
            return pos + d * k;
        pos = lo;
        d -= back;
    }
    else if (pos > hi)
    {
        const float back = (pos - hi) / k;
        if (-d <= back)
            return pos + d * k;
        pos = hi;
        d += back;
    }
    const float to = pos + d;
    if (to < lo)
        return lo + (to - lo) * k;
    if (to > hi)
        return hi + (to - hi) * k;
    return to;
}

float next_serial(float s)
{
    return s >= 16777215.0f ? 0.0f : s + 1.0f;
}

void (*g_flick_trace)(const char*) = nullptr;

void trace(const char* fmt, ...)
{
    if (!g_flick_trace)
        return;
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    g_flick_trace(line);
}

} // namespace

void set_flick_trace(void (*sink)(const char* line))
{
    g_flick_trace = sink;
}

//-----------------------------------------------------------------------------
// Flickable
//-----------------------------------------------------------------------------

namespace {
struct Born
{
    Flickable::GoneFn fn;
    void*             ctx;
};
std::vector<Born>& born_listeners()
{
    static std::vector<Born> v;
    return v;
}
} // namespace

Flickable* Flickable::first_list_in(Item& box)
{
    if (const std::vector<Item*>* kids = box.child_list())
        for (Item* ch : *kids)
        {
            if (!ch || !ch->visible || ch->no_layout)
                continue;
            if (Flickable* f = ch->as_flickable())
            {
                if (f->flickable_direction != Direction::Horizontal && !f->nested_hand_off)
                    return f;
                continue;   // not what scrolls here, and nothing inside it is
            }
            if (Flickable* f = first_list_in(*ch))
                return f;
        }
    return nullptr;
}

void Flickable::on_born(GoneFn fn, void* ctx)
{
    for (const Born& b : born_listeners())
        if (b.fn == fn && b.ctx == ctx)
            return;
    born_listeners().push_back({ fn, ctx });
}

void Flickable::forget_born(void* ctx)
{
    std::vector<Born>& v = born_listeners();
    for (size_t i = v.size(); i-- > 0;)
        if (v[i].ctx == ctx)
            v.erase(v.begin() + (ptrdiff_t)i);
}

Flickable::Flickable()
{
    h_mode = SizeMode::Fill;
    flick_.attach(*this);
    watch_placement(this);   // a finger moves the content between layouts
    // A copy: a listener may forget itself.
    if (!born_listeners().empty())
    {
        const std::vector<Born> born = born_listeners();
        for (const Born& b : born)
            b.fn(b.ctx);
    }
}

Flickable::~Flickable()
{
    // The controls holding it let go first (a copy: one may forget itself).
    const std::vector<Gone> gone = gone_;
    gone_.clear();
    for (const Gone& g : gone)
        g.fn(g.ctx);
    unwatch_placement(this);
    // Its bars let go of it (see ~ScrollBar): one written inside it called it
    // its parent, a standalone one only drove from it.
    for (Item* b : { bar_v_, bar_h_ })
        if (ScrollBar* const bar = static_cast<ScrollBar*>(b))
        {
            if (bar->flick_ == this)
                bar->flick_ = nullptr;
            if (bar->parent == this)
                bar->parent = nullptr;
        }
}

void Flickable::on_gone(GoneFn fn, void* ctx)
{
    for (const Gone& g : gone_)
        if (g.fn == fn && g.ctx == ctx)
            return;
    gone_.push_back({ fn, ctx });
}

void Flickable::forget_gone(void* ctx)
{
    for (size_t i = gone_.size(); i-- > 0;)
        if (gone_[i].ctx == ctx)
            gone_.erase(gone_.begin() + (ptrdiff_t)i);
}

// A position moved since the content was placed -- a finger, a handler -- and
// a content size written since: no binding's geometry either (a
// SwipeView's `contentHeight: control.height`), so nothing marks the view for
// it. tick() places the content again for one, later in the frame; a layout
// pass that runs before that does it here, as laying out the whole tree
// would -- which is what -layout-check compared it with, and reported each
// time such a view changed size (review 2026-11-14d).
bool Flickable::placement_stale() const
{
    return h_.pos != h_.placed || v_.pos != v_.placed || content_width != placed_cw_ ||
           content_height != placed_ch_;
}

// A position written from a handler moves the serial at once: what reads
// contentX (a painted graph's viewport, bound to it) is polled on the serial,
// and one moved only by the next tick was read a frame late -- or never, when
// nothing asked for another frame: a zoom button left the graph drawn where
// the content had been while the items in the content moved (the phone draws
// only when asked; the preview draws all the time, which hid it).
void Flickable::set_content_x(float px)
{
    set_scroll_x(flip_x ? -px - viewport_.w : px);
}

void Flickable::set_scroll_x(float px)
{
    before_write();
    content_written_ = true;
    h_.pos = px;
    h_.halt();
    serial_ = next_serial(serial_);
    want_next_frame();
}

void Flickable::set_content_y(float px)
{
    before_write();
    content_written_ = true;
    v_.pos = px;
    v_.halt();
    serial_ = next_serial(serial_);
    want_next_frame();
}

void Flickable::shift_y(float px)
{
    if (px == 0.0f)
        return;
    before_write();
    v_.pos += px;
    if (v_.flinging)
        v_.f_from += px;
    if (v_.gliding)
    {
        v_.from += px;
        v_.to   += px;
    }
    serial_ = next_serial(serial_);
    want_next_frame();
}

// Moves the content, if it can move that way, so `r` is inside the viewport
// with `margin` to spare; where it cannot all fit, its top is what shows.
bool Flickable::reveal(Rect r, float margin)
{
    if (viewport_.w <= 0.0f || viewport_.h <= 0.0f)
        return false;
    const Rect vp    = viewport_;
    bool       moved = false;

    // Sideways, where the view says so (reveal_h): a caret on a line that
    // does not wrap. The left edge wins when the two cannot both show.
    if (reveal_h && can_flick_h() && !h_.dragging && r.w < vp.w - 2.0f * margin)
    {
        float dx = 0.0f;
        if (r.x + r.w + margin > vp.x + vp.w)
            dx = r.x + r.w + margin - (vp.x + vp.w);
        if (r.x - dx < vp.x + margin)
            dx = r.x - vp.x - margin;
        const float to = fminf(fmaxf(h_.pos + dx, 0.0f), max_x());
        if (fabsf(to - h_.pos) >= 0.5f)
        {
            set_content_x(to);
            moved = true;
        }
    }

    if (can_flick_v() && !v_.dragging)
    {
        float dy = 0.0f;
        if (r.y + r.h + margin > vp.y + vp.h)
            dy = r.y + r.h + margin - (vp.y + vp.h);
        if (r.y - dy < vp.y + margin)
            dy = r.y - vp.y - margin;

        const float to = fminf(fmaxf(v_.pos + dy, 0.0f), max_y());
        if (fabsf(to - v_.pos) >= 0.5f)
        {
            set_content_y(to);
            moved = true;
        }
    }
    if (moved)
        want_next_frame();
    return moved;
}

void Flickable::glide(Motion& m, float to, float seconds)
{
    m.halt();
    if (seconds <= 0.0f || fabsf(to - m.pos) < 0.5f)
    {
        m.pos     = to;
        m.gliding = false;
        return;
    }
    m.gliding = true;
    m.from    = m.pos;
    m.to      = to;
    m.t       = 0.0f;
    m.dur     = seconds;
    m.clocked = false;
    want_next_frame();
}

// A throw, the way Android measures one: too slow and nothing is left behind,
// too fast and it is clamped, and in between the OverScroller spline says how
// far it goes and how long it takes. An axis that has opted out of the curve
// -- `friction` above zero -- just keeps the velocity and decays it in step().
void Flickable::start_fling(const Ctx& c, Motion& m, float v)
{
    const float dp  = c.scale > 0.0f ? c.scale : 1.0f;
    const float top = maximum_flick_velocity * dp;

    m.gliding  = false;
    m.flinging = false;
    v          = fit(v, -top, top);

    if (fabsf(v) < minimum_flick_velocity * dp)
    {
        m.vel = 0.0f;
        return;
    }
    m.vel = v;
    // Thrown from past a bound back towards the content (handle_release never
    // throws one further out): OverScroller's startAfterEdge() flings it in
    // when the throw would carry it past the bound, and otherwise only springs
    // it back. step() lets an inward throw run through the bound; this was a
    // spring back whatever the throw, a hard flick off a pulled-out end lost.
    const float max  = &m == &h_ ? max_x() : max_y();
    const float over = m.pos < 0.0f ? -m.pos : (m.pos > max ? m.pos - max : 0.0f);
    if (friction > 0.0f)
    {
        if (over > 0.0f && fabsf(v) / friction <= over)   // how far the decay carries it
            m.vel = 0.0f;
        return;
    }

    m.f_from   = m.pos;
    m.f_dur    = fling::duration(fabsf(v), dp);
    m.f_dist   = fling::distance(fabsf(v), dp) * (v > 0.0f ? 1.0f : -1.0f);
    m.f_t      = 0.0f;
    m.clocked  = false;
    m.flinging = m.f_dur > 0.0f;
    if (over > 0.0f && fabsf(m.f_dist) <= over)
    {
        m.flinging = false;
        m.vel      = 0.0f;
    }
}

float Flickable::max_x() const { return fmaxf(0.0f, content_.w - viewport_.w); }
float Flickable::max_y() const { return fmaxf(0.0f, content_.h - viewport_.h); }

// Right to left (flip_x), the left end -- atXBeginning -- is the content's end.
bool Flickable::at_x_beginning() const { return flip_x ? h_.pos >= max_x() - 0.01f : h_.pos <= 0.01f; }
bool Flickable::at_x_end() const       { return flip_x ? h_.pos <= 0.01f : h_.pos >= max_x() - 0.01f; }
bool Flickable::at_y_beginning() const { return v_.pos <= 0.01f; }
bool Flickable::at_y_end() const       { return v_.pos >= max_y() - 0.01f; }

// Moving includes springing back from past a bound.
bool Flickable::moving_h() const
{
    return h_.dragging || h_.vel != 0.0f || h_.pos < -0.01f || h_.pos > max_x() + 0.01f;
}

bool Flickable::moving_v() const
{
    return v_.dragging || v_.vel != 0.0f || v_.pos < -0.01f || v_.pos > max_y() + 0.01f;
}

float Flickable::visible_x_position() const
{
    if (content_.w <= 0.0f)
        return 0.0f;
    // From the left, as contentX measures it: right to left, the content's start is
    // at its right.
    return flip_x ? (content_.w - h_.pos - viewport_.w) / content_.w : h_.pos / content_.w;
}

float Flickable::visible_width_ratio() const
{
    return content_.w > 0.0f ? fminf(1.0f, viewport_.w / content_.w) : 1.0f;
}

float Flickable::visible_y_position() const
{
    return content_.h > 0.0f ? v_.pos / content_.h : 0.0f;
}

float Flickable::visible_height_ratio() const
{
    return content_.h > 0.0f ? fminf(1.0f, viewport_.h / content_.h) : 1.0f;
}

bool Flickable::can_flick_h() const
{
    switch (flickable_direction)
    {
    case Direction::Horizontal:
    case Direction::HorizontalAndVertical: return true;
    case Direction::Vertical:              return false;
    case Direction::AutoIfNeeded:          return content_.w - viewport_.w > 0.5f;
    default:                               return fabsf(content_.w - viewport_.w) > 0.5f;
    }
}

bool Flickable::can_flick_v() const
{
    switch (flickable_direction)
    {
    case Direction::Vertical:
    case Direction::HorizontalAndVertical: return true;
    case Direction::Horizontal:            return false;
    case Direction::AutoIfNeeded:          return content_.h - viewport_.h > 0.5f;
    default:                               return fabsf(content_.h - viewport_.h) > 0.5f;
    }
}

Size Flickable::measure_content(const Ctx&, Constraints)
{
    return { 0.0f, 0.0f };
}

void Flickable::place_content(const Ctx& c)
{
    const Rect vp    = viewport_;
    const bool any_h = flickable_direction == Direction::Horizontal ||
                       flickable_direction == Direction::HorizontalAndVertical;
    const bool any_v = flickable_direction != Direction::Horizontal;

    // Along an axis the content may run on, it is as big as it likes; across
    // one it may not, it is given the viewport, so a column fills the width.
    Constraints child;
    child.max_w = any_h ? kUnbounded : vp.w;
    child.max_h = any_v ? kUnbounded : vp.h;
    const Size extent = ItemContainer::measure_content(c, child);

    content_.w = content_width >= 0.0f ? content_width : extent.w;
    content_.h = content_height >= 0.0f ? content_height : extent.h;
    placed_cw_ = content_width;
    placed_ch_ = content_height;
    note_placed();

    // A bar written as an element of its own is arranged by its container,
    // which has no other way to know that the handle has moved.
    if (bar_v_ && standalone_bar(bar_v_))
        rearrange(bar_v_);
    if (bar_h_ && standalone_bar(bar_h_))
        rearrange(bar_h_);

    // The children go where an Item would put them, in the content's own
    // rectangle -- at least the viewport, so what is anchored to the bottom of
    // short content sits at the bottom of what shows -- moved by the position.
    // And at least as big as they measured to along an axis they may run on:
    // a contentHeight bound to a column's height has to be able to read the
    // column's own height. Boxed in the contentHeight written, a column was
    // cut to it, and one that read 0 while its page was hidden (a StackView
    // page pushed later) read back the viewport's height for good and never
    // scrolled -- the content item never shortens what it holds.
    const float box_w = fmaxf(fmaxf(content_.w, vp.w), any_h ? extent.w : 0.0f);
    const float box_h = fmaxf(fmaxf(content_.h, vp.h), any_v ? extent.h : 0.0f);
    // At whole pixels of scroll (P1, "Paint caches" in dil.cpp).
    ItemContainer::arrange(c, Rect{ vp.x - roundf(h_.pos), vp.y - roundf(v_.pos), box_w, box_h });
}

// A bar written as an element of its own: its container places it.
bool Flickable::standalone_bar(const Item* bar)
{
    const ScrollBar* b = static_cast<const ScrollBar*>(bar);
    return b && b->standalone();
}

void Flickable::bump_serial()
{
    serial_ = next_serial(serial_);
}

// The layout pass places a Flickable a finger has moved (watch_placement)
// before tick() runs, and tick() only bumped the serial when the position
// differed from the one placed -- so all through a drag nothing that polls
// the serial heard of it: contentY read the press position until the lift,
// then jumped the whole way (an app's Settings in landscape).
//
// And a moved position is new drawing for the view (P1): its children are
// arranged inside the scrolled content box, which the view's frame is while
// they are (ItemContainer::arrange), so arrange_to measured each child's move
// against a box that moved with it and saw none. Nothing stamped the view, it
// drew "the same" twice, earned a recording, and a fling or a spring-back --
// moved by tick() alone, with no layout pass to rearrange it -- was replayed
// at the old offset: a bounce off an end left on the screen past the end.
void Flickable::note_placed()
{
    if (h_.pos != h_.placed || v_.pos != v_.placed)
    {
        serial_ = next_serial(serial_);
        repaint(this);
        want_next_frame();   // for what reads the position, polled on the serial
    }
    h_.placed = h_.pos;
    v_.placed = v_.pos;
}

void Flickable::replace_now(const Ctx& c)
{
    replace(c);
    serial_ = next_serial(serial_);
}

void Flickable::replace(const Ctx& c)
{
    const Rect keep = frame;
    place_content(c);
    frame = keep;
}

// The positions brought to the pixels of `scale`, once for each change of it.
void Flickable::follow_scale(float scale)
{
    if (pos_scale_ == scale)
        return;
    if (pos_scale_ > 0.0f && scale > 0.0f)
    {
        const float k = scale / pos_scale_;
        for (Motion* m : { &h_, &v_ })
        {
            m->pos    *= k;
            m->placed *= k;
            m->vel    *= k;
            m->from   *= k;
            m->to     *= k;
            m->f_from *= k;
            m->f_dist *= k;
        }
        scale_changed(k);
        // What reads contentX or contentY is polled on the serial: in dp
        // they are what they were, but they were read before this, as the
        // old pixels over the new scale.
        serial_ = next_serial(serial_);
        want_next_frame();
    }
    pos_scale_ = scale;
}

// What is written is in the frame's pixels, and a view not laid out since the
// scale changed -- hidden, or in this frame's bindings and handlers, before its
// layout -- still has the old scale's: brought along first, or the written
// position would be too when the view is next arranged (a SwipeView under a
// settings page that zooms came back between two pages, 2026-12-29).
void Flickable::before_write()
{
    if (pos_scale_ > 0.0f)   // 0: never arranged, nothing to bring along
        follow_scale(font::frame_scale());
}

void Flickable::arrange(const Ctx& c, Rect final_rect)
{
    DIL_COUNT_ARRANGE();
    follow_scale(c.scale);
    frame     = final_rect;
    viewport_ = inner_rect(final_rect);
    replace(c);
    // The bars are the view's own parts: mirrored as its children are, so a
    // vertical one goes to the left edge right to left.
    if (bar_v_ && !standalone_bar(bar_v_))
    {
        bar_v_->resolve_mirror(pass_mirror_, pass_inherit_);
        bar_v_->arrange(c, frame);
    }
    if (bar_h_ && !standalone_bar(bar_h_))
    {
        bar_h_->resolve_mirror(pass_mirror_, pass_inherit_);
        bar_h_->arrange(c, frame);
    }
}

void Flickable::step(const Ctx& c, Motion& m, float max, bool can)
{
    // Review 2026-11-14: an extent that is not a number -- a topMargin or a
    // contentHeight worked out as 0 / 0 for a frame -- made the position NaN
    // in the formulas below, and from NaN none of them comes back: the view
    // stayed empty after the margin was a number again. Such a position
    // starts over at the top.
    if (!(max - max == 0.0f))
        max = 0.0f;
    if (!(m.pos - m.pos == 0.0f) || !(m.vel - m.vel == 0.0f))
    {
        m.pos = 0.0f;
        m.halt();
    }
    // The content got shorter (a model emptied or reset, rows removed) or the
    // viewport taller under an axis at rest: it is put at the new end at once,
    // as setting contentHeight fixes up Immediate when nothing
    // moves it. It sprang back instead -- a file list scrolled down, swapped for
    // a shorter folder's (or emptied while the next one loads), slid down into
    // place elastically. Only a finger or a throw past an end springs back.
    if (!m.dragging && !m.gliding && !m.flinging && m.vel == 0.0f && m.seen_max >= 0.0f && max < m.seen_max &&
        m.pos > max && m.pos <= m.seen_max + 0.5f)
        m.pos = max;
    m.seen_max = max;
    if (m.dragging)
    {
        m.gliding  = false;
        m.flinging = false;
        return;   // the finger moves it; see drag_by()
    }

    // A finger held still past an end asks for no frames, so the first one
    // after it lifts can come hundreds of milliseconds after the last: taken
    // whole, that one step put the content straight back at its bound -- the
    // "sometimes it springs, sometimes it snaps" of a list let go of. No step
    // moves it further than one at kMaxStep would.
    const float dt = fminf(c.dt, kMaxStep);

    // Easing out towards where it was sent.
    if (m.gliding)
    {
        m.t = motion_time(c, m.clock, m.clocked, m.t, dt);
        const float u = m.t >= m.dur ? 1.0f : m.t / m.dur;
        const float e = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
        m.pos = m.from + (m.to - m.from) * e;
        m.vel = 0.0f;
        if (u >= 1.0f)
            m.gliding = false;
        return;
    }

    const float dp = c.scale > 0.0f ? c.scale : 1.0f;

    if (!can)
    {
        m.vel      = 0.0f;
        m.flinging = false;
        m.pos      = inside(m.pos, max);
        return;
    }

    const bool below = m.pos < 0.0f;
    const bool above = m.pos > max;
    // A throw from past a bound back into the content goes on into it
    // (start_fling() kept only one that carries past the bound): the curve or
    // the decay has it, not the spring.
    const bool heading_in = m.flinging ? ((below && m.f_dist > 0.0f) || (above && m.f_dist < 0.0f))
                                       : ((below && m.vel > 0.0f) || (above && m.vel < 0.0f));
    if ((below || above) && !heading_in)
    {
        const float bound = below ? 0.0f : max;

        // Past a bound the spring has it, not the curve: whatever speed the
        // curve had reached is what the brake below works on.
        m.flinging = false;

        // Past a bound it may not be past at all: straight back.
        if (!allows_drag_over() && !allows_overshoot())
        {
            m.pos = bound;
            m.vel = 0.0f;
            return;
        }

        // A flick still carrying it further out is braked hard -- where a flick
        // may carry it past at all; DragOverBounds only lets a finger pull it...
        if (allows_overshoot() && ((below && m.vel < 0.0f) || (above && m.vel > 0.0f)))
        {
            // v(t) = v0 e^(-kt), and the way it goes the 60 Hz steps' (see
            // kOvershootBrake): exact, so any frame rate draws one curve.
            const float decay = expf(-kOvershootBrakeRate * dt);
            m.pos += m.vel * (1.0f - decay) / kOvershootBrake;
            m.vel *= decay;
            const float limit = kOvershootLimit * dp;
            if (m.pos < -limit)
            {
                m.pos = -limit;
                m.vel = 0.0f;
            }
            if (m.pos > max + limit)
            {
                m.pos = max + limit;
                m.vel = 0.0f;
            }
            if (fabsf(m.vel) < 20.0f * dp)
                m.vel = 0.0f;
            return;
        }

        // ...and then it springs back, quickly at first and gently at the end.
        m.vel = 0.0f;
        m.pos = bound + (m.pos - bound) * expf(-kReboundRate * dt);
        if (fabsf(bound - m.pos) < 0.5f)
            m.pos = bound;
        return;
    }

    // Coasting along Android's curve. The spline says where the content is as
    // a share of the whole throw, and how fast it is going there; the end the
    // throw heads for, once the curve runs into it, takes it over -- stopping
    // it, or handing the speed to the overshoot brake on the next frame. (Only
    // that end: a throw from past the other one runs in through it.)
    if (m.flinging)
    {
        m.f_t = motion_time(c, m.clock, m.clocked, m.f_t, dt);
        const float u = m.f_dur > 0.0f ? m.f_t / m.f_dur : 1.0f;

        float share = 1.0f, speed = 0.0f;
        fling::sample(u, share, speed);

        const float to = m.f_from + m.f_dist * share;
        m.vel = m.f_dur > 0.0f ? speed * m.f_dist / m.f_dur : 0.0f;
        if (u >= 1.0f)
        {
            m.flinging = false;
            m.vel      = 0.0f;
        }

        if (m.f_dist > 0.0f ? to > max : to < 0.0f)
        {
            m.flinging = false;
            if (allows_overshoot())
            {
                // Onto the edge, at the speed the curve had reached, never the
                // whole rest of the throw -- the way OverScroller hands a fling
                // over to its after-edge phase -- and the part of this step
                // after the curve crossed it spent in the brake above. (It was
                // one whole frame past at that speed, so the bounce went
                // further out the longer the frames: v / 60 more at 60 Hz
                // than at 120.)
                const float edge = m.f_dist > 0.0f ? max : 0.0f;
                const float span = to - m.pos;
                const float past = span != 0.0f ? fminf(fmaxf((to - edge) / span, 0.0f), 1.0f) : 0.0f;
                const float rest = expf(-kOvershootBrakeRate * dt * past);
                m.pos = edge + m.vel * (1.0f - rest) / kOvershootBrake;
                m.vel *= rest;
            }
            else
            {
                m.pos = inside(to, max);
                m.vel = 0.0f;
            }
            return;
        }
        m.pos = to;
        return;
    }

    if (m.vel == 0.0f)
        return;

    if (friction > 0.0f)
    {
        // v(t) = v0 e^(-friction t), stepped exactly: `friction` is the share
        // of its speed the content loses each second, at any frame rate.
        const float decay = expf(-friction * dt);
        m.pos += m.vel * (1.0f - decay) / friction;
        m.vel *= decay;
        if (fabsf(m.vel) < 8.0f * dp)
            m.vel = 0.0f;
    }
    else
    {
        // Constant deceleration, its distance worked out rather than stepped,
        // so a step that brings it to rest stops it where it would have.
        const float a = flick_deceleration * dp;
        const float s = m.vel > 0.0f ? 1.0f : -1.0f;
        if (a <= 0.0f)
            m.pos += m.vel * dt;
        else if (fabsf(m.vel) <= a * dt)
        {
            m.pos += m.vel * m.vel / (2.0f * a) * s;
            m.vel = 0.0f;
        }
        else
        {
            m.pos += m.vel * dt - s * a * dt * dt * 0.5f;
            m.vel -= s * a * dt;
        }
    }

    // An end it may not be thrown past stops it. (One it is past and coming
    // in from is the spring's again once the throw is spent.)
    if (!allows_overshoot() && !heading_in && (m.pos < 0.0f || m.pos > max))
    {
        m.pos = inside(m.pos, max);
        m.vel = 0.0f;
    }
}

bool Flickable::ancestor_scrolls(bool vertical) const
{
    for (const Item* it = parent; it; it = it->parent)
        if (const Flickable* f = const_cast<Item*>(it)->as_flickable())
            if (f->interactive && (vertical ? f->can_flick_v() : f->can_flick_h()))
                return true;
    return false;
}

//-----------------------------------------------------------------------------
// Pull to refresh
//-----------------------------------------------------------------------------

namespace pull {
namespace {
void (*g_source)(Look&) = nullptr;
} // namespace
bool set_look_source(void (*source)(Look&))
{
    g_source = source;
    return true;
}
void look(Look& out)
{
    out = Look{};
    if (g_source)
        g_source(out);
}
} // namespace pull

namespace {
uint32_t faded(uint32_t col, float k)
{
    k = fminf(fmaxf(k, 0.0f), 1.0f);
    const uint32_t a = (uint32_t)((float)(col >> 24) * k + 0.5f);
    return (col & 0x00FFFFFFu) | (a << 24);
}
} // namespace

float Flickable::pull_progress(const Ctx& c) const
{
    pull::Look l;
    pull::look(l);
    const float dp = c.scale > 0.0f ? c.scale : 1.0f;
    return l.threshold > 0.0f ? pull_ / (l.threshold * dp) : 0.0f;
}

// A vertical drag's `delta` (finger px, down positive) at the top end, while
// pulling to refresh: true when the pull took it all.
bool Flickable::pull_drag(const Ctx& c, float delta, float max)
{
    pull::Look l;
    pull::look(l);
    const float dp = c.scale > 0.0f ? c.scale : 1.0f;
    const float mx = l.max * dp;
    Motion&     m  = v_;
    if (l.mode == 1)
    {
        // iOS: the content itself comes down, stretched as any pull past the
        // start is, even in a view that stops at its bounds.
        const float d = -delta;
        if (m.pos < 0.0f || (m.pos <= 0.0f && d < 0.0f))
        {
            m.pos = fminf(fmaxf(stretched(m.pos, d, 0.0f, max, kDragOverResistance), -mx), max);
            pull_ = fmaxf(0.0f, -m.pos);
            want_next_frame();
            return true;
        }
        pull_ = 0.0f;
        return false;
    }
    // Material: the content stays, and the indicator follows the finger at
    // half its speed; going back up takes the pull in first.
    if (delta > 0.0f && m.pos <= 0.0f)
    {
        pull_ = fminf(pull_ + delta * 0.5f, mx);
        want_next_frame();
        return true;
    }
    if (delta < 0.0f && pull_ > 0.0f)
    {
        const float need = pull_ * 2.0f;
        if (-delta <= need)
        {
            pull_ += delta * 0.5f;
            want_next_frame();
            return true;
        }
        pull_ = 0.0f;
        // What is left of the move scrolls the content.
        const float rest = delta + need;
        m.pos = inside(m.pos - rest, max);
        return true;
    }
    return false;
}

// Settling: the indicator (or the iOS gap) goes back, or holds at the
// threshold while refreshing. True when it moved the content itself.
bool Flickable::pull_tick(const Ctx& c)
{
    if (!pull_refresh)
    {
        pull_         = 0.0f;
        pull_pending_ = false;
        return false;
    }
    pull::Look l;
    pull::look(l);
    const float dp = c.scale > 0.0f ? c.scale : 1.0f;
    const float dt = c.dt > 0.0f ? fminf(c.dt, 0.1f) : 0.016f;
    if (refreshing)
        pull_pending_ = false;
    else if (pull_pending_ && (pull_wait_ += dt) > 0.5f)
        pull_pending_ = false;   // asked for, and the app never said it was refreshing
    const bool  holding = refreshing || pull_pending_;
    const float hold    = holding ? l.threshold * dp : 0.0f;
    if (holding)
    {
        spin_ += dt * 1.1f;
        spin_ -= floorf(spin_);
        want_next_frame();
    }
    if (v_.dragging)
        return false;
    if (l.mode == 1)
    {
        // The content rests with the gap open while refreshing -- also when
        // the app began the refresh with the list at its top and no pull:
        // the gap stayed shut and the spinner was drawn half above the
        // list's edge (controls audit 2027-01-01). Scrolled down, the list
        // is left where it is.
        if (holding && (v_.pos < 0.0f || (refreshing && v_.pos == 0.0f)) && !v_.flinging)
        {
            v_.vel = 0.0f;
            v_.pos = -hold + (v_.pos + hold) * expf(-12.0f * dt);
            if (fabsf(v_.pos + hold) < 0.5f)
                v_.pos = -hold;
            pull_ = -v_.pos;
            want_next_frame();
            return true;
        }
        pull_ = fmaxf(0.0f, -v_.pos);
        return false;
    }
    if (pull_ != hold)
    {
        pull_ = hold + (pull_ - hold) * expf(-12.0f * dt);
        if (fabsf(pull_ - hold) < 0.5f)
            pull_ = hold;
        want_next_frame();
    }
    return false;
}

void Flickable::pull_paint(const Ctx& c) const
{
    if (pull_ < 0.5f && !refreshing)
        return;
    pull::Look l;
    pull::look(l);
    // In the gap there is nothing to draw in while it is shut (a refreshing
    // list scrolled down): the spinner stood half over the first row.
    if (l.mode == 1 && pull_ < 0.5f)
        return;
    const float dp    = c.scale > 0.0f ? c.scale : 1.0f;
    const float thr   = fmaxf(1.0f, l.threshold * dp);
    const float k     = fminf(pull_ / thr, 1.0f);
    const float cx    = frame.x + frame.w * 0.5f;
    const float r_arc = l.spinner * dp * 0.5f - l.stroke * dp * 0.5f;
    const bool  spin  = refreshing || pull_pending_;
    float       cy;
    c.dl->push_clip(frame.tl(), frame.br());
    if (l.mode == 1)
    {
        cy = frame.y + pull_ * 0.5f;
    }
    else
    {
        const float r = l.size * dp * 0.5f;
        cy = frame.y - r + pull_;
        c.dl->add_circle_filled(Vec2(cx, cy + 1.0f * dp), r + 0.5f * dp, faded(0x30000000u, k), 0);
        c.dl->add_circle_filled(Vec2(cx, cy), r, faded(l.disc, fmaxf(k, spin ? 1.0f : 0.0f)), 0);
    }
    // The arc: grows with the pull up to most of a turn, then turns on its
    // own while refreshing.
    const float two_pi = 6.2831853f;
    float a0, a1;
    if (spin)
    {
        a0 = spin_ * two_pi - two_pi * 0.25f;
        a1 = a0 + two_pi * 0.75f;
    }
    else
    {
        a0 = -two_pi * 0.25f + k * two_pi * 0.25f;
        a1 = a0 + two_pi * 0.8f * k;
    }
    if (a1 - a0 > 0.01f)
    {
        c.dl->path_clear();
        c.dl->path_arc_to(Vec2(cx, cy), r_arc, a0, a1, 0);
        c.dl->path_stroke(faded(l.arc, spin ? 1.0f : 0.3f + 0.7f * k), false, l.stroke * dp);
    }
    c.dl->pop_clip();
}


void Flickable::drag_by(const Ctx& c, Motion& m, float delta, float max)
{
    if (pull_refresh && &m == &v_ && pull_drag(c, delta, max))
        return;
    // The content follows the finger: a finger moving down moves the content
    // down, which takes the position back towards the start.
    float d = -delta;
    if (!allows_drag_over())
    {
        // A control above takes the pull at the top (nested_pull_top): the
        // content goes past its start for it, freely, as far as the limit.
        if (nested_pull_top > 0 && &m == &v_ && m.pos + d < 0.0f)
        {
            const float limit = kOvershootLimit * (c.scale > 0.0f ? c.scale : 1.0f);
            m.pos = fit(m.pos + d, -limit, max);
            return;
        }
        m.pos = inside(m.pos + d, max);
        return;
    }

    // Past a bound the finger stretches it, both ways (see stretched()).
    const float limit = kOvershootLimit * (c.scale > 0.0f ? c.scale : 1.0f);
    m.pos = fit(stretched(m.pos, d, 0.0f, max, kDragOverResistance), -limit, max + limit);
}

void Flickable::tick(const Ctx& c)
{
    if (!visible)
        return;

    // A contentWidth or contentHeight written since the content was placed is
    // the extent from now on, before the step: a zoom that writes the size and
    // the position together (zoom-around-a-point) put the position past
    // the old end, the step read that as overshoot and sprang part of the way
    // back, and the next frame placed it at the new size -- a jump every frame
    // of a pinch, the flicker is not wanted.
    if (content_width >= 0.0f)
        content_.w = content_width;
    if (content_height >= 0.0f)
        content_.h = content_height;

    // A ScrollView's offset written past an end is held at that end, now:
    // only a finger or a fling takes the content past a bound and lets it
    // spring back. (A ListView's extent is worked out after this, so its
    // written contentY is left as it is left.)
    // Not before the view is laid out, when where the end is is not known yet
    // (an offset restored at start would be put at 0).
    if (viewport_.w > 0.0f && viewport_.h > 0.0f)
    {
        if (written_x_ && !h_.dragging)
            h_.pos = inside(h_.pos, max_x());
        if (written_y_ && !v_.dragging)
            v_.pos = inside(v_.pos, max_y());
        written_x_ = written_y_ = false;
    }

    const float was_x = h_.pos, was_y = v_.pos;
    const bool  held  = pull_tick(c);
    step(c, h_, max_x(), can_flick_h());
    if (!held)
        step(c, v_, max_y(), can_flick_v());
    if (g_flick_trace && (v_.pos != was_y || v_.dragging || v_.pos != v_.placed || v_.flinging || v_.vel != 0.0f))
        trace("tick %p t %.1f dt %.1f y %.1f->%.1f placed %.1f vel %.0f max %.1f ch %.1f vh %.1f drag %d fling %d glide %d",
              (void*)this, c.time * 1000.0, c.dt * 1000.0f, was_y, v_.pos, v_.placed, v_.vel, max_y(), content_.h,
              viewport_.h, (int)v_.dragging, (int)v_.flinging, (int)v_.gliding);
    if (h_.pos != was_x || v_.pos != was_y)
        want_next_frame();   // coasting, or springing back into bounds
    // Still past a bound, or still on its way, with no finger on it: the next
    // frame too, even when this one did not move it -- a frame that moved
    // nothing asked for no other, and the content was left hanging past its
    // start, a gap over the first row, until something else drew.
    else if ((!h_.dragging && (h_.gliding || h_.flinging || h_.vel != 0.0f ||
                               h_.pos < -0.01f || h_.pos > max_x() + 0.01f)) ||
             (!v_.dragging && (v_.gliding || v_.flinging || v_.vel != 0.0f ||
                               v_.pos < -0.01f || v_.pos > max_y() + 0.01f)))
        want_next_frame();

    // A drag or a flick this frame, and a position set from a handler since the
    // last one, alike.
    if (h_.pos != h_.placed || v_.pos != v_.placed ||
        content_width != placed_cw_ || content_height != placed_ch_)
    {
        replace(c);
        serial_ = next_serial(serial_);
        want_next_frame();   // for what reads the position, polled on the serial
    }

    if (bar_v_ && !standalone_bar(bar_v_))
        bar_v_->tick(c);
    if (bar_h_ && !standalone_bar(bar_h_))
        bar_h_->tick(c);
    ItemContainer::tick(c);
}

void Flickable::paint(const Ctx& c)
{
    if (!visible)
        return;

    // Painted even with nothing inside, so an empty list still shows the panel
    // it lives in.
    paint_panel(c);

    if (clip)
        c.dl->push_clip(frame.tl(), frame.br());
    // Pinned in a ScrollView, a TextArea's text stops at its box (view_clip).
    if (has_view_clip_rect)
        c.dl->push_clip(view_clip_rect.tl(), view_clip_rect.br());
    paint_children(c, children);
    if (has_view_clip_rect)
        c.dl->pop_clip();
    if (clip)
        c.dl->pop_clip();
    if (pull_refresh && pull_paints)
        pull_paint(c);

    if (bar_v_ && bar_v_->visible && !standalone_bar(bar_v_))
        bar_v_->render(c);
    if (bar_h_ && bar_h_->visible && !standalone_bar(bar_h_))
        bar_h_->render(c);
}

void Flickable::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (!laid_out() || !enabled)
        return;
    if (clip && !frame.contains(p))
        return;
    if (has_view_clip_rect && !view_clip_rect.contains(p))
        return;

    // The bars sit over the content, so they are asked first.
    if (bar_v_ && !standalone_bar(bar_v_))
        bar_v_->hit_at(c, p, out);
    if (bar_h_ && !standalone_bar(bar_h_))
        bar_h_->hit_at(c, p, out);
    hit_children(c, children, p, out);
    hit_self(p, out);
}

//-----------------------------------------------------------------------------
// The finger
//-----------------------------------------------------------------------------

Flickable::Flick::Flick(Flickable& f) : PointerHandler(Kind::Flick), f_(f)
{
    filters   = true;
    item_like = true;
}

void Flickable::Flick::stop(EventPoint*)
{
    point_         = -1;
    dragging_      = false;
    multi_         = false;
    f_.h_.dragging = false;
    f_.v_.dragging = false;
}

void Flickable::Flick::handle_press(const Ctx& c, EventPoint& p)
{
    if (!f_.interactive)
        return;
    // A mouse button it is not dragged with (acceptedButtons): not its gesture.
    if (p.device == PointerDevice::Mouse && (f_.accepted_buttons & p.button) == 0)
        return;

    // A second finger before the first has started a drag: a pinch, or some
    // other thing two fingers do, and not this one's to scroll. One already
    // scrolling keeps scrolling.
    if (point_ >= 0)
    {
        if (!dragging_)
            multi_ = true;
        return;
    }

    point_    = p.id;
    dragging_ = false;
    multi_    = false;
    last_     = p.pos;
    grab_passive(p);

    // A finger on content that is still coasting, or springing back, holds it
    // where it is, and that is all the press does: nothing inside hears a tap.
    const float fast     = 50.0f * c.scale;
    const bool  coasting = fabsf(f_.h_.vel) > fast || fabsf(f_.v_.vel) > fast ||
                           f_.h_.gliding || f_.v_.gliding;
    const bool  outside  = f_.h_.pos < -0.5f || f_.h_.pos > f_.max_x() + 0.5f ||
                           f_.v_.pos < -0.5f || f_.v_.pos > f_.max_y() + 0.5f;

    // A finger down stops the content where it stands, the way ACTION_DOWN
    // stops an Android scroller. Only a press that caught it actually moving
    // takes the gesture with it, though: one that lands on a list all but at
    // rest is still a tap on whatever is under it.
    trace("press %p t %.1f y %.1f vel %.0f pos %.1f coasting %d outside %d", (void*)&f_, c.time * 1000.0, p.pos.y,
          f_.v_.vel, f_.v_.pos, (int)coasting, (int)outside);
    f_.h_.halt();
    f_.v_.halt();
    if (!coasting && !outside)
        return;

    if (!grab_exclusive(c, p))
        return;
    dragging_      = true;
    f_.h_.dragging = f_.can_flick_h();
    f_.v_.dragging = f_.can_flick_v();
}

void Flickable::Flick::handle_move(const Ctx& c, EventPoint& p)
{
    if (p.id != point_ || multi_)
        return;

    const bool can_h = f_.can_flick_h();
    const bool can_v = f_.can_flick_v();

    // Where the finger is, went down and last was, in the view's own
    // coordinates: inside something turned or scaled, what it went along the
    // view's own axes, in the view's own units (Flickable reads the
    // point's local position too). With nothing transformed these are the
    // screen's, as before. Read off the screen, a list in a holder turned a
    // quarter did not scroll under a finger going along it at all, and one
    // in a holder at half size moved half as far as the finger.
    const Vec2 at = f_.to_local(p.pos), down = f_.to_local(p.press_pos), was = f_.to_local(last_);

    if (!dragging_)
    {
        // Right to left, a finger going right moves on towards the end.
        const float away_x = (at.x - down.x) * (f_.flip_x ? -1.0f : 1.0f);
        const float away_y = at.y - down.y;
        const float dx     = can_h ? away_x : 0.0f;
        const float dy     = can_v ? away_y : 0.0f;
        const float t      = drag_threshold(c);
        if (fabsf(dx) <= t && fabsf(dy) <= t)
            return;

        // Android's rule, from ItemTouchHelper: the axis the finger has gone
        // furthest along decides whose gesture this is, and one this content
        // cannot move along is not its own -- which is what leaves a row free
        // to be swiped sideways out of a list that scrolls up and down. It is
        // only this move that is turned down: a drag that starts across and
        // comes round still scrolls, once the along-axis has caught up.
        const float went_x = fabsf(away_x);
        const float went_y = fabsf(away_y);
        if ((went_x > went_y && !can_h) || (went_y > went_x && !can_v))
            return;

        // Towards an end the content is already at, where it may not be pulled
        // past -- or, for a view that hands off (nested_hand_off), where
        // something holding it scrolls that way too: whatever holds this one
        // may have the drag instead.
        const bool across_now = fabsf(dx) > fabsf(dy);
        // A pull to refresh at the top is this view's even where it stops at
        // its bounds.
        const bool pull_ok = (f_.pull_refresh || f_.nested_pull_top > 0) && !across_now && dy > 0.0f &&
                             f_.v_.pos <= 0.0f;
        if ((!f_.allows_drag_over() || (f_.nested_hand_off && f_.ancestor_scrolls(!across_now))) &&
            p.exclusive != this && !pull_ok)
        {
            const bool  across = across_now;
            const float d      = across ? dx : dy;
            const float pos    = across ? f_.h_.pos : f_.v_.pos;
            const float max    = across ? f_.max_x() : f_.max_y();
            if ((d > 0.0f && pos <= 0.0f) || (d < 0.0f && pos >= max))
                return;
        }

        if (!grab_exclusive(c, p))
            return;
        dragging_      = true;
        f_.h_.dragging = can_h;
        f_.v_.dragging = can_v;
        f_.h_.halt();
        f_.v_.halt();
        last_          = p.pos;   // from here, so the content does not jump by the threshold
        trace("drag %p t %.1f y %.1f press_y %.1f pos %.1f", (void*)&f_, c.time * 1000.0, p.pos.y, p.press_pos.y,
              f_.v_.pos);
        return;
    }

    if (p.exclusive != this)
    {
        trace("move-lost %p t %.1f y %.1f exclusive %p", (void*)&f_, c.time * 1000.0, p.pos.y, (void*)p.exclusive);
        return;
    }
    trace("move %p t %.1f y %.1f dy %.1f pos %.1f", (void*)&f_, c.time * 1000.0, p.pos.y, p.pos.y - last_.y,
          f_.v_.pos);
    if (f_.h_.dragging)
        f_.drag_by(c, f_.h_, (at.x - was.x) * (f_.flip_x ? -1.0f : 1.0f), f_.max_x());
    if (f_.v_.dragging)
        f_.drag_by(c, f_.v_, at.y - was.y, f_.max_y());
    f_.h_.vel = 0.0f;
    f_.v_.vel = 0.0f;
    last_     = p.pos;
}

void Flickable::Flick::handle_release(const Ctx& c, EventPoint& p)
{
    if (p.id != point_)
        return;

    trace("release %p t %.1f y %.1f vy %.0f pos %.1f max %.1f dragging %d mine %d", (void*)&f_, c.time * 1000.0,
          p.pos.y, p.velocity.y, f_.v_.pos, f_.max_y(), (int)dragging_, (int)(p.exclusive == this));

    // Thrown with the finger's speed as it lifted: how far that carries is
    // Android's fling curve's to say.
    // Let go past an end while still pulling outwards, it is not thrown further
    // out -- Android's ScrollView flings on ACTION_UP only when
    // `(scrollY > 0 || v > 0) && (scrollY < range || v < 0)`, and springs back
    // otherwise. Thrown, the overshoot brake carried it on to the limit, a
    // gap of up to 150 dp over the start, on any quick pull at an end.
    // Let go past the pull's threshold: a refresh is asked for. A pull let go
    // throws nothing.
    bool pulled = false;
    if (dragging_ && p.exclusive == this && f_.pull_refresh && f_.pull_ > 0.5f)
    {
        pulled = true;
        pull::Look l;
        pull::look(l);
        const float dp = c.scale > 0.0f ? c.scale : 1.0f;
        if (f_.pull_ >= l.threshold * dp && !f_.refreshing)
        {
            ++f_.refresh_count_;
            f_.pull_pending_ = true;
            f_.pull_wait_    = 0.0f;
            f_.serial_       = next_serial(f_.serial_);
        }
        f_.v_.vel = 0.0f;
        want_next_frame();
    }
    if (dragging_ && p.exclusive == this && !pulled)
    {
        const auto throw_axis = [&](Motion& m, float v, float max) {
            if ((m.pos < 0.0f && v < 0.0f) || (m.pos > max && v > 0.0f))
                m.vel = 0.0f;
            else
                f_.start_fling(c, m, v);
        };
        // The speed along the view's own axes, as the moves were read.
        const Vec2 at  = f_.to_local(p.pos);
        const Vec2 on  = f_.to_local(Vec2(p.pos.x + p.velocity.x, p.pos.y + p.velocity.y));
        const Vec2 vel(on.x - at.x, on.y - at.y);
        if (f_.h_.dragging)
            throw_axis(f_.h_, f_.flip_x ? vel.x : -vel.x, f_.max_x());
        if (f_.v_.dragging)
            throw_axis(f_.v_, -vel.y, f_.max_y());
    }
    stop(&p);
}

void Flickable::Flick::handle_cancel(const Ctx&, EventPoint& p)
{
    if (p.id == point_)
    {
        trace("cancel %p pos %.1f dragging %d", (void*)&f_, f_.v_.pos, (int)dragging_);
        stop(&p);
    }
}

bool Flickable::Flick::approves_takeover(const PointerHandler& taker) const
{
    // A drag already under way keeps its finger -- except from a pinch, as
    // Flickable lets a PinchHandler have it: a second finger landing a
    // moment after the first had started to scroll is a zoom. Kept, the
    // scroll went on following the first finger while the pinch zoomed, both
    // moving the content -- a pinch that jumped and flickered, or lost to the
    // scroll altogether.
    return !dragging_ || taker.kind == Kind::Pinch;
}

namespace {
WheelScroll    g_wheel;
WheelLinesHook g_wheel_lines = nullptr;
} // namespace

void               set_wheel_scroll(const WheelScroll& w) { g_wheel = w; }
const WheelScroll& wheel_scroll() { return g_wheel; }
void               set_wheel_lines_hook(WheelLinesHook hook) { g_wheel_lines = hook; }
float              system_wheel_lines() { return g_wheel_lines ? g_wheel_lines() : 3.0f; }

bool Flickable::Flick::handle_wheel(const Ctx& c, const InputEvent& e)
{
    if (!f_.interactive)
        return false;

    // A vertical wheel moves content that runs vertically; content that only
    // runs sideways turns a plain wheel sideways too.
    const bool can_h = f_.can_flick_h();
    const bool can_v = f_.can_flick_v();

    Motion* m    = nullptr;
    float   n    = 0.0f;
    float   span = 0.0f;
    float   max  = 0.0f;
    if (can_v && e.wheel_y != 0.0f)
    {
        m    = &f_.v_;
        n    = e.wheel_y;
        span = f_.viewport_.h;
        max  = f_.max_y();
    }
    // ...unless something holding it runs vertically: the wheel is that one's
    // then. A row of cards across a page that scrolls took every notch that
    // found the mouse over it, so the page stopped there until the row had
    // gone all the way along (Flickable never turns a wheel; review
    // 2026-11-11g).
    else if (can_h && (e.wheel_x != 0.0f || (!can_v && e.wheel_y != 0.0f && !f_.ancestor_scrolls(true))))
    {
        m    = &f_.h_;
        // A sideways wheel moves the content the way it turns; right to left,
        // that is the other way along it. A plain wheel goes on through the
        // content either way.
        n    = e.wheel_x != 0.0f ? (f_.flip_x ? e.wheel_x : -e.wheel_x) : e.wheel_y;
        span = f_.viewport_.w;
        max  = f_.max_x();
    }
    if (!m || n == 0.0f)
        return false;

    // What a control above takes of a wheel past the start, in px
    // (nested_wheel_top).
    const bool  vertical = m == &f_.v_;
    const float past     = vertical && f_.nested_wheel_top > 0.0f
                         ? f_.nested_wheel_top * (c.scale > 0.0f ? c.scale : 1.0f) : 0.0f;

    // At that end already: whatever holds this one may scroll instead.
    if ((n > 0.0f && m->pos <= 0.0f && past <= 0.0f) || (n < 0.0f && m->pos >= max))
        return false;

    // A wheel is a jump, not a throw: no velocity is left behind, and a notch
    // during a flick stops it where the wheel puts it.
    // How far a notch goes: the app's WheelScroll -- lines of a height, so many
    // or the system's, else a share of the viewport.
    float notch = span * f_.wheel_step * g_wheel.scale;
    if (g_wheel.line_dp > 0.0f)
    {
        const float lines = g_wheel.lines < 0.0f ? system_wheel_lines() : g_wheel.lines;
        notch = lines < 0.0f ? span : lines * g_wheel.line_dp * (c.scale > 0.0f ? c.scale : 1.0f);
    }
    const float to = m->pos - n * notch;
    m->pos = n > 0.0f && to < 0.0f ? fmaxf(to, -past) : inside(to, max);
    m->halt();
    ++f_.wheel_serial_;
    if (vertical)
    {
        ++f_.wheels_y;
        // The control above takes its part before this frame is laid out: seen
        // only after the tick, the rows jumped by it for a frame.
        if (f_.nested_pull_top > 0)
        {
            f_.serial_ = next_serial(f_.serial_);
            want_next_frame();
        }
    }
    return true;
}

//-----------------------------------------------------------------------------
// ScrollView
//-----------------------------------------------------------------------------

// Pulled past its ends and thrown past them, springing back, as every view
// is (DragAndOvershootBounds; never by the wheel);
// `boundsBehavior: Flickable.StopAtBounds` turns it off.
ScrollView::ScrollView()
{
    clip = true;
}

Size ScrollView::measure_content(const Ctx& c, Constraints con)
{
    if (children.empty() || !children[0]->laid_out())
        return { 0.0f, 0.0f };

    const bool  vert = axis == Axis::Vertical;
    const float pad2 = padding * 2.0f;

    // The scrolling axis is free -- that is the whole point -- so the child is
    // measured unbounded along it and clipped later.
    Constraints child;
    if (vert)
    {
        child.max_w = bounded(con.max_w) ? fmaxf(0.0f, con.max_w - pad2) : kUnbounded;
        child.max_h = kUnbounded;
    }
    else
    {
        child.max_w = kUnbounded;
        child.max_h = bounded(con.max_h) ? fmaxf(0.0f, con.max_h - pad2) : kUnbounded;
    }

    const Size s = children[0]->measure(c, child);

    // A viewport asks for the cross extent it needs and no more along the
    // scrolling axis: it takes whatever it is given there.
    return vert ? Size{ s.w + pad2, 0.0f } : Size{ 0.0f, s.h + pad2 };
}

void ScrollView::place_content(const Ctx& c)
{
    note_placed();
    placed_cw_ = content_width;
    placed_ch_ = content_height;

    if (children.empty() || !children[0]->laid_out())
    {
        content_ = Size{};
        return;
    }

    const bool vert  = axis == Axis::Vertical;
    const Rect inner = viewport_;

    Constraints child;
    if (vert)
    {
        child.max_w = inner.w;
        child.max_h = kUnbounded;
    }
    else
    {
        child.max_w = kUnbounded;
        child.max_h = inner.h;
    }

    const Size s = children[0]->measure(c, child);
    content_ = s;
    children[0]->resolve_mirror(pass_mirror_, pass_inherit_);

    // A child that fills the view (a TextArea) is at least the view's size.
    const float ch = children[0]->fills_view ? fmaxf(s.h, inner.h) : s.h;
    const float cw = children[0]->fills_view ? fmaxf(s.w, inner.w) : s.w;
    if (children[0]->fills_view)
        content_ = Size{ cw, ch };
    if (vert)
        children[0]->arrange_to(c, Rect{ inner.x, inner.y - roundf(v_.pos), inner.w, ch });
    else
        children[0]->arrange_to(c, Rect{ inner.x - roundf(h_.pos), inner.y, cw, inner.h });
}

} // namespace dil
