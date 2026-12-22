#pragma once

// DIL Test, layer 2: Screen<T>, a generated component driven headless on a
// virtual clock, through its own dil::input::Session. See DIL Test.
//
//     #include "dil/test/dil_test_screen.h"
//     #include "counter.dil.h"
//
//     DIL_TEST(Counter, tap_increments)
//     {
//         dil::test::Screen<ui::Counter> s;
//         s.settle();
//         s.tap("#incButton");
//         COMPARE(s->count(), 1);   // a DIL property reads as a method
//     }
//
// T must be a dilc-generated component compiled with -DDIL_TEST_HOOKS
// (dil_add_test's DIL argument does this, and links the real runtime rather
// than dil_test_base's stand-ins -- see dil_test.cmake): Screen<T> reaches
// T::type_info() for #id/role:/name: selectors, which only exists under that
// define, the same one the preview's inspector uses under DIL_PREVIEW.
//
// What settle() and advance() do NOT do: fire a dil::after/dil::every timer
// early. Those run on the real steady clock (dil_after.cpp), not this
// screen's virtual one -- deliberately, so an app's C++ timers behave in a
// test exactly as they do on a device. A test whose behaviour waits on one
// uses dil::test::wait()/wait_until() (dil_test_loop.h), which pump real time,
// not s.advance(), which only ever moves the frame clock.
//
// grab()/grab(selector) (dil_test_grab.h, DIL Test layer 4) read back
// whatever frame()/call()/an action most recently drew, as a Bitmap with its
// own matches(golden_path): VERIFY(s.grab().matches("golden/counter.png")).

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_screen.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_find.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_signal_spy.h"

#include <stdio.h>
#include <memory>
#include <string>
#include <vector>

namespace dil {
namespace test {

struct ScreenOptions
{
    float width  = 400.0f;    // dp
    float height = 800.0f;    // dp
    float scale  = 2.625f;    // dil::Ctx::scale: density / 160 (<serial>'s own)
    float dt     = 1.0f / 60.0f;   // seconds per frame() while advancing
    // What the host's clock reads when the screen comes up, in seconds: a real
    // host's counts from the machine's start, so a phone up for weeks hands DIL
    // times in the millions (where a float no longer tells two frames apart).
    double start = 0.0;
};

// The face a screen draws its text with. A test program has no host to load
// the platform's fonts, so every Screen (and TestCase) installs the
// repository's own Roboto Flex -- Regular, Medium and Bold, embedded in the
// program by dil_add_test() -- as the default "sans-serif" family, at 16 dp
// as a real host does. A suite that sets dil::font::set_default() itself
// before its first Screen keeps its own face; use_default_font(false) turns
// the bundled one off altogether (text then measures and draws as nothing).
void use_default_font(bool on);

namespace detail {

// What every Screen and TestCase does before its first frame (ScreenHost's
// constructor; dil_test_case.cpp): the offscreen graphics context made, so
// the first picture of a process has its text (prepare_grab_context()); the
// default face installed at `scale` (use_default_font()); and the glyph atlas
// emptied (dil::font::reset_atlas()), so where a glyph lands -- a golden's
// edge pixels -- does not depend on which tests ran before this one.
void prepare_screen(float scale);

// -layout-check: an item the frame just built placed differently by its
// incremental layout than by laying out the whole tree fails the test.
inline void report_layout_check()
{
    const std::vector<dil::LayoutMismatch>& m = dil::layout_mismatches();
    if (m.empty())
        return;
    // Not what differs by a rounding: an item shifted with what holds it
    // (Item::shift_by_) adds the move to where it was, and the whole tree
    // works its place out from the top, which is the same place to within
    // the last bits of a float.
    const auto apart = [](const dil::Rect& a, const dil::Rect& b) {
        const auto off = [](float p, float q) { return p - q > 0.01f || q - p > 0.01f; };
        return off(a.x, b.x) || off(a.y, b.y) || off(a.w, b.w) || off(a.h, b.h);
    };
    size_t at = 0;
    while (at < m.size() && !apart(m[at].incremental, m[at].full))
        ++at;
    if (at == m.size())
    {
        dil::clear_layout_mismatches();
        return;
    }
    const dil::LayoutMismatch& x = m[at];
    char buf[256];
    snprintf(buf, sizeof buf,
             "incremental layout placed an item at %.1f,%.1f %.1fx%.1f; the whole tree puts it at "
             "%.1f,%.1f %.1fx%.1f (%d item(s) differ)",
             (double)x.incremental.x, (double)x.incremental.y, (double)x.incremental.w, (double)x.incremental.h,
             (double)x.full.x, (double)x.full.y, (double)x.full.w, (double)x.full.h, (int)m.size());
    dil::clear_layout_mismatches();
    fail(buf, Loc{ __FILE__, __LINE__ });
}

// The part of Screen<T> that does not need to know T, so it is compiled once
// rather than once per screen type: the session, the virtual clock and the
// raw dil::input:: calls every action goes through.
class ScreenHost
{
public:
    explicit ScreenHost(const ScreenOptions& opts);
    ~ScreenHost();

