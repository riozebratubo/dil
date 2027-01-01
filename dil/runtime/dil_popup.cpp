// DIL - popups drawn above the screen. See dil_popup.h.

#include "dil/runtime/dil_popup.h"

#include "dil/runtime/dil_focus.h"
#include "dil/runtime/dil_i18n.h"

#include <algorithm>
#include <utility>

#include <math.h>

namespace dil {

namespace {

const PopupHost* g_host = nullptr;

// Room round a popup's window for its shadow, in dp: what most styles throw
// (a menu's, 12 dp of blur and 8 down) with some to spare. A popup whose
// content says it paints further (Item::paint_outset(): the Fluent dialog's
// glow reaches 72 dp, and 16 lower) gets that much, up to kShadowRoomMost:
// at a fixed 24 its window cut the shadow off square.
const float kShadowRoom     = 24.0f;
const float kShadowRoomMost = 160.0f;

// How far anything under `it` paints past `box`, in px.
float past_box(const Item& it, const Rect& box, int depth)
{
    if (!it.visible || depth > 6)
        return 0.0f;
    float most = 0.0f;
    // What it paints past its frame itself (a glow, a RectangularShadow), or a
    // layer of its own does (layer.effect's shadow or blur, a MultiEffect's).
    const float o = fmaxf(it.paint_outset(), it.layer ? it.layer->spread() : 0.0f);
    if (o > 0.0f)
    {
        const Rect& f = it.frame;
        most = fmaxf(most, box.x - (f.x - o));
        most = fmaxf(most, box.y - (f.y - o));
        most = fmaxf(most, f.x + f.w + o - (box.x + box.w));
        most = fmaxf(most, f.y + f.h + o - (box.y + box.h));
    }
    // Not below something that cuts what it holds.
    if (const std::vector<Item*>* kids = it.clips() ? nullptr : it.child_list())
        for (const Item* k : *kids)
            if (k)
                most = fmaxf(most, past_box(*k, box, depth + 1));
    return most;
}

} // namespace

void set_popup_host(const PopupHost* host)
{
    g_host = host;
}

Popup::~Popup()
{
    if (surface_ && g_host && g_host->close)
        g_host->close(*this);
    surface_ = nullptr;
    if (open_ || going_)
        overlay::hide(this);
}

namespace {

// Back and Escape close the topmost popup: registered the first time one
// opens, so a screen with no popup never pulls this in.
bool close_topmost(const Ctx& c)
{
    return popup_close_top(c);
}

} // namespace

namespace {
void close_orphans();
}

void Popup::open()
{
    if (open_)
        return;
    // (installed once: add_frame_task_hook() takes the same hook only once)
    add_frame_task_hook(&close_orphans);
    overlay::set_back_key(&close_topmost, overlay::kBackRankPopup);
    // Still going: it turns back from what is drawn. Otherwise it starts
    // from nothing on the first frame it is drawn in.
    if (going_)
        shown_ = enter_ms > 0.0f ? shown_for_alpha(motion_alpha(), true) : 1.0f;
    else
    {
        shown_    = enter_ms > 0.0f ? 0.0f : 1.0f;
        moved_at_ = -1.0;
    }
    going_      = false;
    open_       = true;
    claimed_    = false;
    own_window_ = false;
    overlay::show(this);
    want_next_frame();
}

namespace {

// What is inside a popup that closes is not ticked again, so an editor that
// had focus would keep its keyboard and its handles: tell each of them.
void blur_tree(Item* it, int depth)
{
    if (!it || depth > 64)
        return;
    it->blur();
    // By index, the list looked up again each time: blur() says
    // editingFinished, whose handler may create into this very container
    // (review 2026-11-02g; a range-for read freed storage then).
    for (size_t i = 0;; ++i)
    {
        const std::vector<Item*>* kids = it->child_list();
        if (!kids || i >= kids->size())
            break;
        blur_tree((*kids)[i], depth + 1);
    }
}

} // namespace

namespace {
void close_nested(const Item* content);
Popup* window_popup(const void* session);
const Item* top_of(const Item* it);
bool opened_from(const Popup* p, const Item* content);
}

void Popup::close()
{
    if (!open_)
        return;
    // Still coming in: it goes back from what is drawn.
    const float drawn = motion_alpha();
    open_ = false;
    if (shown_ < 1.0f)
        shown_ = shown_for_alpha(drawn, false);
    // Faded out over exit_ms when it was drawn over its window: it stays on
    // the overlay until then, drawn only (finish_going()). One in a window of
    // its own goes now, with its window.
    going_ = exit_ms > 0.0f && shown_ > 0.0f && !surface_ && !windowed() && place != Place::Fill &&
             content && frame_.w > 0.0f;
    if (!going_)
        overlay::hide(this);
    if (surface_ && g_host && g_host->close)
        g_host->close(*this);
    if (surface_)
        was_surface_ = surface_;
    surface_ = nullptr;
    blur_tree(content, 0);
    // What was opened from inside it goes with it: a combo box's list, a menu,
    // a dialog's own dialog. Nothing else would close them -- the press that
    // closed this one landed on a button in it, which no other layer hears of.
    close_nested(content);
    want_next_frame();
}

bool Popup::windowed() const
{
    return g_host && !own_window_ && place != Place::Fill;
}

bool Popup::mine(const Ctx& c)
{
    if (!claimed_)
    {
        claimed_ = true;
        // In the tree of a layer -- a Window's content, a dialog's: it
        // belongs where that layer's keys arrive.
        const Item* at      = anchor ? anchor : origin;
        const void* surface = nullptr;
        const void* keys    = nullptr;
        bool        own     = false;
        if (at && overlay::layer_of(at, surface, keys, own))
            session_ = keys;
        else
        {
            // Opened from a popup that has a window of its own: it belongs
            // where that one does, which is where the keys are.
            // Found, the owner may well be the main window, whose session is
            // null: a submenu first laid out in the frame of the menu window
            // that just closed took that dead window as its own, and never
            // showed.
            bool        found = false;
            const void* owner = popup_owner_of_window(c.session, &found);
            session_ = found ? owner : c.session;
        }
    }
    return c.session == session_;
}

// A popup is a tree of its own: no container hands it mirroring, so it takes
// the language's, as a screen's root does (the generated layout()). A
// Popup.mirrored is the locale's direction too. Without this a menu or a
// dialog of a right-to-left app was laid out left to right.
static void take_language_mirror(Item& content)
{
    content.resolve_mirror(false, false);
    content.apply_language_mirror_default(i18n::is_rtl(i18n::current_language()));
}

void Popup::layout(const Ctx& c)
{
    if (!open_ || !content)
        return;
    take_language_mirror(*content);
    const bool here = mine(c);
    if (windowed())
    {
        if (here)
            place_window(c);
        else if (surface_ && c.session == surface_)
            content->arrange(c, Rect{ window_pad_, window_pad_, frame_.w, frame_.h });
        return;
    }
    if (!here)
        return;
    // Another component laying out in bounds that are not the ones this is
    // drawn in -- the preview panel beside the screen -- is not asking.
    if (screen_.w > 0.0f && c.bounds != screen_)
        return;
    place_content(c);
}

Rect Popup::anchor_rect(const Ctx& c) const
{
    return anchor ? item_rect(c, anchor) : c.bounds;
}

Rect Popup::item_rect(const Ctx& c, const Item* it) const
{
    // Beside the anchor where it is drawn: a ComboBox or a Menu's button in
    // a holder scaled to fit the window opened its list where the control
    // would be unscaled -- on top of it, or a hundred pixels away (review
    // 2026-11-13g).
    (void)c;
    Rect a = it->drawn(it->frame);

    // An anchor inside a popup that has a window of its own is where that
    // window's content put it, from the window's corner: in the coordinates
    // this is placed in, it is where that popup's window is, and then that far in.
    if (g_host)
    {
        const Item* top = top_of(it);
        const void* surface = nullptr;
        const void* keys    = nullptr;
        bool        own     = false;
        if (overlay::layer_of(top, surface, keys, own) && own && surface != keys)
            if (const Popup* p = window_popup(surface))
            {
                a.x += p->frame_.x - p->window_pad_;
                a.y += p->frame_.y - p->window_pad_;
            }
    }
    return a;
}

// Where it opens from, in the frame's pixels: what picks its monitor.
Rect Popup::opening_rect(const Ctx& c) const
{
    const float scale = c.scale > 0.0f ? c.scale : 1.0f;
    switch (place)
    {
    case Place::Anchor:
    case Place::Side:   return anchor_rect(c);
    case Place::Point:  return Rect{ c.bounds.x + x * scale, c.bounds.y + y * scale, 1.0f, 1.0f };
    case Place::Over:   return over;
    default:            return c.bounds;
    }
}

Rect Popup::where(const Ctx& c, const Rect& room)
{
    const float scale = c.scale > 0.0f ? c.scale : 1.0f;
    const Rect  a     = anchor_rect(c);

    // How big it wants to be, inside what is left of the room it has.
    const float roomw = fmaxf(room.w - 2.0f * margin * scale, 1.0f);
    Constraints con;
    con.max_w = width > 0.0f                              ? width * scale
              : place == Place::Anchor && anchor && !hug  ? a.w
                                                          : roomw;
    // A given most (a combo box's maxPopupHeight) is never more than the room.
    const float roomh = fmaxf(room.h - 2.0f * margin * scale, 1.0f);
    con.max_h = max_height > 0.0f ? fminf(max_height * scale, roomh) : roomh;
    if (natural_width && width <= 0.0f && (place == Place::Center || place == Place::Point))
    {
        // What fills a free axis falls back to its content (Item::measure),
        // so this is the width it would have with nothing to fill; then it is
        // measured again at that width, for the height a wrapped text takes.
        con.max_w = fminf(con.max_w, fmaxf(c.bounds.w - 2.0f * margin * scale, 1.0f));
        Constraints free = con;
        free.max_w = kUnbounded;
        // A pixel over what it measured: a text laid out at exactly its own
        // width wrapped when the sums on the way down came out a hair under
        // it -- a dialog as wide as its title showed the title on two lines
        // (controls audit 2026-12-31).
        const float own = ceilf(content->measure(c, free).w) + 1.0f;
        con.max_w = fminf(fmaxf(own, natural_min * scale), con.max_w);
    }
    else if (width > 0.0f && !fixed_width)
    {
        // A given width without fixed_width is the least it takes, as the
        // field says: a menu at least menuWidth wide grows to its widest row
        // (max(background, content)), up to the room there is.
        // Capped at `width`, every Menu but material2's (the one style
        // that elides on purpose) cut long rows short (review 2026-11-23f).
        Constraints free = con;
        free.max_w = kUnbounded;
        con.max_w = fminf(fmaxf(content->measure(c, free).w, width * scale), fmaxf(roomw, width * scale));
    }
    const Size want = content->measure(c, con);

    // How close to each edge of the room it may come: none for an anchored
    // popup unless it keeps its margins (anchor_margins).
    const bool  margins = place != Place::Anchor || anchor_margins;
    const float m    = margins ? margin * scale : 0.0f;
    auto side = [&](float own) { return !margins ? 0.0f : own >= 0.0f ? own * scale : m; };
    const float ml = side(margin_left), mr = side(margin_right);
    const float mt = side(margin_top), mb = side(margin_bottom);
    const Rect  in{ room.x + ml, room.y + mt, fmaxf(room.w - ml - mr, 1.0f), fmaxf(room.h - mt - mb, 1.0f) };

    // A list under a combo box is as wide as the box; anything else is as wide
    // as it asked to be.
    const float w = (place == Place::Anchor || place == Place::Over || place == Place::Side) && fixed_width && width > 0.0f
                  ? fminf(con.max_w, in.w)
                  : place == Place::Anchor && !hug
                  ? fminf(fmaxf(want.w, con.max_w), in.w)
                  : fminf(want.w, con.max_w);
    const float h = fminf(want.h, con.max_h);

    float px = 0.0f;
    float py = 0.0f;
    if (place == Place::Center)
    {
        px = c.bounds.x + (c.bounds.w - w) * 0.5f;
        py = c.bounds.y + (c.bounds.h - h) * 0.5f;
    }
    else if (place == Place::Point)
    {
        px = c.bounds.x + x * scale;
        py = c.bounds.y + y * scale;
    }
    else if (place == Place::Over)
    {
        px = over.x + (over.w - w) * 0.5f;
        py = over.y + (over.h - h) * 0.5f;
    }
    else if (place == Place::Side)
    {
        // Beside the popup the anchor (a row) is in -- not the row, which a
        // menu's side padding keeps short of its edges -- after its trailing
        // edge, or before it when that runs off the room and the other side
        // has it, as a desktop's submenu flips. Right to left the other way
        // round. With no room either side it stays on its own side and the
        // clamp below brings it in, over the menu.
        const Rect  box  = anchor ? item_rect(c, top_of(anchor)) : a;
        const float ov   = overlap * scale;
        const float after  = box.x + box.w - ov;
        const float before = box.x - w + ov;
        const bool  rtl    = i18n::is_rtl(i18n::current_language());
        if (!rtl)
            px = (after + w > in.x + in.w && before >= in.x) ? before : after;
        else
            px = (before < in.x && after + w <= in.x + in.w) ? after : before;
        // Level with the row, less the menu's own top padding; up from the
        // bottom when it would run off (the clamp below).
        py = a.y - side_dy * scale;
    }
    else
    {
        // Below the anchor, or above it when there is no room below; or over
        // it, when that is how it opens; or above it first (a tooltip), and
        // below only when the room above is short.
        const float g = gap * scale;
        if (over_anchor)
        {
            py = a.y;
        }
        else if (prefer_above)
        {
            py = a.y - g - h;
            if (py < in.y)
            {
                py                = a.y + a.h + g;
                const float below = in.y + in.h - py;
                if (h > below)
                    py = in.y + in.h - h;
            }
        }
        else
        {
            py                = a.y + a.h + g;
            const float below = in.y + in.h - py;
            if (h > below)
            {
                const float above = a.y - g - in.y;
                py = (above >= h) ? a.y - g - h : in.y + in.h - h;
            }
        }
        // Its leading edge on the anchor's -- the right-hand ones right to
        // left for one narrower or wider than its anchor (hug): a tip or a
        // palette opened toward the screen's end there. Or its middle over
        // the anchor's (center_on_anchor).
        px = center_on_anchor ? a.x + (a.w - w) * 0.5f
           : hug && i18n::is_rtl(i18n::current_language()) ? a.x + a.w - w
                                                            : a.x;
    }

    // Inside the room less its margins, whichever way it was placed.
    if (px + w > in.x + in.w)
        px = in.x + in.w - w;
    if (py + h > in.y + in.h)
        py = in.y + in.h - h;
    if (px < in.x)
        px = in.x;
    if (py < in.y)
        py = in.y;

    return Rect{ px, py, w, h };
}

void Popup::place_content(const Ctx& c)
{
    // The whole screen, and what is in it puts itself where it belongs: a
    // drawer slides its panel in from an edge, and the panel is what says so.
    if (place == Place::Fill)
    {
        frame_ = c.bounds;
        content->arrange(c, frame_);
        return;
    }
    frame_ = where(c, c.bounds);
    content->arrange(c, frame_);
}

// The see-through room its window keeps round it, in px.
float Popup::wanted_pad(const Ctx& c) const
{
    if (!g_host || !g_host->see_through)
        return 0.0f;
    const float sc = c.scale > 0.0f ? c.scale : 1.0f;
    return floorf(fminf(fmaxf(kShadowRoom * sc, ceilf(paints_past_)), kShadowRoomMost * sc) + 0.5f);
}

void Popup::place_window(const Ctx& c)
{
    // It may cover the monitor, not only the window it came from.
    Rect room = c.bounds;
    if (g_host->work_area)
    {
        Rect work{};
        if (g_host->work_area(session_, nullptr, work) && work.w > 0.0f && work.h > 0.0f)
            room = work;
    }
    Rect f = where(c, room);
    // The monitor of its window is the one most of that window is on: a menu
    // or a combo box's list opened from the part of the window on another
    // monitor went to that first one, away from what opened it. It goes on
    // the monitor where it opens, as it would if the whole window were there
    // -- when it has as much room there.
    if (own_monitor && g_host->work_area)
    {
        const Rect from = opening_rect(c);
        Rect       there{};
        if (g_host->work_area(session_, &from, there) && there.w > 0.0f && there.h > 0.0f && there != room)
        {
            const Rect g = where(c, there);
            if (g.w >= f.w - 0.5f && g.h >= f.h - 0.5f && g.x >= there.x - 0.5f && g.y >= there.y - 0.5f &&
                g.x + g.w <= there.x + there.w + 0.5f && g.y + g.h <= there.y + there.h + 0.5f)
                f = g;
        }
    }
    // Whole pixels: the window it goes in has no half ones.
    f.x = floorf(f.x + 0.5f);
    f.y = floorf(f.y + 0.5f);
    f.w = fmaxf(ceilf(f.w), 1.0f);
    f.h = fmaxf(ceilf(f.h), 1.0f);
    // Not yet in a window: what it throws round itself, measured now, so its
    // window is made with the room it needs. Measured only from its window's
    // first frame, the window was shown with the default room and grown the
    // frame after, and the menu twitched as it first opened (an app, 2026-11-24).
    if (!surface_)
    {
        const float d = wanted_pad(c);
        const Rect  box{ d, d, f.w, f.h };
        take_language_mirror(*content);
        content->arrange(c, box);
        paints_past_ = past_box(*content, box, 0);
    }
    const float pad = wanted_pad(c);
    if (f != frame_ || pad != window_pad_)
    {
        frame_      = f;
        window_pad_ = pad;
        // A binding reading the popup's own size was computed before this.
        bump_content_revision();
        want_next_frame();
    }
    if (!surface_ && g_host->open)
    {
        surface_ = g_host->open(*this);
        want_next_frame();
    }
}

bool Popup::step_motion(const Ctx& c)
{
    const double now = c.time;
    const double dt  = moved_at_ < 0.0 ? 0.0 : fmax(0.0, now - moved_at_);
    moved_at_        = now;
    const float ms   = open_ ? enter_ms : exit_ms;
    const float by   = ms > 0.0f ? (float)(dt * 1000.0) / ms : 1.0f;
    shown_ = open_ ? fminf(1.0f, shown_ + by) : fmaxf(0.0f, shown_ - by);
    return open_ ? shown_ < 1.0f : shown_ > 0.0f;
}

// The material2 curves: coming in, the scale eases out (OutQuint) over the
// whole time and the opacity (OutCubic) over its first 150 ms; going, both
// ease out from 1 the other way, so it is quickest to leave at the start
// (1 - OutCubic(t) is the time left, cubed). A plain fade takes the time.
float Popup::motion_alpha() const
{
    const float k = shown_ < 0.0f ? 0.0f : shown_ > 1.0f ? 1.0f : shown_;
    if (!open_)
        return k * k * k;
    const float f = enter_scale != 1.0f && enter_ms > 150.0f ? fminf(1.0f, k * enter_ms / 150.0f) : k;
    const float u = 1.0f - f;
    return 1.0f - u * u * u;
}

float Popup::motion_scale() const
{
    const float k = shown_ < 0.0f ? 0.0f : shown_ > 1.0f ? 1.0f : shown_;
    const float v = open_ ? 1.0f - k : k;
    const float e = open_ ? 1.0f - v * v * v * v * v : v * v * v * v * v;
    return enter_scale + (1.0f - enter_scale) * e;
}

float Popup::shown_for_alpha(float a, bool opening) const
{
    a = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
    if (!opening)
        return cbrtf(a);
    const float f = 1.0f - cbrtf(1.0f - a);
    return enter_scale != 1.0f && enter_ms > 150.0f ? f * 150.0f / enter_ms : f;
}

float Popup::push_motion(const Ctx& c, const Rect& box, bool& pushed_xf, bool& pushed_op) const
{
    pushed_xf = pushed_op = false;
    if (open_ && shown_ >= 1.0f)
        return 1.0f;
    const float a = motion_alpha();
    if (enter_scale != 1.0f && box.w > 0.0f)
    {
        const float s  = motion_scale();
        const float cx = box.x + box.w * 0.5f, cy = box.y + box.h * 0.5f;
        c.dl->push_transform(Mat2D::translate(cx, cy) * Mat2D::scaling(s, s) * Mat2D::translate(-cx, -cy));
        pushed_xf = true;
    }
    c.dl->push_opacity(a);
    pushed_op = true;
    return a;
}

void Popup::finish_going()
{
    going_    = false;
    shown_    = 0.0f;
    moved_at_ = -1.0;
    // The overlay walks a copy of its layers while it paints: this one
    // leaving now does not disturb it.
    overlay::hide(this);
}

void Popup::paint(const Ctx& c)
{
    if (going_)
    {
        if (!content || !mine(c))
            return;
        // Closed, fading out where it was: drawn, and nothing else.
        if (!step_motion(c))
        {
            finish_going();
            return;
        }
        want_next_frame();
        if (scrim.opaque())
        {
            const float    a = motion_alpha();
            const uint32_t k = scrim.u32();
            c.dl->add_rect_filled(c.bounds.tl(), c.bounds.br(), (k & 0x00FFFFFFu) | ((uint32_t)((float)(k >> 24) * a + 0.5f) << 24));
        }
        bool xf = false, op = false;
        push_motion(c, frame_, xf, op);
        content->tick(c);
        content->render(c);
        if (op)
            c.dl->pop_opacity();
        if (xf)
            c.dl->pop_transform();
        return;
    }
    if (!open_ || !content)
        return;

    if (windowed())
    {
        // Its opener's frame dims what it covers, when it does; its own
        // window's frame draws it, from that window's corner.
        if (mine(c))
        {
            // Its window asked for here too, not only in layout(), which the
            // opener's frame runs only when its screen is laid out again: a
            // menu opened by a right click's release changes nothing there,
            // and its window waited for whatever did next (a mouse move, a
            // timer). Where it goes after that is layout()'s to say.
            // ...and again when what it holds turned out to paint further than
            // the room its window was given (paints_past_).
            if (!surface_ || wanted_pad(c) != window_pad_)
                place_window(c);
            if (scrim.opaque())
                c.dl->add_rect_filled(c.bounds.tl(), c.bounds.br(), scrim.u32());
            return;
        }
        if (!surface_ || c.session != surface_)
            return;
        take_language_mirror(*content);
        const Rect box{ window_pad_, window_pad_, frame_.w, frame_.h };
        content->arrange(c, box);
        // What it throws round itself, now that it is laid out: the room its
        // window needs (place_window(), in the opener's next frame).
        const float past = past_box(*content, box, 0);
        if (past != paints_past_)
        {
            paints_past_ = past;
            want_next_frame();
        }
        // Coming in, in its own window: the window is the size it ends at,
        // and it grows inside it -- from under its size only, never past it.
        if (step_motion(c))
            want_next_frame();
        bool xf = false, op = false;
        if (enter_scale <= 1.0f)
            push_motion(c, box, xf, op);
        content->tick(c);
        // No room round it for the shadow its style throws: the host's
        // window casts one (glows_off()).
        const bool glows_were = glows_off();
        if (g_host && !g_host->see_through)
            glows_off() = true;
        content->render(c);
        glows_off() = glows_were;
        if (op)
            c.dl->pop_opacity();
        if (xf)
            c.dl->pop_transform();
        return;
    }

    if (!mine(c))
        return;

    const Rect before = frame_;
    screen_ = c.bounds;
    place_content(c);
    // What reads where it ended up is told in the next frame: this is the first
    // that knew, or it moved.
    if (frame_ != before)
    {
        // A binding that reads the popup's own size -- a dialog's content sized
        // from `height`, which the keyboard coming and going changes -- was
        // computed before this moved it, and nothing else will say so.
        bump_content_revision();
        want_next_frame();
    }

    // Coming in (a Drawer moves itself, and is left alone).
    const bool moves = place != Place::Fill;
    if (moves && step_motion(c))
        want_next_frame();
    if (scrim.opaque())
    {
        // Faded as the popup is, not grown with it.
        const float    a = !moves || shown_ >= 1.0f ? 1.0f : motion_alpha();
        const uint32_t k = scrim.u32();
        c.dl->add_rect_filled(c.bounds.tl(), c.bounds.br(), a >= 1.0f ? k : (k & 0x00FFFFFFu) | ((uint32_t)((float)(k >> 24) * a + 0.5f) << 24));
    }
    bool xf = false, op = false;
    if (moves)
        push_motion(c, frame_, xf, op);

    content->tick(c);     // its own scrolling, and anything animating in it
    content->render(c);
    if (op)
        c.dl->pop_opacity();
    if (xf)
        c.dl->pop_transform();
}

void Popup::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (!open_ || !content || passive)
        return;
    if (windowed())
    {
        mine(c);
        if (!surface_ || c.session != surface_)
            return;
        const float d = window_pad_;
        if (!Rect{ d, d, frame_.w, frame_.h }.contains(p))
            return;
        content->hit_at(c, p, out);
        return;
    }
    if (!mine(c))
        return;
    if (!frame_.contains(p))
        return;
    content->hit_at(c, p, out);
}

