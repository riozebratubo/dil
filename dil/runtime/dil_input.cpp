// DIL device runtime: the input queue, and routing it through the tree.
//
// See dil_input.h for the model. Linked by every screen: every build() routes.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_screen.h"

#include <algorithm>
#include <math.h>
#include <string.h>

namespace dil {

namespace input {

// What a Session actually holds: see dil_input.h for why this exists and
// when a host needs more than the implicit one. Pointer grabs, hovering and
// focus stay out of it -- hit testing already scopes them to whichever root
// a call names, so two Sessions sharing them costs nothing incorrect.
class Session
{
public:
    std::vector<InputEvent> queue_, frame_;
    std::vector<KeyResult>  key_results_;
    uint32_t                key_serial_ = 0;
    bool                    key_focus_  = false;

    // The modifier keys held as of the last key event, which a pointer event
    // does not carry: a Shift-click or a Ctrl-click reads them from here.
    int                     modifiers_  = 0;

    // Where a hovering pointer was last seen in this session's frames, so a
    // handler attached or laid out after the fact is not left thinking it is
    // hovered. Per session: each window has a pointer of its own to hover.
    Vec2 hover_at_{ -1.0e9f, -1.0e9f };
    bool hover_in_ = false;
    // The pointer's shape as the last hover pass found it (cursor_shape()).
    int  cursor_ = 0;
    // The tree this frame's hover pass was routed in, until the frame ends
    // (hover_follows()); null when there was none.
    Item* hover_root_ = nullptr;
};

Session& default_session()
{
    static Session s;
    return s;
}

Session* new_session() { return new Session(); }
void     delete_session(Session* s) { delete s; }

namespace {
Session& resolve(Session* s) { return s ? *s : default_session(); }
Session& resolve(const Ctx& c) { return resolve(c.session); }
} // namespace

bool mouse_at(const Ctx& c, Vec2& at)
{
    const Session& s = resolve(c);
    if (!s.hover_in_)
        return false;
    at = s.hover_at_;
    return true;
}

} // namespace input

namespace {

constexpr int kMaxPoints = 10;

// The points down right now. A slot whose id is -1 is free.
EventPoint g_points[kMaxPoints];

// Scratch for hit testing, kept to avoid an allocation per press.
std::vector<PointerHandler*> g_hits;

// Every attached handler that asked to hear a hovering pointer. They are told
// where it is whether or not it is over them, so one that was hovered hears
// that it no longer is.
//
// Constructed on first use: a component the app holds as a global attaches its
// handlers before this file's initialisers have run, and a plain vector here
// would be emptied out from under them.
std::vector<PointerHandler*>& hoverers()
{
    static std::vector<PointerHandler*> v;
    return v;
}

// The root a handler's item sits under, for telling a hovering pointer's
// listeners apart when two component trees are both live (dil_input.h's
// Session): a listener under the other root is skipped rather than told
// "not hovered", which it may not be.
Item* top_of(Item* it)
{
    while (it && it->parent)
        it = it->parent;
    return it;
}

// Whether `outer` is `inner` or holds it, however deep.
bool holds(const Item* outer, const Item* inner)
{
    for (const Item* it = inner; it; it = it->parent)
        if (it == outer)
            return true;
    return false;
}

// Whether any handler holding `p` sits under `root` -- what a root-scoped
// input::reset() cancels, and what a general one (root null) always matches.
bool point_under(const EventPoint& p, Item* root)
{
    if (!root)
        return true;
    if (p.exclusive)
        return top_of(p.exclusive->parent) == root;
    for (int i = 0; i < p.passive_count; ++i)
        if (top_of(p.passive[i]->parent) == root)
            return true;
    return false;
}

EventPoint* find_point(int32_t id)
{
    for (EventPoint& p : g_points)
        if (p.id == id)
            return &p;
    return nullptr;
}

void forget(EventPoint& p)
{
    p = EventPoint{};
}

// How the velocity is worked out, following Android's VelocityTracker: a
// least-squares polynomial through the samples inside a horizon, and its slope
// where the finger last was -- so a finger that speeds up into the lift is
// thrown with the speed it lifted at, not the average over the window.
constexpr double kHorizon = 0.1;    // seconds of history the fit sees
constexpr double kStopped = 0.04;   // a gap this long starts the window over

// Fits x(u) = c0 + c1 u + ... through `n` points by least squares and returns
// c1, the slope at u = 0. `u` is the time before the newest sample divided by
// the window, which keeps the normal equations well conditioned; the caller
// turns that back into pixels a second. False when the points say nothing --
// all at one instant, or too few to fit the degree asked for.
bool fit_slope(const double* u, const double* x, int n, int degree, double& out)
{
    // The moments of u, and of u against x: the normal equations' two sides.
    double m[5] = { 0, 0, 0, 0, 0 };
    double b[3] = { 0, 0, 0 };
    for (int i = 0; i < n; ++i)
    {
        double p = 1.0;
        for (int j = 0; j <= 2 * degree; ++j)
        {
            m[j] += p;
            p *= u[i];
        }
        p = 1.0;
        for (int j = 0; j <= degree; ++j)
        {
            b[j] += p * x[i];
            p *= u[i];
        }
    }

    if (degree <= 1)
    {
        const double det = m[0] * m[2] - m[1] * m[1];
        if (det > -1e-12 && det < 1e-12)
            return false;
        out = (m[0] * b[1] - m[1] * b[0]) / det;
        return true;
    }

    // Symmetric, so the matrix is the moments read off the anti-diagonals.
    const double a00 = m[0], a01 = m[1], a02 = m[2];
    const double a11 = m[2], a12 = m[3], a22 = m[4];

    const double det = a00 * (a11 * a22 - a12 * a12) -
                       a01 * (a01 * a22 - a12 * a02) +
                       a02 * (a01 * a12 - a11 * a02);
    if (det > -1e-12 && det < 1e-12)
        return false;

    // Cramer's rule for the middle unknown: the second column swapped for b.
    const double d1 = a00 * (b[1] * a22 - a12 * b[2]) -
                      b[0] * (a01 * a22 - a12 * a02) +
                      a02 * (a01 * b[2] - b[1] * a02);
    out = d1 / det;
    return true;
}

void add_sample(EventPoint& p)
{
    // A finger that stopped for this long is a fresh gesture as far as the
    // speed goes: what it did before the pause is not what it was thrown at.
    if (p.sample_count > 0)
    {
        const int    last = (p.sample_next - 1 + EventPoint::kSamples) % EventPoint::kSamples;
        const double gap  = p.time - p.samples[last].t;
        if (gap >= kStopped)
        {
            p.sample_count = 0;
            p.sample_next  = 0;
            p.velocity     = Vec2(0.0f, 0.0f);
        }
    }

    EventPoint::Sample& s = p.samples[p.sample_next];
    s.x = p.pos.x;
    s.y = p.pos.y;
    s.t = p.time;
    p.sample_next = (p.sample_next + 1) % EventPoint::kSamples;
    if (p.sample_count < EventPoint::kSamples)
        ++p.sample_count;

    // Newest first, back to the edge of the horizon.
    double u[EventPoint::kSamples];
    double xs[EventPoint::kSamples];
    double ys[EventPoint::kSamples];
    int    n = 0;
    for (int back = 0; back < p.sample_count; ++back)
    {
        const EventPoint::Sample& old =
            p.samples[(p.sample_next - 1 - back + 2 * EventPoint::kSamples) % EventPoint::kSamples];
        const double age = p.time - old.t;
        if (age > kHorizon)
            break;
        u[n]  = -age;
        xs[n] = old.x;
        ys[n] = old.y;
        ++n;
    }

    p.velocity = Vec2(0.0f, 0.0f);
    if (n < 2)
        return;

    // The window as it actually is, so the fit runs over -1..0.
    const double span = -u[n - 1];
    if (span <= 0.0)
        return;
    for (int i = 0; i < n; ++i)
        u[i] /= span;

    const int degree = n - 1 < 2 ? n - 1 : 2;

    double vx = 0.0, vy = 0.0;
    const bool got_x = fit_slope(u, xs, n, degree, vx);
    const bool got_y = fit_slope(u, ys, n, degree, vy);
    if (!got_x && !got_y)
        return;

    // The slope may not point against the way the finger last went. A hand
    // that brakes hard to a stop -- a quick pull ending at the reach of the
    // arm -- puts a quadratic through points that bends back past the last
    // one, and its slope there points the other way: a pull down read as a
    // throw up at 500-1700 px/s. Pulled out past the top of a list, that is an
    // inward throw, which carries on into the content: the list ricocheted off
    // its top and scrolled down (an app's profiles, 2026-11-02); mid-list
    // the content was thrown back the way it came. "Last went" is from the
    // newest sample back to the first one more than a pixel away: a lift a
    // hair off the last move (a rounding, a touch screen's jitter) is no way.
    // A finger that went nowhere in the window has no speed at all.
    const auto last_way = [&](const double* v) {
        for (int i = 1; i < n; ++i)
            if (v[0] - v[i] > 1.0 || v[i] - v[0] > 1.0)
                return v[0] - v[i];
        return 0.0;
    };
    if (vx * last_way(xs) <= 0.0)
        vx = 0.0;
    if (vy * last_way(ys) <= 0.0)
        vy = 0.0;

    p.velocity = Vec2(got_x ? (float)(vx / span) : 0.0f,
                      got_y ? (float)(vy / span) : 0.0f);
}

using Hook = void (PointerHandler::*)(const Ctx&, EventPoint&);

// Every handler holding the point, passive ones first.
// A snapshot, because a handler may grab or let go while it is being told.
void deliver(const Ctx& c, EventPoint& p, Hook hook)
{
    PointerHandler* list[EventPoint::kMaxPassive + 1];
    int n = 0;
    for (int i = 0; i < p.passive_count; ++i)
        list[n++] = p.passive[i];
    if (p.exclusive)
        list[n++] = p.exclusive;
    for (int i = 0; i < n; ++i)
        if (p.grabbed_by(list[i]))
            (list[i]->*hook)(c, p);
}

bool hears(const PointerHandler& h, const InputEvent& e)
{
    if (!h.enabled || (h.devices & (uint8_t)e.device) == 0)
        return false;
    return e.device != PointerDevice::Mouse || (h.buttons & e.button) != 0;
}

void cancel_point(const Ctx& c, EventPoint& p)
{
    deliver(c, p, &PointerHandler::handle_cancel);
    forget(p);
}

// A handler whose item was disabled while it holds a point lets go of it, as
// The grab is taken from an item that stops being enabled (see
// setEffectiveEnableRecur -> removeGrabber): its press is cancelled, not left
// to run on. A DelayButton disabled under the finger went on filling and said
// `activated`, and any button's release still clicked.
void drop_disabled(const Ctx& c, EventPoint& p)
{
    PointerHandler* list[EventPoint::kMaxPassive + 1];
    int n = 0;
    for (int i = 0; i < p.passive_count; ++i)
        list[n++] = p.passive[i];
    if (p.exclusive)
        list[n++] = p.exclusive;
    for (int i = 0; i < n; ++i)
    {
        PointerHandler* const h = list[i];
        // ...and from one that stops being visible (setEffectiveVisibleRecur
        // does the same): a button hidden under the finger kept `pressed`,
        // and letting go over where it had been still clicked it (review
        // 2026-11-15).
        if (!p.grabbed_by(h) ||
            (h->enabled && (!h->parent || (h->parent->effective_enabled() && h->parent->effective_visible()))))
            continue;
        h->handle_cancel(c, p);
        h->ungrab(p);
    }
}

const Item* g_last_press_root = nullptr;   // input::last_press_root()

void hover(const Ctx& c, Item& root, const InputEvent& e);

// A mouse is where its last event of any kind put it: the hovering position
// used to be moved by hover events only, so a button held down left it where
// the press began -- an area dragged out of was told it was hovered again a
// frame later (exited, entered, exited... and containsMouse true with the
// pointer elsewhere), and after the release whatever was under the place the
// drag started lit up until the mouse moved.
void mouse_is_at(const Ctx& c, const InputEvent& e)
{
    if (e.device != PointerDevice::Mouse)
        return;
    input::Session& s = input::resolve(c);
    s.hover_at_ = Vec2(e.x, e.y);
    s.hover_in_ = true;
}

// Whether a mouse button is down and something has taken it for itself: no
// one else is hovered meanwhile (no hover is delivered while a point has an
// exclusive grabber; the one holding it says for itself whether the pointer
// is inside).
bool mouse_taken()
{
    for (const EventPoint& p : g_points)
        if (p.id >= 0 && p.device == PointerDevice::Mouse && p.exclusive)
            return true;
    return false;
}
bool (*g_press_filter)(const Item&, float, float) = nullptr;   // input::set_press_filter()

void press(const Ctx& c, Item& root, const InputEvent& e)
{
    g_last_press_root = &root;
    if (g_press_filter && g_press_filter(root, e.x, e.y))
        return;
    mouse_is_at(c, e);
    // A point that is still down was never released: it is over.
    if (EventPoint* stale = find_point(e.id))
        cancel_point(c, *stale);

    EventPoint* p = find_point(-1);
    if (!p)
        return;   // more fingers than anything listens to

    p->id          = e.id;
    p->device      = e.device;
    p->button      = e.button;
    p->pos         = Vec2(e.x, e.y);
    p->last_pos    = p->pos;
    p->press_pos   = p->pos;
    p->pressure    = e.pressure;
    p->time        = e.time;
    p->press_time  = e.time;
    p->press_frame = c.time;
    p->root        = &root;
    add_sample(*p);

    // What is drawn above everything hears the press first; a press it does
    // not take closes what it has open. Whether the tree beneath hears it at
    // all is decided before that, so the press that closes a modal popup is
    // not then delivered to what was under it.
    g_hits.clear();
    const bool blocked = overlay::blocks(c, p->pos);
    bool       spent   = false;
    int top_layer = -1;
    if (overlay::hit(c, p->pos, g_hits, top_layer) == 0)
        spent = overlay::pressed_elsewhere(c, p->pos);
    else if (overlay::pressed_elsewhere_above(c, p->pos, top_layer))
    {
        // A layer above the one hit closed, and the press was its closing
        // and nothing else (on the control it hung from): no one hears it.
        spent = true;
        g_hits.clear();
    }
    if (!blocked && !spent)
        root.hit_at(c, p->pos, g_hits);

    // Top down, an item's handlers together. Once an item has taken the press,
    // only filters beneath it still hear it.
    bool taken = false;
    for (size_t i = 0; i < g_hits.size(); ++i)
    {
        PointerHandler* const h = g_hits[i];
        const bool last_of_item = i + 1 == g_hits.size() || g_hits[i + 1]->parent != h->parent;
        if (hears(*h, e) && (!taken || h->filters || (p->covered && h->kind == PointerHandler::Kind::Pinch)))
            h->handle_press(c, *p);
        if (last_of_item && (p->accepted || p->exclusive))
            taken = true;
    }

    if (!p->exclusive && p->passive_count == 0)
        forget(*p);
}

void move_or_release(const Ctx& c, Item& root, const InputEvent& e, bool release)
{
    mouse_is_at(c, e);
    EventPoint* p = find_point(e.id);
    // A mouse moving with a button down that nothing took for itself still
    // hovers what it passes over.
    if (!release && e.device == PointerDevice::Mouse && (!p || !p->exclusive))
    {
        InputEvent over = e;
        over.kind = InputKind::Hover;
        hover(c, root, over);
        p = find_point(e.id);   // a handler told so may have ended the point
    }
    if (!p)
        return;   // its press was not ours, or nothing wanted it

    p->last_pos = p->pos;
    p->pos      = Vec2(e.x, e.y);
    p->pressure = e.pressure;
    p->time     = e.time;
    add_sample(*p);

    if (!release)
    {
        deliver(c, *p, &PointerHandler::handle_move);
        return;
    }
    deliver(c, *p, &PointerHandler::handle_release);
    forget(*p);
}

// What a pointer hovering at `at` is over: the handlers under it from the top
// down, until one that keeps the hover to itself (a MouseArea with
// hoverEnabled, so every control) -- past it only its own item's and those of
// the items holding it. A card under a button that is drawn over it but is
// not inside it does not light up with the button, where the area
// on top accepts the hover event.
void hovered_at(const Ctx& c, Item& root, Vec2 at, bool leaving, std::vector<PointerHandler*>& over)
{
    // What is drawn above the tree is over it for a hovering pointer too: a
    // menu's rows, not the buttons beneath it.
    g_hits.clear();
    if (!leaving && overlay::hit(c, at, g_hits) == 0 && !overlay::blocks(c, at))
        root.hit_at(c, at, g_hits);

    const Item* blocker = nullptr;
    for (PointerHandler* h : g_hits)
    {
        if (!h->wants_hover || !h->enabled)
            continue;
        if (blocker && !holds(h->parent, blocker))
            continue;
        over.push_back(h);
        if (!blocker && h->blocks_hover())
            blocker = h->parent;
    }
}

void hover(const Ctx& c, Item& root, const InputEvent& e)
{
    const bool   leaving = e.kind == InputKind::Leave;
    const Vec2 at(e.x, e.y);

    input::Session& s = input::resolve(c);
    s.hover_at_   = at;
    s.hover_in_   = !leaving;
    s.hover_root_ = leaving ? nullptr : &root;

    std::vector<PointerHandler*> over;
    hovered_at(c, root, at, leaving, over);

    // The shape: the topmost handler under the pointer that names one, as
    // The window's cursor item. One that names none lets those beneath show
    // theirs, hover-enabled or not. g_hits is top down, as hovered_at left it.
    s.cursor_ = 0;
    if (!leaving)
        for (const PointerHandler* h : g_hits)
        {
            const int shape = h->enabled ? h->cursor_at(c, at) : -1;
            if (shape >= 0)
            {
                s.cursor_ = shape;
                break;
            }
        }

    // A copy: a handler told it is hovered may do anything, this list included.
    // Those the pointer has left hear so first, in the order they were hovered
    // in (top down), and only then those it is over, top down too: the order,
    // and the one `onExited: { hovered = -1 }` beside `onEntered: { hovered =
    // index }` needs -- told in the order they were made, a row entered before
    // the one above it was left ended with nothing hovered.
    for (size_t i = 0; i < over.size(); ++i)
        over[i]->hover_mark_ = true;
    std::vector<PointerHandler*> listeners;
    for (PointerHandler* h : hoverers())
        if (!h->hover_mark_ && h->hover_rank_ >= 0)
            listeners.push_back(h);
    std::stable_sort(listeners.begin(), listeners.end(),
                     [](const PointerHandler* a, const PointerHandler* b) { return a->hover_rank_ < b->hover_rank_; });
    const size_t left = listeners.size();
    listeners.insert(listeners.end(), over.begin(), over.end());
    for (PointerHandler* h : hoverers())
        if (!h->hover_mark_ && h->hover_rank_ < 0)
            listeners.push_back(h);
    for (size_t i = 0; i < listeners.size(); ++i)
        listeners[i]->hover_rank_ = i >= left && i < left + over.size() ? (int)(i - left) : -1;
    for (size_t i = 0; i < over.size(); ++i)
        over[i]->hover_mark_ = false;

    for (size_t i = 0; i < listeners.size(); ++i)
    {
        PointerHandler* const h = listeners[i];
        // Not in this frame: another live tree's (dil_input.h's Session), or
        // another window's, hover pass says whether it is hovered.
        if (!overlay::in_frame(c, root, h->parent, false))
            continue;

        // In the handler's own coordinates, so a MouseArea inside a turned
        // item reports a mouseX that means something there.
        const Vec2 local = h->parent ? h->parent->to_local(at) : at;
        const bool inside = i >= left && i < left + over.size() && h->enabled;
        h->hover_told_    = inside;
        h->handle_hover(c, local, inside);
    }
}

void wheel(const Ctx& c, Item& root, const InputEvent& e)
{
    const Vec2 at(e.x, e.y);
    // What is drawn above the tree takes the wheel too: a menu's list
    // scrolls, not the page beneath it, and a modal popup keeps the wheel
    // from what it covers.
    g_hits.clear();
    if (overlay::hit(c, at, g_hits) == 0 && !overlay::blocks(c, at))
        root.hit_at(c, at, g_hits);
    // An item's own filtering handler -- a Flickable's scrolling -- hears the
    // wheel after the item's other handlers: a WheelHandler written
    // inside a Flickable sits on its content item, beneath it, and takes the
    // wheel first. Heard in list order, the Flickable scrolled until it hit an
    // end before a zoom-on-wheel handler saw a single notch.
    for (size_t i = 0; i < g_hits.size();)
    {
        size_t end = i + 1;
        while (end < g_hits.size() && g_hits[end]->parent == g_hits[i]->parent)
            ++end;
        for (int filters = 0; filters < 2; ++filters)
            for (size_t k = i; k < end; ++k)
            {
                PointerHandler* const h = g_hits[k];
                if (h->filters == (filters == 1) && h->enabled && h->handle_wheel(c, e))
                    return;
            }
        i = end;
    }
}

} // namespace

//-----------------------------------------------------------------------------
// The host's side
//-----------------------------------------------------------------------------

namespace input {

void push(const InputEvent& e, Session* session)
{
    resolve(session).queue_.push_back(e);
}

void press(int id, float x, float y, double time, PointerDevice device, uint8_t button,
           float pressure, Session* session)
{
    InputEvent e;
    e.kind     = InputKind::Press;
    e.device   = device;
    e.button   = button;
    e.id       = id;
    e.x        = x;
    e.y        = y;
    e.pressure = pressure;
    e.time     = time;
    push(e, session);
}

void move(int id, float x, float y, double time, PointerDevice device, float pressure,
          Session* session)
{
    InputEvent e;
    e.kind     = InputKind::Move;
    e.device   = device;
    e.id       = id;
    e.x        = x;
    e.y        = y;
    e.pressure = pressure;
    e.time     = time;
    push(e, session);
}

void release(int id, float x, float y, double time, PointerDevice device, uint8_t button,
             Session* session)
{
    InputEvent e;
    e.kind   = InputKind::Release;
    e.device = device;
    e.button = button;
    e.id     = id;
    e.x      = x;
    e.y      = y;
    e.time   = time;
    push(e, session);
}

void cancel(double time, Session* session)
{
    InputEvent e;
    e.kind = InputKind::Cancel;
    e.time = time;
    push(e, session);
}

void hover(float x, float y, double time, PointerDevice device, Session* session)
{
    InputEvent e;
    e.kind   = InputKind::Hover;
    e.device = device;
    e.x      = x;
    e.y      = y;
    e.time   = time;
    push(e, session);
}

void leave(double time, Session* session)
{
    InputEvent e;
    e.kind = InputKind::Leave;
    e.x    = -1.0e9f;
    e.y    = -1.0e9f;
    e.time = time;
    push(e, session);
}

namespace {
void (*g_adjust_handler)(const Ctx&, Item&, const InputEvent&) = nullptr;
} // namespace

void adjust(const void* target, int dir, double time, Session* session)
{
    InputEvent e;
    e.kind   = InputKind::Adjust;
    e.key    = dir > 0 ? 1 : dir < 0 ? -1 : 0;
    e.target = target;
    e.time   = time;
    push(e, session);
}

void set_adjust_handler(void (*handler)(const Ctx& c, Item& root, const InputEvent& e))
{
    g_adjust_handler = handler;
}

namespace {
int g_app_modifiers  = 0;    // the last word any session had
int g_drag_modifiers = -1;   // a drag from outside: its drop target's word
} // namespace

uint32_t key(bool down, int code, int modifiers, const char* text, bool auto_repeat, double time,
             Session* session)
{
    InputEvent e;
    e.kind        = down ? InputKind::KeyPress : InputKind::KeyRelease;
    e.device      = PointerDevice::Touch;
    e.key         = code;
    e.modifiers   = modifiers;
    e.auto_repeat = auto_repeat;
    e.time        = time;
    if (text)
    {
        size_t n = strlen(text);
        if (n > sizeof(e.text) - 1)
            n = sizeof(e.text) - 1;
        memcpy(e.text, text, n);
        e.text[n] = 0;
    }
    e.serial = ++resolve(session).key_serial_;

    // A modifier's own press counts itself; its release no longer does.
    int held = modifiers;
    int bit  = 0;
    switch (code)
    {
    case keys::Key_Shift:   bit = keys::ShiftModifier;   break;
    case keys::Key_Control: bit = keys::ControlModifier; break;
    case keys::Key_Alt:     bit = keys::AltModifier;     break;
    case keys::Key_Meta:    bit = keys::MetaModifier;    break;
    default: break;
    }
    if (bit)
        held = down ? (held | bit) : (held & ~bit);
    resolve(session).modifiers_ = held & ~keys::KeypadModifier;
    g_app_modifiers             = held & ~keys::KeypadModifier;

    push(e, session);
    return e.serial;
}

int held_modifiers(Session* session)
{
    return resolve(session).modifiers_;
}

int held_modifiers_app()
{
    return g_drag_modifiers >= 0 ? g_drag_modifiers : g_app_modifiers;
}

void set_drag_modifiers(int modifiers)
{
    g_drag_modifiers = modifiers < 0 ? -1 : (modifiers & ~keys::KeypadModifier);
}

int cursor_shape(Session* session)
{
    return resolve(session).cursor_;
}

void set_held_modifiers(int modifiers, Session* session)
{
    resolve(session).modifiers_ = modifiers & ~keys::KeypadModifier;
    g_app_modifiers             = modifiers & ~keys::KeypadModifier;
}

void wheel(float x, float y, float dx, float dy, double time, Session* session)
{
    InputEvent e;
    e.kind    = InputKind::Wheel;
    e.device  = PointerDevice::Mouse;
    e.x       = x;
    e.y       = y;
    e.wheel_x = dx;
    e.wheel_y = dy;
    e.time    = time;
    // The keys held as it turned: a WheelHandler's acceptedModifiers reads them.
    e.modifiers = resolve(session).modifiers_;
    push(e, session);
}

void reset(Item* root, Session* session)
{
    resolve(session).queue_.clear();
    const Ctx none{};
    for (EventPoint& p : g_points)
        if (p.id >= 0 && point_under(p, root))
            cancel_point(none, p);

    const std::vector<PointerHandler*> listeners = hoverers();
    for (PointerHandler* h : listeners)
        if (!root || top_of(h->parent) == root)
        {
            h->hover_told_ = false;
            h->handle_hover(none, Vec2(-1.0e9f, -1.0e9f), false);
        }

    resolve(session).hover_root_ = nullptr;
    if (!root)
        resolve(session).hover_in_ = false;
}

void begin_frame(Ctx& c)
{
    Session& s = resolve(c);
    s.key_results_.clear();
    s.frame_.swap(s.queue_);
    s.queue_.clear();
    c.events      = s.frame_.empty() ? nullptr : s.frame_.data();
    c.event_count = (int)s.frame_.size();
}

void end_frame(Session* session)
{
    resolve(session).frame_.clear();
}

const std::vector<KeyResult>& key_results(Session* session)
{
    return resolve(session).key_results_;
}

bool wants_keys(Session* session)
{
    return resolve(session).key_focus_;
}

void note_key(const InputEvent& e, bool accepted, Session* session)
{
    resolve(session).key_results_.push_back({ e.serial, e.key, e.kind == InputKind::KeyPress, accepted });
}

} // namespace input

//-----------------------------------------------------------------------------
// Routing
//-----------------------------------------------------------------------------

float drag_threshold(const Ctx& c)
{
    return platform::drag_threshold() * c.scale;
}

bool EventPoint::grabbed_by(const PointerHandler* h) const
{
    if (exclusive == h)
        return true;
    for (int i = 0; i < passive_count; ++i)
        if (passive[i] == h)
            return true;
    return false;
}

float EventPoint::distance_from_press() const
{
    const float dx = pos.x - press_pos.x, dy = pos.y - press_pos.y;
    return sqrtf(dx * dx + dy * dy);
}

EventPoint* point_by_id(int32_t id)
{
    return id >= 0 ? find_point(id) : nullptr;
}

int points_down(EventPoint** out, int max)
{
    int n = 0;
    for (EventPoint& p : g_points)
        if (p.id >= 0 && n < max)
            out[n++] = &p;
    return n;
}

namespace {
int g_pointer_dispatch = 0;
struct PointerDispatch
{
    PointerDispatch() { ++g_pointer_dispatch; }
    ~PointerDispatch() { --g_pointer_dispatch; }
};
} // namespace

bool input::in_pointer_dispatch() { return g_pointer_dispatch > 0; }

void route_input(const Ctx& c, Item& root)
{
    struct InputTimer
    {
        double t0 = phase_clock_ms();
        ~InputTimer() { phase_add_input(phase_clock_ms() - t0); }
    } const input_timer;
    bool hovered_this_frame = false;
    input::resolve(c).hover_root_ = nullptr;
    for (int i = 0; i < c.event_count; ++i)
    {
        const InputEvent& e = c.events[i];
        hovered_this_frame = hovered_this_frame ||
                             e.kind == InputKind::Hover || e.kind == InputKind::Leave;
        switch (e.kind)
        {
        case InputKind::Press:
        {
            app::set_keyboard_navigation(false);
            const PointerDispatch routing;
            press(c, root, e);
            break;
        }
        case InputKind::Move:
        {
            const PointerDispatch routing;
            move_or_release(c, root, e, false);
            break;
        }
        case InputKind::Release:
        {
            const PointerDispatch routing;
            move_or_release(c, root, e, true);
            break;
        }
        case InputKind::Wheel:   wheel(c, root, e); break;
        case InputKind::Hover:
        case InputKind::Leave:   hover(c, root, e); break;
        case InputKind::KeyPress:
            app::set_keyboard_navigation(true);
            focus::deliver(c, root, e);
            break;
        case InputKind::KeyRelease: focus::deliver(c, root, e); break;
        case InputKind::Adjust:
            if (input::g_adjust_handler)
                input::g_adjust_handler(c, root, e);
            break;
        case InputKind::Cancel:
            // This tree's points, as the hold pass below takes them: the
            // points are one table for every tree, and a window that lost
            // what it held (WM_KILLFOCUS, its popup shut) let go of what a
            // finger held in another window too (review 2026-11-16). A point
            // nobody holds goes whoever asks: what held it may have gone with
            // a tree that is no longer routed.
            for (EventPoint& p : g_points)
                if (p.id >= 0 && (p.root == nullptr || p.root == &root || (!p.exclusive && p.passive_count == 0)))
                    cancel_point(c, p);
            break;
        default:
            break;
        }
    }

    // A pointer that hovers and has not moved still has to be told where it is:
    // what is under it changes as the screen is laid out, so an item that slid
    // under the cursor is hovered without the cursor doing anything.
    const input::Session& session = input::resolve(c);
    if (session.hover_in_ && !hovered_this_frame && !mouse_taken())
    {
        InputEvent again;
        again.kind = InputKind::Hover;
        again.x    = session.hover_at_.x;
        again.y    = session.hover_at_.y;
        hover(c, root, again);
    }

    for (EventPoint& p : g_points)
        if (p.id >= 0 && (p.root == nullptr || p.root == &root))
        {
            drop_disabled(c, p);
            deliver(c, p, &PointerHandler::handle_hold);
        }

    input::resolve(c).key_focus_ = focus::settle(root);
}

// The hover pass of a frame is routed against the frame before: what this
// frame then moved under a pointer at rest -- a drawer or a menu gone, a page
// slid in, a list come to a stop -- is told in the next frame's pass, and a
// host that sleeps until asked drew none: the button under the mouse where a
// drawer had been stayed unlit until the mouse moved (review 2026-11-15). So
// the frame, once laid out and painted, looks at what the pointer is over now
// and asks for that frame when it is not what the pass told.
void hover_follows(const Ctx& c)
{
    input::Session& s    = input::resolve(c);
    Item* const     root = s.hover_root_;
    s.hover_root_        = nullptr;
    if (!root || !s.hover_in_ || mouse_taken())
        return;
    std::vector<PointerHandler*> over;
    hovered_at(c, *root, s.hover_at_, false, over);
    bool moved = false;
    for (PointerHandler* h : over)
    {
        h->hover_mark_ = true;
        if (!h->hover_told_ && overlay::in_frame(c, *root, h->parent, false))
            moved = true;
    }
    for (const PointerHandler* h : hoverers())
        if (h->hover_told_ && !h->hover_mark_ && overlay::in_frame(c, *root, h->parent, false))
            moved = true;
    for (PointerHandler* h : over)
        h->hover_mark_ = false;
    if (moved)
        want_next_frame();
}

//-----------------------------------------------------------------------------
// PointerHandler
//-----------------------------------------------------------------------------

PointerHandler::~PointerHandler()
{
    for (size_t i = hoverers().size(); i-- > 0;)
        if (hoverers()[i] == this)
            hoverers().erase(hoverers().begin() + (long)i);

    for (EventPoint& p : g_points)
        if (p.id >= 0)
            ungrab(p);

    if (parent)
    {
        for (PointerHandler** at = &parent->handlers; *at; at = &(*at)->next)
            if (*at == this)
            {
                *at = next;
                break;
            }
    }
}

void PointerHandler::attach(Item& item)
{
    parent = &item;
    next   = nullptr;
    PointerHandler** at = &item.handlers;
    while (*at)
        at = &(*at)->next;
    *at = this;

    if (!wants_hover)
        return;
    for (PointerHandler* h : hoverers())
        if (h == this)
            return;
    hoverers().push_back(this);
}

bool PointerHandler::contains_local(Vec2 p) const
{
    if (!parent)
        return false;
    const Rect& f = parent->frame;
    return p.x >= f.x - margin && p.x < f.x + f.w + margin &&
           p.y >= f.y - margin && p.y < f.y + f.h + margin;
}

bool PointerHandler::contains(Vec2 p) const
{
    // The frame is where layout put it; a transform turns what is drawn, not
    // the box, so the pointer comes back to the box rather than the other way.
    return parent && contains_local(parent->to_local(p));
}

bool PointerHandler::approves_takeover(const PointerHandler& by) const
{
    if (by.item_like)
        return (grab_permissions & ApprovesTakeOverByItems) != 0;
    return (grab_permissions & (by.kind == kind ? ApprovesTakeOverByHandlersOfSameType
                                                : ApprovesTakeOverByHandlersOfDifferentType)) != 0;
}

bool PointerHandler::may_take_from(const PointerHandler& current) const
{
    // An item asks only whether the one holding the point lets go of it.
    if (item_like)
        return true;
    if (current.item_like)
        return (grab_permissions & CanTakeOverFromItems) != 0;
    return (grab_permissions & (current.kind == kind ? CanTakeOverFromHandlersOfSameType
                                                     : CanTakeOverFromHandlersOfDifferentType)) != 0;
}

bool PointerHandler::grab_exclusive(const Ctx& c, EventPoint& p)
{
    if (p.exclusive == this)
        return true;

    PointerHandler* const old = p.exclusive;
    if (old && (!may_take_from(*old) || !old->yields_point(*this, c, p)))
        return false;

    PointerHandler* dropped[EventPoint::kMaxPassive + 1];
    int n = 0;
    if (old)
        dropped[n++] = old;

    int keep = 0;
    for (int i = 0; i < p.passive_count; ++i)
    {
        PointerHandler* const h = p.passive[i];
        if (h == this)
            continue;
        // A pinch keeps watching too: it needs both fingers to decide, and a
        // list that took the first one to scroll left it with only the second,
        // so a zoom begun a moment into a scroll never started (the passive
        // grabs outlive another's exclusive one). And so does a drag, whose
        // whole arrangement is to watch passively until the point has moved
        // past the threshold and only then take it: dropped here the moment
        // anything under it accepted the press -- a drawer's panel, a button
        // under the drawer's edge strip -- it could never get that far, and
        // whether it may take the point then is grab_exclusive's own question
        // (a preventStealing holder still says no).
        //
        // A tap keeps watching too, unless what takes the point is its own
        // item or one around it: a MouseArea or a TapHandler underneath that
        // accepts the press -- a popup's dimmed backdrop, a card's own area --
        // does not swallow the tap of a button drawn over it, where
        // both hear the release. What does cancel it is an ancestor taking the
        // gesture over -- a list that a press caught coasting, which taps
        // nothing (a filtering steal) -- or another handler on its item.
        // A plain MouseArea around it is no such thing: it takes the press it
        // was offered and steals nothing, so a TapHandler written inside a
        // MouseArea still taps (it never did: the area's own grab
        // of the press cancelled it).
        const bool around       = holds(parent, h->parent);
        // ...nor is a TapHandler on something around it, which takes the
        // point as it goes down and never later: both tap.
        const bool only_an_area = around && parent != h->parent && !filters && (item_like || kind == Kind::Tap);
        const bool unrelated_tap = h->kind == Kind::Tap && (!around || only_an_area);
        if (h->filters || h->kind == Kind::Pinch || h->kind == Kind::Drag || unrelated_tap)
            p.passive[keep++] = h;
        else
            dropped[n++] = h;
    }
    for (int i = keep; i < p.passive_count; ++i)
        p.passive[i] = nullptr;
    p.passive_count = keep;

    p.exclusive = this;
    p.accepted  = true;

    for (int i = 0; i < n; ++i)
        dropped[i]->handle_cancel(c, p);
    return true;
}

void PointerHandler::grab_passive(EventPoint& p)
{
    if (p.grabbed_by(this) || p.passive_count >= EventPoint::kMaxPassive)
        return;
    p.passive[p.passive_count++] = this;
}

void PointerHandler::ungrab(EventPoint& p)
{
    if (p.exclusive == this)
        p.exclusive = nullptr;

    int keep = 0;
    for (int i = 0; i < p.passive_count; ++i)
        if (p.passive[i] != this)
            p.passive[keep++] = p.passive[i];
    for (int i = keep; i < p.passive_count; ++i)
        p.passive[i] = nullptr;
    p.passive_count = keep;
}

//-----------------------------------------------------------------------------
// Overlay
//-----------------------------------------------------------------------------

namespace {

// Constructed on first use, as every registry here is.
std::vector<OverlayLayer*>& layers()
{
    static std::vector<OverlayLayer*> v;
    return v;
}

} // namespace

OverlayLayer::~OverlayLayer()
{
    overlay::hide(this);
}

namespace overlay {

namespace {

// Each kind of thing that can be open registers once: a popup, a swiped row,
// a page stack. Kept sorted by rank, highest first, which is the order
// Back asks them in -- see BackRank in dil_input.h.
struct BackKey
{
    bool (*fn)(const Ctx&) = nullptr;
    int  rank              = 0;
};
BackKey g_back_keys[6];

} // namespace

void set_back_key(bool (*fn)(const Ctx&), int rank)
{
    const size_t n = sizeof(g_back_keys) / sizeof(g_back_keys[0]);
    size_t used = 0;
    for (; used < n && g_back_keys[used].fn; ++used)
        if (g_back_keys[used].fn == fn)
            return;
    if (used == n)
        return;   // six kinds is two more than exist
    size_t at = used;
    while (at > 0 && g_back_keys[at - 1].rank < rank)
    {
        g_back_keys[at] = g_back_keys[at - 1];
        --at;
    }
    g_back_keys[at] = BackKey{ fn, rank };
}

bool take_back_key(const Ctx& c)
{
    // In a Window's own window only what is open over it closes: a page stack
    // or a swiped row is the screen's, in the app's main window.
    const bool window = window_root(c) != nullptr;
    for (const BackKey& k : g_back_keys)
        if (k.fn && k.rank >= kBackRankSwipe && (!window || k.rank == kBackRankPopup) && k.fn(c))
            return true;
    return false;
}

bool take_back_key_late(const Ctx& c)
{
    // The page stacks: the app's main window's, as above.
    if (window_root(c) != nullptr)
        return false;
    for (const BackKey& k : g_back_keys)
        if (k.fn && k.rank < kBackRankSwipe && k.fn(c))
            return true;
    return false;
}

namespace {

// A component's own onBackPressed, one per live root, as many as there are:
// Component::~Component() frees its slot when its owner goes
// away, and a component that never registered one costs the lookup only.
struct ScreenBack
{
    bool (*fn)(void*)             = nullptr;
    void* self                    = nullptr;
    Item* root                    = nullptr;
};
std::vector<ScreenBack>& screen_backs()
{
    static std::vector<ScreenBack> v;
    return v;
}

} // namespace

void set_screen_back(bool (*fn)(void* self), void* self, Item* root)
{
    ScreenBack* free_slot = nullptr;
    for (ScreenBack& s : screen_backs())
    {
        if (s.self == self)
        {
            s.fn   = fn;
            s.root = root;
            return;
        }
        if (!free_slot && !s.fn)
            free_slot = &s;
    }
    if (free_slot)
        *free_slot = ScreenBack{ fn, self, root };
    else
        screen_backs().push_back(ScreenBack{ fn, self, root });
}

bool ask_screen_back_of(const Item* root)
{
    if (!root)
        return false;
    for (ScreenBack& s : screen_backs())
        if (s.fn && s.root == root)
            return s.fn(s.self);
    return false;
}

void forget_screen_back(void* self)
{
    for (ScreenBack& s : screen_backs())
        if (s.self == self)
            s = ScreenBack{};
}

// How far `it` sits below `root`, counting only items that are shown; -1 when
// it is not under `root` at all, or something on the way is hidden -- a page a
// StackLayout is not showing does not get to answer Back.
static int shown_depth(const Item* it, const Item& root)
{
    int depth = 0;
    for (; it; it = it->parent, ++depth)
    {
        if (it == &root)
            return depth;
        // A page's `visible` stays as written while its StackLayout shows
        // another: what says it is not shown is what holds it.
        if (!it->laid_out() || (it->parent && !it->parent->shows(it)))
            return -1;
    }
    return -1;
}

bool take_screen_back(const Ctx& c, Item& root)
{
    (void)c;
    // The innermost first: a component held by the screen -- a page, a panel
    // -- is asked before the screen that holds it, as a focused item hears a
    // key before its parents do. A handful of entries at most, so a selection
    // by depth is cheaper than anything cleverer.
    // A copy: a handler that answers may register or drop components.
    const std::vector<ScreenBack> backs = screen_backs();
    std::vector<bool>             asked(backs.size(), false);
    for (;;)
    {
        int best = -1, best_depth = -1;
        for (int i = 0; i < (int)backs.size(); ++i)
        {
            const ScreenBack& s = backs[(size_t)i];
            if (!s.fn || asked[i])
                continue;
            const int d = shown_depth(s.root, root);
            if (d > best_depth)
            {
                best       = i;
                best_depth = d;
            }
        }
        if (best < 0)
            return false;
        asked[(size_t)best] = true;
        if (backs[(size_t)best].fn(backs[(size_t)best].self))
            return true;
    }
}

void a11y_layers(const Item& root, std::vector<A11yLayer>& out)
{
#if !DIL_ACCESSIBILITY
    // No layer answers a screen reader without ACCESSIBILITY (OverlayLayer::
    // a11y_tree): dil::test and --dump-a11y read the page alone.
    (void)root;
    (void)out;
#else
    auto within = [](const Item* it, const Item* tree) {
        for (; it; it = it->parent)
            if (it == tree)
                return true;
        return false;
    };
    for (const OverlayLayer* l : layers())
    {
        A11yLayer a;
        a.layer = l;
        a.tree  = l->a11y_tree(a.modal, a.shift, a.opener);
        if (!a.tree)
            continue;
        bool mine = within(a.opener, &root);
        for (const A11yLayer& below : out)
            mine = mine || within(a.opener, below.tree);
        if (mine)
            out.push_back(a);
    }
#endif
}

void show(OverlayLayer* layer)
{
    for (OverlayLayer* l : layers())
        if (l == layer)
            return;
    layers().push_back(layer);
}

int stack_index(const OverlayLayer* layer)
{
    const std::vector<OverlayLayer*>& v = layers();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == layer)
            return (int)i;
    return -1;
}

void hide(OverlayLayer* layer)
{
    std::vector<OverlayLayer*>& v = layers();
    for (size_t i = v.size(); i-- > 0;)
        if (v[i] == layer)
            v.erase(v.begin() + (long)i);
}

void layout(const Ctx& c)
{
    if (layers().empty())
        return;
    const std::vector<OverlayLayer*> snapshot = layers();
    for (OverlayLayer* l : snapshot)
        l->layout(c);
}

void paint(const Ctx& c)
{
    if (layers().empty() || !c.dl)
        return;
    c.dl->push_clip(c.bounds.tl(), c.bounds.br(), false);
    const std::vector<OverlayLayer*> snapshot = layers();
    for (OverlayLayer* l : snapshot)
        l->paint(c);
    c.dl->pop_clip();
}

size_t hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    int top = -1;
    return hit(c, p, out, top);
}