    ScreenHost(const ScreenHost&)            = delete;
    ScreenHost& operator=(const ScreenHost&) = delete;

    // Advances the virtual clock by one frame's worth and begins a region
    // sized and scaled as `opts` says, on this screen's own session.
    Frame begin_frame();

    // A finger unless `device` says otherwise (a mouse acts on the press and
    // selects text by dragging; a finger scrolls).
    void press(int id, float x, float y, PointerDevice device = PointerDevice::Touch);
    void move(int id, float x, float y, PointerDevice device = PointerDevice::Touch);
    void release(int id, float x, float y, PointerDevice device = PointerDevice::Touch);
    void cancel();
    // Returns the key's serial (dil::input::key()'s), for back() to look up
    // whether it was accepted.
    uint32_t key(bool down, int key_code, int modifiers, const char* text);

    // The display's scale from the next frame on, the screen's size in dp
    // staying what it is: a window dragged to a monitor of another DPI.
    void set_scale(float scale) { opts_.scale = scale; }
    // The screen's size in dp from the next frame on: a window resized, a
    // phone turned.
    void set_size(float width_dp, float height_dp)
    {
        opts_.width  = width_dp;
        opts_.height = height_dp;
    }

    // Time passing with no frame drawn -- a phone that was asked for none, a
    // finger held still. Input from now on is stamped later, and the next
    // frame's dt spans the whole gap, as a real host's would.
    void idle(int ms)
    {
        now_  += (double)ms / 1000.0;
        idle_ += (float)ms / 1000.0f;
    }

    double                now() const { return now_; }
    const ScreenOptions&  opts() const { return opts_; }
    input::Session*       session() { return session_; }

    // Drops this screen's queued/held input and its process-wide timers: a
    // dil::after a test's own screen started, its std::function often
    // capturing the screen or one of its elements, must not fire once this
    // Screen is gone. Called from ~Screen<T>() before its component is
    // destroyed, so `root` is still valid.
    void teardown(Item& root);

private:
    ScreenOptions   opts_;
    input::Session* session_;
    double          now_  = 0.0;
    float           idle_ = 0.0f;   // seconds idle() added since the last frame
};

} // namespace detail

template <class T>
class Screen
{
public:
    explicit Screen(ScreenOptions opts = ScreenOptions{})
        : host_(opts)
    {
        if (layout_check_requested())
            dil::set_layout_check(true);
        frame();   // an item's fields are not valid until laid out once
    }

    ~Screen() { host_.teardown(comp_.root()); }

    Screen(const Screen&)            = delete;
    Screen& operator=(const Screen&) = delete;

    T&       operator*()        { return comp_; }
    const T& operator*()  const { return comp_; }
    T*       operator->()       { return &comp_; }
    const T* operator->() const { return &comp_; }

    dil::Item&       root()       { return comp_.root(); }
    const dil::Item& root() const { return const_cast<Screen*>(this)->comp_.root(); }

    // ---- the clock ------------------------------------------------------

    void frame()
    {
        dil::run_frame_tasks();
        Frame f = host_.begin_frame();
        comp_.build(f.ctx);
        detail::report_layout_check();
        last_ctx_ = f.ctx;
        dil::end(f);
    }
    void frames(int n) { for (int i = 0; i < n; ++i) frame(); }

    // `ms` with nothing drawn; the next frame's dt covers it (ScreenHost::idle).
    void idle(int ms) { host_.idle(ms); }

    // The display's scale changes while the screen is up (ScreenHost::set_scale):
    // what a host does when its window lands on a monitor of another DPI. The
    // default text size and Screen.devicePixelRatio are the host's to move with
    // it (dil::font::set_default_scale(), dil::screen::set_density()).
    void set_scale(float scale) { host_.set_scale(scale); }

    // The window is resized (or a phone turned) while the screen is up: the
    // region and Screen.width/height (dil::screen::set_size, as a platform
    // host's resize does) from the next frame on.
    void set_size(float width_dp, float height_dp)
    {
        host_.set_size(width_dp, height_dp);
        dil::screen::set_size(width_dp, height_dp);
    }