bool Popup::blocks(const Ctx& c, Vec2 p) const
{
    // A Window's window is a window, not a layer over the one it came from:
    // what modality it has is the host's to give it.
    if (open_ && modal && !own_window_ && mine(c))
        return true;
    // Its own surface, modal or not: a press on a bare part of it -- its
    // padding, the room beside what it holds -- is the popup's, and
    // went through to the page under it (a button there was clicked through
    // the popup, a mouse over it hovered the page, a wheel scrolled it).
    return covers(c, p);
}

bool Popup::covers(const Ctx& c, Vec2 p) const
{
    // In a window of its own what is under it is another window's to hear.
    // And not a layer that fills the screen and places what it holds itself:
    // a Drawer's is up all the time to hear the edge it is pulled from, and
    // its box is the whole screen -- what it covers is what its own handlers
    // say (taken for a surface, no button on the page could be pressed).
    if (!open_ || !content || passive || place == Place::Fill || windowed() || !mine(c))
        return false;
    // Its right and bottom edges are the first pixels beside it, as any item's
    // (Rect::contains): taken for its own, the row and column of the page along
    // them heard no press and no hover (review 2026-11-15).
    return frame_.contains(p);
}

// The popup's content is a tree of its own, so an editor typed into inside it
// is found from there. A Window's content takes its window's keys even with
// nothing in it focused: that is where Tab starts.
Item* Popup::key_root(const Ctx& c)
{
    if (!open_ || !content || !takes_keys || !mine(c))
        return nullptr;
    return own_window_ || focus::active(*content) ? content : nullptr;
}