size_t hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out, int& top_layer)
{
    top_layer = -1;
    const size_t before = out.size();
    const std::vector<OverlayLayer*>& v = layers();
    for (size_t i = v.size(); i-- > 0;)
    {
        const size_t had = out.size();
        v[i]->hit(c, p, out);
        if (out.size() > had && top_layer < 0)
            top_layer = (int)i;
        // What a layer keeps from the tree it keeps from the layers under it
        // too: a modal dialog opened with a menu, a popup or a ComboBox's
        // list still up draws over it, dimmed, and a press (a hover, the
        // wheel) on the dimmed one went through the dialog to it -- its
        // button clicked, its row was picked (review 2026-11-15). The same
        // for a layer's own surface: what it covers is not under the pointer.
        if (v[i]->blocks(c, p))
            break;
    }
    return out.size() - before;
}

bool pressed_elsewhere(const Ctx& c, Vec2 p)
{
    bool spent = false;
    const std::vector<OverlayLayer*> snapshot = layers();
    // A press on a layer's own surface is not outside the layers under it:
    // a popup opened before the one pressed stays up (it closed).
    size_t from = 0;
    for (size_t i = snapshot.size(); i-- > 0;)
        if (snapshot[i]->covers(c, p))
        {
            from = i + 1;
            break;
        }
    for (size_t i = from; i < snapshot.size(); ++i)
        if (snapshot[i]->pressed_elsewhere(c, p))
            spent = true;
    return spent;
}