    // This screen's input session: for a test that feeds events the way a
    // platform host does (dil::input::key(..., s.session()), a Win32 message).
    input::Session* session() { return host_.session(); }

    // Calls one of this screen's own fn_ methods from inside a real frame --
    // the Ctx a handler compiled from the .dil would actually run with, not
    // the default-constructed one a bare call outside a frame would have to
    // make up. Follows with a few more frames, as a tap's own handler gets.
    void call(void (T::*fn)(const dil::Ctx&))
    {
        dil::run_frame_tasks();
        Frame f = host_.begin_frame();
        comp_.build(f.ctx);
        detail::report_layout_check();
        (comp_.*fn)(f.ctx);
        last_ctx_ = f.ctx;
        dil::end(f);
        frames(5);
    }

    // The same for a function that takes arguments or answers something, which
    // `fn` cannot name: `s.call_with([&](ui::X& x, const dil::Ctx& c) { x.fn_pick(c, 1, 2); })`.
    template <class F>
    void call_with(F fn)
    {
        dil::run_frame_tasks();
        Frame f = host_.begin_frame();
        comp_.build(f.ctx);
        detail::report_layout_check();
        fn(comp_, f.ctx);
        last_ctx_ = f.ctx;
        dil::end(f);
        frames(5);
    }

    // ---- picture checks (DIL Test layer 4) ------------------------------
    // Reads back the most recently built frame -- whatever frame()/call()/an
    // action last drew -- rather than drawing a fresh one of its own: a grab
    // right after a tap must show what that tap left on screen, not one more
    // frame of whatever is still animating.
    Bitmap grab() { return ::dil::test::grab_draw_list(*last_ctx_.dl, screen_w_px(), screen_h_px()); }
    Bitmap grab(const std::string& selector) { return grab().crop(find(selector).rect()); }

    // At least one frame, then more until this screen's own virtual clock has
    // moved `ms` milliseconds.
    void advance(int ms)
    {
        const double until = host_.now() + (double)ms / 1000.0;
        do
            frame();
        while (host_.now() < until);
    }

    // Whether `w` is a screen at rest: no next frame asked for, and none by a
    // time within the minute. Further off is rest too: once anything has read
    // the local day (a DatePicker's "today"), every build asks to be looked at
    // again at the next midnight and never more than an hour away
    // (dil::date_day_version, 2026-12-10) -- FrameWants::idle() is then never
    // true, and settle() ran to its cap on every screen made after the first
    // that showed a calendar (28 probes of the material bundle, 2026-12-11).
    // A Timer more than a minute long counts as rest as well.
    static constexpr double kRestHorizon = 60.0;   // seconds
    bool at_rest(const dil::FrameWants& w) const
    {
        return !w.next && (w.at >= dil::kNever || w.at > host_.now() + kRestHorizon);
    }

    // Frames until nothing says it wants another -- no running animation,
    // flick or `dil::after`/`dil::every` DIL itself started (Timer, a
    // Behavior, a transition) -- or `cap` is reached, which fails the test
    // rather than let a suite hang on a screen that always wants a frame.
    // Returns whether it settled before the cap.
    //
    // Always one frame first: a property the test wrote from C++ between
    // frames (s->set_amount("10")) asks for no frame -- only the next build()
    // notices it -- so without one, settle() would see "nothing wants a
    // frame" and return with every binding that reads it still stale.
    //
    // "Nothing" is at_rest(): a frame asked for more than a minute ahead is
    // not one a test waits for.
    bool settle(int cap = 2000)
    {
        frame();
        for (int i = 1; i < cap; ++i)
        {
            if (at_rest(dil::take_frame_wants()))
                return true;
            frame();
        }
        ::dil::test::detail::fail("settle(): still wanting a frame after " + std::to_string(cap) +
                                       " of them",
                                   DIL_TEST_LOC_);
        return false;
    }

    // ---- selectors --------------------------------------------------------
    // See dil_test_find.h for the grammar this understands.

    Found find(const std::string& selector)
    {
        return Found(::dil::test::find_one(comp_, comp_.type_info(), selector, host_.opts().scale),
                     selector);
    }
    std::vector<Found> find_all(const std::string& selector)
    {
        const std::vector<dil::Item*> hits =
            ::dil::test::find_all(comp_, selector, host_.opts().scale);
        std::vector<Found> out;
        out.reserve(hits.size());
        for (dil::Item* it : hits)
            out.emplace_back(it, selector);
        return out;
    }