const Item* Popup::tree(const void*& surface, const void*& keys, bool& own) const
{
    if (!open_ || !content || !claimed_)
        return nullptr;
    keys    = session_;
    surface = surface_ ? surface_ : session_;
    own     = own_window_ || surface_ != nullptr;
    return content;
}

// A Window's layer is not read here: it is a window of its own, with a tree
// of its own. Every other open one is, modal or not (E's
// answer: a tooltip and a non-modal drawer too). Only with ACCESSIBILITY.
#if DIL_ACCESSIBILITY
const Item* Popup::a11y_tree(bool& is_modal, Vec2& shift, const Item*& opener) const
{
    if (!open_ || !content || own_window_)
        return nullptr;
    is_modal = modal;
    // In a window of its own its content is laid out in that window, from
    // window_pad() in; frame() is where that is in the opener's window.
    shift  = surface_ ? Vec2(frame_.x - content->frame.x, frame_.y - content->frame.y) : Vec2(0.0f, 0.0f);
    opener = origin ? origin : anchor;
    return content;
}
#endif

bool Popup::on_anchor(const Ctx& c, Vec2 p) const
{
    if (!anchor || !anchor->laid_out() || !anchor->frame.contains(anchor->to_local(p)))
        return false;
    // In the window the anchor is drawn in: a popup that has one of its own
    // is pressed in that one's frames.
    const void* surface = nullptr;
    const void* keys    = nullptr;
    bool        own     = false;
    if (overlay::layer_of(top_of(anchor), surface, keys, own) && own && surface != keys)
        return c.session == surface;
    return true;
}

