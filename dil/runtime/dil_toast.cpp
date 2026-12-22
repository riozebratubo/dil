// DIL - toasts. See dil_toast.h.

#include "dil/runtime/dil_toast.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_screen.h"

#include <deque>
#include <mutex>

namespace dil {
namespace toast {

namespace {

struct Entry
{
    std::string text;
    int         duration = Short;
};

// What show() hands over, from whichever thread called it. At namespace scope,
// made before main(): the build turns thread-safe statics off
// (-fno-threadsafe-statics, /Zc:threadSafeInit-), so a function-local deque
// first reached by show() on a worker and by the frame at once was made twice.
std::mutex        g_queue_lock;
std::deque<Entry> g_queue;

std::mutex&        queue_lock() { return g_queue_lock; }
std::deque<Entry>& queue() { return g_queue; }

// Frame thread only: the one on screen.
struct Showing
{
    bool   active  = false;
    Entry  entry;
    double started = -1.0;   // frame time it first drew; < 0 until then

    // The text as laid out last, and what it was laid out for. It is used
    // again while none of that moved: each frame painted while the toast
    // is up, an app's animation included, ran the word wrap and elide again
    // (review 2026-11-22).
    font::Layout lay;
    bool         lay_valid = false;
    float        lay_w     = 0.0f;
    float        lay_px    = 0.0f;
    const void*  lay_face  = nullptr;
    uint32_t     lay_gen   = 0;
};
Showing& showing()
{
    static Showing s;
    return s;
}

// Android's: LENGTH_SHORT 2000 ms, LENGTH_LONG 3500 ms; and a fade either end,
// as the system toast's window animation does.
constexpr double kShort   = 2.0;
constexpr double kLong    = 3.5;
constexpr double kFadeIn  = 0.2;
constexpr double kFadeOut = 0.25;

// The rest of the look (Look in dil_toast.h is the system toast's
// transient_notification / toast_frame unless a style says otherwise).
constexpr float kSideGap   = 24.0f;    // kept clear either side on a narrow screen
constexpr float kMaxW      = 400.0f;
constexpr int   kMaxLines  = 2;

// A colour's own alpha times the fade, 0xAABBGGRR as a DrawList takes it.
uint32_t faded(uint32_t c, float a)
{
    const float    k  = fmaxf(0.0f, fminf(1.0f, a));
    const unsigned al = (unsigned)((float)(c >> 24) * k + 0.5f);
    return (c & 0x00FFFFFFu) | (al << 24);
}

} // namespace

void show(const std::string& text, int duration)
{
    if (text.empty())
        return;
    {
        std::lock_guard<std::mutex> g(queue_lock());
        queue().push_back(Entry{ text, duration == Long ? Long : Short });
    }
    // What draws them, from now on (dil::end()); the hook is atomic.
    set_end_paint_hook(&paint);
    // A frame to show it in, whichever thread this is: asked for on the frame
    // thread, as want_next_frame() is not for other threads (review
    // 2026-11-02g); post() wakes the host.
    post([] { want_next_frame(); });
}

bool pending()
{
    if (showing().active)
        return true;
    std::lock_guard<std::mutex> g(queue_lock());
    return !queue().empty();
}

void cancel_all()
{
    {
        std::lock_guard<std::mutex> g(queue_lock());
        queue().clear();
    }
    showing() = Showing{};
    want_next_frame();
}

void paint(const Ctx& c)
{
    Showing& s = showing();
    if (!s.active)
    {
        std::lock_guard<std::mutex> g(queue_lock());
        if (queue().empty())
            return;
        s.entry = queue().front();
        queue().pop_front();
        s.active    = true;
        s.started   = c.time;
        s.lay_valid = false;
        post_announcement(s.entry.text);
    }

    const double dur = s.entry.duration == Long ? kLong : kShort;
    const double t   = c.time - s.started;
    if (t >= dur + kFadeOut)
    {
        // Gone: the next one, if any, starts in the next frame.
        s = Showing{};
        want_next_frame();
        return;
    }

    float a = 1.0f;
    if (t < kFadeIn)
        a = (float)(t / kFadeIn);
    else if (t > dur)
        a = 1.0f - (float)((t - dur) / kFadeOut);
    if (t < kFadeIn || t > dur)
        want_next_frame();
    else
        want_frame_at(s.started + dur);

    if (!c.dl)
        return;

    const Look look = toast::look();

    const float k    = c.scale > 0.0f ? c.scale : 1.0f;
    font::Face* face = font::face_for(nullptr, font::WeightNormal, false);
    if (!face)
        return;

    font::Style st;
    st.face        = face;
    st.px          = look.text_dp * k;
    st.line_height = font::line_height(face, st.px);

    // An edge-to-edge screen's room runs under the navigation bar: the toast
    // keeps above it, as it does by itself in the safe-area layout.
    const float safe_bottom = platform::edge_to_edge() ? screen::metrics().safe_bottom : 0.0f;

    const Rect  room  = c.bounds;
    const float max_w = fminf(room.w - 2.0f * kSideGap * k, kMaxW * k);
    const float text_w = fmaxf(1.0f, max_w - 2.0f * look.pad_h * k);

    const char* b = s.entry.text.c_str();
    const char* e = b + s.entry.text.size();
    // Two lines at most, the rest elided, as Android's own toast has it since 12
    // (review 2026-11-21c: a long message grew up the screen without end).
    // TalkBack still hears the whole text (post_announcement() above).
    const uint32_t gen = font::generation();
    if (!s.lay_valid || s.lay_w != text_w || s.lay_px != st.px || s.lay_face != face || s.lay_gen != gen)
    {
        font::lay_out(s.lay, st, b, e, text_w, font::Wrap::Word, kMaxLines, font::Elide::Right);
        s.lay_valid = true;
        s.lay_w     = text_w;
        s.lay_px    = st.px;
        s.lay_face  = face;
        s.lay_gen   = gen;
    }
    const font::Layout& lay = s.lay;

    const float w = lay.w + 2.0f * look.pad_h * k;
    const float h = fmaxf(look.min_h * k, lay.h + 2.0f * look.pad_v * k);
    const float x = room.x + (room.w - w) * 0.5f;
    const float y = room.y + room.h - (look.bottom + safe_bottom) * k - h;
    const float r = fminf(look.radius * k, h * 0.5f);

    c.dl->add_rect_filled(Vec2(x, y), Vec2(x + w, y + h), faded(look.fill, a), r);
    font::draw(c.dl, st, lay, b, nullptr, 0,
               Vec2(x + look.pad_h * k, y + (h - lay.h) * 0.5f), faded(look.ink, a), 1, lay.w);
}

} // namespace toast
} // namespace dil