    // ---- signals -------------------------------------------
    // A spy on the screen's own signal, or on an instance's inside it by id
    // path (`s.spy("#card", "picked")`). Fails the test when there is no such
    // signal; the spy is then simply never fed.
    std::unique_ptr<SignalSpy> spy(const std::string& signal)
    {
        return make_spy(&comp_, "", signal);
    }
    std::unique_ptr<SignalSpy> spy(const std::string& target, const std::string& signal)
    {
        const std::string path = !target.empty() && target[0] == '#' ? target.substr(1) : target;
        return make_spy(::dil::test::find_component(comp_, path), target, signal);
    }

    // Frames until `spy` hears one more emission or this screen's clock has
    // moved `ms` -- a signal wait on the virtual clock.
    bool wait(SignalSpy& spy, int ms = 5000)
    {
        const int    before = spy.count();
        const double until  = host_.now() + (double)ms / 1000.0;
        while (spy.count() == before && host_.now() < until)
            frame();
        return spy.count() > before;
    }

    // ---- actions ------------------------------------------------------
    //
    // A coordinate a caller writes (tap(x, y), press(id, x, y), swipe's dx/dy)
    // is dp, as everything else in a .dil is, and is converted to the screen
    // px dil::input:: takes by this screen's own scale. A selector-based
    // action (tap(selector), swipe(selector, ...)) instead aims at a Found's
    // own rect(), which dil_test_find.h already hands back in screen px --
    // converting that too would double the scale, the preview's own "divide
    // by zoom" mistake in the other direction.

    void press(int id, float x, float y, PointerDevice d = PointerDevice::Touch)   { host_.press(id, dp(x), dp(y), d); frame(); }
    void move(int id, float x, float y, PointerDevice d = PointerDevice::Touch)    { host_.move(id, dp(x), dp(y), d); frame(); }
    void release(int id, float x, float y, PointerDevice d = PointerDevice::Touch) { host_.release(id, dp(x), dp(y), d); frame(); }
    void cancel_input()                    { host_.cancel(); frame(); }

    // A mouse's left button dragged from one point to the other in `steps`
    // moves, a frame each -- what selects text on a desktop.
    void mouse_drag(float x0, float y0, float x1, float y1, int steps = 10)
    {
        const PointerDevice m = PointerDevice::Mouse;
        host_.press(0, dp(x0), dp(y0), m);
        frame();
        for (int i = 1; i <= steps; ++i)
        {
            const float t = (float)i / (float)steps;
            host_.move(0, dp(x0 + (x1 - x0) * t), dp(y0 + (y1 - y0) * t), m);
            frame();
        }
        host_.release(0, dp(x1), dp(y1), m);
        frame();
    }

    // A tap aims at the middle of the target's own rect (after clipping is
    // not modelled here -- a target off-screen still gets tapped where it
    // logically is, which is a known gap: see DIL Test's risks).
    void tap(float x, float y) { tap_px(dp(x), dp(y)); }
    void tap(const Found& target) { tap_rect_px(target.rect()); }
    void tap(const std::string& selector) { tap_rect_px(find(selector).rect()); }

    void long_press(const std::string& selector, int ms = 900)
    {
        const dil::Rect r  = find(selector).rect();   // screen px already
        const float     px = r.x + r.w * 0.5f, py = r.y + r.h * 0.5f;
        host_.press(1, px, py);
        advance(ms);
        host_.release(1, px, py);
        frames(2);
    }

    void double_tap(const std::string& selector)
    {
        tap(selector);
        tap(selector);
    }

    // `dx`/`dy` are dp, like a direct tap(x, y): a gesture's *distance* is
    // written that way in a .dil (a SwipeDelegate's threshold, a ScrollView's
    // flick), unlike a target's rect, which dil_test_find.h already hands
    // back in screen px.
    void swipe(const std::string& selector, float dx, float dy, int ms = 250)
    {
        const dil::Rect r = find(selector).rect();
        swipe_at_px(r.x + r.w * 0.5f, r.y + r.h * 0.5f, dp(dx), dp(dy), ms);
    }
    void swipe_at(float x, float y, float dx, float dy, int ms = 250)
    {
        swipe_at_px(dp(x), dp(y), dp(dx), dp(dy), ms);
    }

    void wheel(float x, float y, float dx, float dy)
    {
        dil::input::wheel(dp(x), dp(y), dx, dy, host_.now(), host_.session());
        frame();
    }