bool Popup::pressed_elsewhere(const Ctx& c, Vec2 p)
{
    if (!open_ || !dismiss_on_press)
        return false;

    // A cascading submenu, pressed on the row it hangs from: it stays up, as
    // a desktop's does -- the row's own click opens it, which it already is.
    // Closed here, that click opened it straight back up, flickering.
    if (cascaded && on_anchor(c, p))
        return false;

    if (windowed())
    {
        mine(c);
        // In its own window: inside it, on nothing that listens -- unless in
        // the see-through room round it, which is beside it. (The host lets a
        // press there through to the window under it; one that arrives
        // anyway is still elsewhere.)
        if (surface_ && c.session == surface_)
        {
            const float d = window_pad_;
            if (Rect{ d, d, frame_.w, frame_.h }.contains(p))
                return false;
            close();
            if (on_dismiss)
                on_dismiss(ctx);
            return false;
        }
        // In another window of the app altogether -- a Window, another
        // popup's that is not one opened from this: elsewhere, and nothing
        // the press lands on there was opened from this one.
        if (c.session != session_)
        {
            if (opened_from(window_popup(c.session), content))
                return false;
            close();
            if (on_dismiss)
                on_dismiss(ctx);
            return false;
        }
        // In the window it was opened from: as below, where frame_ is too.
    }
    else if (!mine(c))
        return false;

    // Inside it, but on nothing that listens -- a dialog's own padding, the
    // gap beside its buttons -- is not elsewhere.
    if (!windowed() && frame_.contains(p))
        return false;

    // On the control this was opened from, the press is the closing and
    // nothing else: without that the control hears a tap with the popup
    // already shut, and opens it straight back up.
    const bool on_anchor = swallow_anchor_press && anchor && anchor->laid_out() &&
                           anchor->frame.contains(anchor->to_local(p));

    close();
    if (on_dismiss)
        on_dismiss(ctx);
    return on_anchor;
}