bool pressed_elsewhere_above(const Ctx& c, Vec2 p, int layer)
{
    bool spent = false;
    const std::vector<OverlayLayer*> snapshot = layers();
    for (size_t i = (size_t)(layer + 1); i < snapshot.size(); ++i)
        if (snapshot[i]->pressed_elsewhere(c, p))
            spent = true;
    return spent;
}

bool blocks(const Ctx& c, Vec2 p)
{
    for (const OverlayLayer* l : layers())
        if (l->blocks(c, p))
            return true;
    return false;
}

Item* key_root()
{
    // Whichever window it is in: each layer is asked as the frame its keys
    // arrive in would ask it.
    const std::vector<OverlayLayer*>& v = layers();
    for (size_t i = v.size(); i-- > 0;)
    {
        const void* surface = nullptr;
        const void* keys    = nullptr;
        bool        own     = false;
        Ctx         there{};
        // A layer not yet placed in a frame does not know its window: asked
        // with an empty Ctx, a popup just opened by a click claimed "no
        // window" for good, and its keys never came (a Menu opened from a
        // button in a Window, or in a test screen, heard no arrows). Its
        // first layout says where it belongs; until then it holds no keys.
        if (!v[i]->tree(surface, keys, own))
            continue;
        there.session = (input::Session*)keys;
        if (Item* r = v[i]->key_root(there))
            return r;
    }
    return nullptr;
}