    // A mouse resting at (x, y) with no button down: what a desktop's pointer
    // does between clicks (hovered, containsMouse, a menu bar's hover).
    void hover(float x, float y)
    {
        dil::input::hover(dp(x), dp(y), host_.now(), PointerDevice::Mouse, host_.session());
        frame();
    }

    void key(int key_code, int modifiers = 0, const char* text = nullptr)
    {
        host_.key(true, key_code, modifiers, text);
        host_.key(false, key_code, modifiers, text);
        frame();
    }

    // A key held down, and let go: for a click that Shift or Ctrl changes, or a
    // sequence of presses with a modifier held through it.
    void key_down(int key_code, int modifiers = 0, const char* text = nullptr)
    {
        host_.key(true, key_code, modifiers, text);
        frame();
    }
    void key_up(int key_code, int modifiers = 0, const char* text = nullptr)
    {
        host_.key(false, key_code, modifiers, text);
        frame();
    }

    // One key event per UTF-8 code point, text carried on it -- the shape an
    // IME session hands the runtime, not a burst of raw key codes.
    void type(const std::string& utf8_text);

    // The whole back chain, as on a phone: a popup, a swiped row, a
    // StackView's page, then the screen's own onBackPressed. Returns whether
    // something took it, as backchain-test.cpp's own `back()` did.
    bool back()
    {
        // Both queued before the frame that routes them, as a real Back press
        // and release arrive together: a host that routed them in separate
        // frames would let whatever the press closed react before the
        // release is even down, which is not how a device delivers it.
        host_.key(true, dil::keys::Key_Back, 0, nullptr);
        host_.key(false, dil::keys::Key_Back, 0, nullptr);
        frame();
        bool press_accepted = false;
        for (const dil::input::KeyResult& r : dil::input::key_results(host_.session()))
            if (r.key == dil::keys::Key_Back && r.press)
                press_accepted = r.accepted;
        frames(3);
        return press_accepted;
    }

    double now() const { return host_.now(); }

private:
    std::unique_ptr<SignalSpy> make_spy(dil::Component* c, const std::string& target,
                                        const std::string& signal)
    {
        std::unique_ptr<SignalSpy> s(new SignalSpy());
        if (!c || !s->attach(*c, signal))
            ::dil::test::detail::fail("no signal " + quote(signal) +
                                          (target.empty() ? std::string() : " on " + quote(target)),
                                      DIL_TEST_LOC_);
        return s;
    }

    float dp(float v) const { return v * host_.opts().scale; }
    int   screen_w_px() const { return (int)(host_.opts().width * host_.opts().scale + 0.5f); }
    int   screen_h_px() const { return (int)(host_.opts().height * host_.opts().scale + 0.5f); }

    void tap_px(float px, float py)
    {
        host_.press(1, px, py);
        frame();
        host_.release(1, px, py);
        frames(2);   // the release's own frame, and the one a handler shows in
    }
    void tap_rect_px(const dil::Rect& r) { tap_px(r.x + r.w * 0.5f, r.y + r.h * 0.5f); }

    void swipe_at_px(float px, float py, float pdx, float pdy, int ms)
    {
        const int steps = ms / 16 < 1 ? 1 : ms / 16;
        host_.press(1, px, py);
        frame();
        for (int i = 1; i <= steps; ++i)
        {
            const float t = (float)i / (float)steps;
            host_.move(1, px + pdx * t, py + pdy * t);
            frame();
        }
        host_.release(1, px + pdx, py + pdy);
        frames(2);
    }

    detail::ScreenHost host_;
    // On the heap: a generated component holds every element it writes by
    // value, and a screen of many controls (t4's gallery) outgrew the 1 MB
    // stack a test function's local Screen lives on.
    std::unique_ptr<T>  owned_{ new T() };
    T&                  comp_ = *owned_;
    dil::Ctx            last_ctx_{};   // frame()/call()'s own, for grab()
};

template <class T>
void Screen<T>::type(const std::string& utf8_text)
{
    size_t i = 0;
    while (i < utf8_text.size())
    {
        const unsigned char lead = (unsigned char)utf8_text[i];
        size_t n = 1;
        if ((lead & 0xE0) == 0xC0) n = 2;
        else if ((lead & 0xF0) == 0xE0) n = 3;
        else if ((lead & 0xF8) == 0xF0) n = 4;
        if (i + n > utf8_text.size())
            n = utf8_text.size() - i;
        const std::string ch = utf8_text.substr(i, n);
        host_.key(true, 0, 0, ch.c_str());
        host_.key(false, 0, 0, ch.c_str());
        frame();
        i += n;
    }
}

} // namespace test
} // namespace dil