namespace {

// One Popup per control that has asked for one. A list of pointers, so a
// control's Popup keeps its address while the list grows.
struct Owned
{
    void*  owner = nullptr;
    Popup* popup = nullptr;
};

std::vector<Owned>& owned()
{
    static std::vector<Owned> v;
    return v;
}

// The open popup whose own window's frames run with `session`, if any.
Popup* window_popup(const void* session)
{
    if (!session)
        return nullptr;
    for (const Owned& o : owned())
        if (o.popup->opened() && o.popup->window_session() == session)
            return o.popup;
    return nullptr;
}

const Item* top_of(const Item* it)
{
    while (it && it->parent)
        it = it->parent;
    return it;
}

// Whether `p` was opened from inside `content`, or from inside a popup that
// was, and so on up: a combo box's list in a dialog, a submenu of a menu.
bool opened_from(const Popup* p, const Item* content)
{
    for (int depth = 0; p && content && depth < 16; ++depth)
    {
        const Item* from = p->anchor ? top_of(p->anchor) : nullptr;
        if (!from)
            return false;
        if (from == content)
            return true;
        const Popup* up = nullptr;
        for (const Owned& o : owned())
            if (o.popup->opened() && o.popup->content == from)
                up = o.popup;
        p = up;
    }
    return false;
}

// Whether `it` is `root` or anywhere inside it.
bool inside(const Item* it, const Item* root)
{
    for (; it; it = it->parent)
        if (it == root)
            return true;
    return false;
}

// Closes every open popup anchored inside `content`, as a press outside would
// have: each says it is going (on_dismiss), and its own nested ones follow
// through its close().
void close_nested(const Item* content)
{
    if (!content)
        return;
    // A copy: a close can open or drop nothing here, but a handler might.
    const std::vector<Owned> snapshot = owned();
    for (const Owned& o : snapshot)
    {
        // Still there: an on_dismiss that ran before this one may have let
        // its control go, and the popup with it (popup_drop).
        bool alive = false;
        for (const Owned& now : owned())
            if (now.popup == o.popup)
            {
                alive = true;
                break;
            }
        if (!alive)
            continue;
        Popup* const p = o.popup;
        if (!p->opened() || !p->anchor || !inside(p->anchor, content))
            continue;
        p->close();
        if (p->on_dismiss)
            p->on_dismiss(p->ctx);
    }
}

} // namespace