Item* key_root(const Ctx& c)
{
    const std::vector<OverlayLayer*>& v = layers();
    for (size_t i = v.size(); i-- > 0;)
        if (Item* r = v[i]->key_root(c))
            return r;
    return nullptr;
}

bool layer_of(const Item* it, const void*& surface, const void*& keys, bool& own)
{
    if (!it || layers().empty())
        return false;
    const Item* top = it;
    while (top->parent)
        top = top->parent;
    for (const OverlayLayer* l : layers())
    {
        const void* s = nullptr;
        const void* k = nullptr;
        bool        o = false;
        if (l->tree(s, k, o) == top)
        {
            surface = s;
            keys    = k;
            own     = o;
            return true;
        }
    }
    return false;
}

Item* window_root(const Ctx& c)
{
    for (const OverlayLayer* l : layers())
    {
        const void* s = nullptr;
        const void* k = nullptr;
        bool        o = false;
        const Item* content = l->tree(s, k, o);
        // A Window's: drawn and typed into in the same frames.
        if (content && o && s == k && s == (const void*)c.session)
            return const_cast<Item*>(content);
    }
    return nullptr;
}

bool in_frame(const Ctx& c, const Item& root, const Item* it, bool keys)
{
    if (!it)
        return false;
    const void* surface = nullptr;
    const void* key     = nullptr;
    bool        own     = false;
    if (layer_of(it, surface, key, own))
        return (keys ? key : surface) == (const void*)c.session;
    const Item* top = it;
    while (top->parent)
        top = top->parent;
    return top == &root;
}

} // namespace overlay

namespace input {

const Item* last_press_root()
{
    return g_last_press_root;
}

void set_press_filter(bool (*filter)(const Item& root, float x, float y))
{
    g_press_filter = filter;
}

} // namespace input

} // namespace dil