namespace {

// A popup placed beside an element that is no longer shown -- its page turned
// under it by a timer or a reply, its box hidden -- goes, as a press outside
// would have sent it: it stayed up over nothing (controls audit 2027-01-01f).
// Run from the frame tasks, before the screen is built: nothing is being laid
// out or drawn, so a handler may close or drop what it likes.
void close_orphans()
{
    bool any = false;
    for (const Owned& o : owned())
        if (o.popup->opened() && o.popup->anchor && !o.popup->anchor->effective_visible())
        {
            any = true;
            break;
        }
    if (!any)
        return;
    const std::vector<Owned> snapshot = owned();
    for (const Owned& o : snapshot)
    {
        bool alive = false;
        for (const Owned& now : owned())
            if (now.popup == o.popup)
            {
                alive = true;
                break;
            }
        if (!alive)
            continue;
        Popup* const p = o.popup;
        if (!p->opened() || !p->anchor || p->anchor->effective_visible())
            continue;
        p->close();
        if (p->on_dismiss)
            p->on_dismiss(p->ctx);
    }
}

} // namespace

Popup& popup_for(void* owner)
{
    for (const Owned& o : owned())
        if (o.owner == owner)
            return *o.popup;
    Owned made;
    made.owner = owner;
    made.popup = new Popup();
    owned().push_back(made);
    return *made.popup;
}

void popup_drop(void* owner)
{
    std::vector<Owned>& v = owned();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].owner == owner)
        {
            delete v[i].popup;
            v.erase(v.begin() + (long)i);
            return;
        }
}

bool popup_any_open()
{
    for (const Owned& o : owned())
        if (o.popup->opened())
            return true;
    return false;
}

Rect popup_top_frame()
{
    Popup* top   = nullptr;
    int    index = -1;
    for (const Owned& o : owned())
        if (o.popup->opened())
        {
            const int i = overlay::stack_index(o.popup);
            if (!top || i > index)
            {
                top   = o.popup;
                index = i;
            }
        }
    return top ? top->frame() : Rect{};
}

namespace {

// `c` null: every one, whichever window its keys arrive in.
bool close_top(const Ctx* c)
{
    // Top down as they are stacked on screen -- the order they were opened
    // in -- not the order the controls asked for their popups: a menu made
    // at start-up and opened over a dialog made later is the one on top.
    std::vector<std::pair<int, Popup*>> open;
    for (const Owned& o : owned())
        if (o.popup->opened())
            open.emplace_back(overlay::stack_index(o.popup), o.popup);
    std::stable_sort(open.begin(), open.end(),
                     [](const std::pair<int, Popup*>& a, const std::pair<int, Popup*>& b) {
                         return a.first > b.first;
                     });

    for (const std::pair<int, Popup*>& entry : open)
        {
            Popup* p = entry.second;
            if (c)
            {
                // Another window's: its keys do not arrive here. And a
                // Window shown as a window of its own is closed by its close
                // button, never by Escape.
                const void* surface = nullptr;
                const void* keys    = nullptr;
                bool        own     = false;
                if (p->tree(surface, keys, own) && keys != (const void*)c->session)
                    continue;
                if (own && surface == keys)
                    continue;
            }
            // One that does not close on Escape still takes the key when it is
            // modal: what is under it hears nothing while it is up, the back
            // key included. One that is neither is walked past rather
            // than ending the search -- a shut drawer's edge strip is "open"
            // as a layer, and must not hide an open popup beneath it from Back.
            if (!p->close_on_escape)
            {
                if (p->on_back)
                {
                    p->on_back(p->ctx);
                    return true;
                }
                if (p->modal)
                    return true;
                continue;
            }
            p->close();
            if (p->on_dismiss)
                p->on_dismiss(p->ctx);
            return true;
        }
    return false;
}

} // namespace

bool popup_close_top()
{
    return close_top(nullptr);
}

bool popup_close_top(const Ctx& c)
{
    return close_top(&c);
}

bool popup_close_holding(const Item* item)
{
    const Item* top = top_of(item);
    if (!top)
        return false;
    for (const Owned& o : owned())
    {
        Popup* p = o.popup;
        if (!p->opened() || p->content != top)
            continue;
        p->close();
        if (p->on_dismiss)
            p->on_dismiss(p->ctx);
        return true;
    }
    return false;
}

namespace {

// The open popup whose content is `top` (a popup's root), if any.
Popup* open_popup_of(const Item* top)
{
    if (!top)
        return nullptr;
    for (const Owned& o : owned())
        if (o.popup->opened() && o.popup->content == top)
            return o.popup;
    return nullptr;
}

} // namespace

bool popup_close_chain(const Item* item)
{
    Popup* p = open_popup_of(top_of(item));
    if (!p)
        return false;
    // Up the cascade to the popup it began with: closing that one closes
    // every one opened from inside it (close_nested), each saying so.
    for (int depth = 0; p->cascaded && p->anchor && depth < 16; ++depth)
    {
        Popup* up = open_popup_of(top_of(p->anchor));
        if (!up)
            break;
        p = up;
    }
    p->close();
    if (p->on_dismiss)
        p->on_dismiss(p->ctx);
    return true;
}

void popup_close_cascades_in(const Item* root)
{
    if (!root)
        return;
    // A copy: an on_dismiss may let its control go, and its popup with it.
    const std::vector<Owned> snapshot = owned();
    for (const Owned& o : snapshot)
    {
        bool alive = false;
        for (const Owned& now : owned())
            alive = alive || now.popup == o.popup;
        Popup* const p = o.popup;
        if (!alive || !p->opened() || !p->cascaded || !p->anchor || !inside(p->anchor, root))
            continue;
        p->close();
        if (p->on_dismiss)
            p->on_dismiss(p->ctx);
    }
}

bool popup_cascade_open_in(const Item* root)
{
    if (!root)
        return false;
    for (const Owned& o : owned())
        if (o.popup->opened() && o.popup->cascaded && o.popup->anchor && inside(o.popup->anchor, root))
            return true;
    return false;
}

void popup_refocus_opener(const Popup& p)
{
    if (!p.cascaded || !p.anchor)
        return;
    // Still up: a pick closed the chain from its first popup, which is
    // already shut when its submenus are told -- nothing to hand back to.
    if (Popup* up = open_popup_of(top_of(p.anchor)); up && up->content)
        up->content->force_active_focus();
}

#if defined(_WIN32)
extern "C" __declspec(dllimport) int __stdcall SystemParametersInfoW(unsigned int, unsigned int, void*, unsigned int);
#endif

int menu_show_delay_ms()
{
#if defined(_WIN32)
    // SPI_GETMENUSHOWDELAY: the user's "MenuShowDelay", 400 ms unless set.
    unsigned long ms = 0;
    if (SystemParametersInfoW(0x006A, 0, &ms, 0))
        return ms > 5000 ? 5000 : (int)ms;
#endif
    return 400;
}

const void* popup_owner_of_window(const void* session, bool* found)
{
    if (found)
        *found = false;
    if (!session)
        return nullptr;
    for (const Owned& o : owned())
        if (o.popup->surface_ == session || o.popup->was_surface_ == session)
        {
            if (found)
                *found = true;
            return o.popup->session_;
        }
    return nullptr;
}

void popup_dismiss_windows()
{
    const std::vector<Owned> snapshot = owned();
    for (const Owned& o : snapshot)
    {
        bool alive = false;
        for (const Owned& now : owned())
            alive = alive || now.popup == o.popup;
        Popup* const p = o.popup;
        if (!alive || !p->opened() || !p->window_session() || !p->dismiss_on_press || !p->menu_like)
            continue;
        p->close();
        if (p->on_dismiss)
            p->on_dismiss(p->ctx);
    }
}

} // namespace dil
