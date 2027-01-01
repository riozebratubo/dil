// dil::Application -- the iPhone and iPad host, as
// dil_app_macos.mm is the Mac's and dil_app_android.cpp the phone's.
//
//   main -> platform up -> dil_main -> run() -> UIApplicationMain -> a scene, one window, DIL's view ->
//   Metal (CAMetalLayer) or OpenGL ES 3 (CAEAGLLayer) -> DIL
//
// The same model as the other hosts: it draws only when something asks. UIKit owns the thread and never gives it
// back, so `run()` does not return and the screen is built when the scene connects. Just before the run loop
// would sleep the UIKit layer calls tick(), which draws if a frame is due -- an event changed something (a touch,
// a size, the keyboard), work on another thread woke the loop (request_frame(), a CFRunLoopSource), or the last
// frame asked for one (`next`, which runs the display link, or a time `at`, which sets a timer). Otherwise the
// process does nothing at all. In the background (decision: lifecycle) it touches the GPU not at all.
//
// The view and its input are the UIKit layer's (dil/support/ios/dil_view_uikit.mm): this file is the app's -- the
// loop's decisions, the identity from IosManifest.json (the generated dil_ios_app.h), the data directory, the
// lifecycle and the log.

#include "dil/debug/dil_inspect.h"
#include "dil/runtime/dil_pacing.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/app/dil_app.h"

#include "dil/platform/dil_platform.h"
#include "dil/platform/dil_platform_ios.h"
#if DIL_INBOUND
#include "dil/platform/dil_inbound.h"
#endif
#if DIL_FEATURE_WORK
#include "dil/work/dil_work_ios.h"
#endif
#include "dil/render/dil_draw.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_settings.h"
#include "dil/support/dil_desktop.h"
#include "dil/support/dil_desktop_host.h"
#include "dil/support/ios/dil_a11y_uikit.h"
#include "dil/support/ios/dil_view_uikit.h"

#import <UIKit/UIKit.h>
#include <os/log.h>

#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <string>
#include <vector>

#include <stdio.h>
#include <stdlib.h>

// The controls' Theme: the colour behind the screen, generated into the app's own namespace.
#ifndef DIL_UI_NS
#define DIL_UI_NS ui
#endif
#include "theme.dil.h"
namespace app_ui = DIL_UI_NS;

// The app's identity, written by dil_app() from IosManifest.json.
#include "dil_ios_app.h"

#define LOGE(...) dil::log_error("dilapp", __VA_ARGS__)
#define LOGI(...) dil::log_info("dilapp", __VA_ARGS__)

namespace ios   = dil::desktop::ios;
namespace dhost = dil::desktop::host;

namespace dil {

namespace {

double NowSeconds() { return ios::now_seconds(); }
double NowMs() { return NowSeconds() * 1000.0; }

std::atomic<bool> g_woken{ false };

void wake_loop()
{
    g_woken.store(true, std::memory_order_release);
    ios::loop::request();
}

// The launch arguments (`simctl launch <device> <id> --shot /tmp/a.bmp`), tests and shots.
struct Options
{
    bool log_file = false;    // --log: also write Library/Logs/<id>.log
    bool gl       = false;    // --renderer gl (or DIL_RENDERER=gl): Metal is the default (decision 7)
    std::string shot;         // --shot <file.bmp>: write the first settled frame and exit
    int  shot_frames = 6;
    int  lose_at = 0;         // --lose-device <n>: the graphics device fails on frame n (tests recovery)
    int  shot_delay_ms = 0;   // --shot-delay <ms>
    // --click x,y (points) and --wheel x,y,notches, in the order given, one every other frame (tests).
    struct Step { bool wheel; float x, y, notches; };
    std::vector<Step> clicks;
    std::vector<std::pair<float, float>> hovers;   // --hover x,y
    bool log_input = false;
    std::vector<std::string> type_ops;   // --type "t:hello" ...: the software keyboard's calls, one per frame, once an editor has it
    std::string orientation;  // --orientation portrait|landscape: turn the scene (shots)
} g_opt;

} // namespace

//-----------------------------------------------------------------------------
// The log: os_log always, a file for --log or a debug build
//-----------------------------------------------------------------------------

namespace {

FILE*    g_log_file = nullptr;
os_log_t g_os_log   = nullptr;

bool log_hook(LogLevel level, const char* tag, const char* text)
{
    static const char* const kNames[] = { "D", "I", "W", "E" };
    static const os_log_type_t kTypes[] = { OS_LOG_TYPE_DEBUG, OS_LOG_TYPE_INFO, OS_LOG_TYPE_DEFAULT, OS_LOG_TYPE_ERROR };
    char line[1200];
    snprintf(line, sizeof line, "%s/%s: %s\n", kNames[(int)level], tag, text);
    // A terminal (`simctl launch --console`) sees stderr; Console.app and `log stream` see the unified log.
    if (isatty(2) || g_log_file == nullptr)
        fputs(line, stderr);
    if (g_os_log)
        os_log_with_type(g_os_log, kTypes[(int)level], "%{public}s: %{public}s", tag, text);
    if (g_log_file)
    {
        fputs(line, g_log_file);
        fflush(g_log_file);
    }
    return true;
}

void make_dirs(const std::string& path)
{
    for (size_t i = 1; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '/')
            mkdir(path.substr(0, i).c_str(), 0755);
}

// Library/Logs/<id>.log, rolled once it passes a megabyte: the previous run's lines survive as <id>.1.log.
void open_log_file()
{
    const char* home = getenv("HOME");
    const std::string dir = std::string(home ? home : "/tmp") + "/Library/Logs";
    make_dirs(dir);
    const std::string path = dir + "/" DIL_IOS_APP_ID ".log";
    const std::string old  = dir + "/" DIL_IOS_APP_ID ".1.log";
    struct stat st;
    if (stat(path.c_str(), &st) == 0 && st.st_size > (1 << 20))
        rename(path.c_str(), old.c_str());
    g_log_file = fopen(path.c_str(), "ab");
}

} // namespace

//-----------------------------------------------------------------------------
// The loop's state
//-----------------------------------------------------------------------------

struct AppLoop
{
    Application* owner = nullptr;
    Application::Factory create = nullptr;

    bool   dirty = true;
    bool   next  = false;
    double at    = dil::kNever;
    double last  = 0.0;
    bool   in_frame = false;

    double started_ms  = 0.0;
    bool   first_shown = false;
    int    frames_shot = 0;
    uint64_t drawn_tick = 0;

    // Only fast animations asked for the next frame (dil.h, "Fast frames"), and the size the last full frame
    // was built for.
    bool   fast_next = false;
    int    fast_fb_w = 0, fast_fb_h = 0;

    bool   metal = false;
    bool   quit  = false;
    int    exit_code = 0;
    bool   backgrounded_logged = false;

    ios::Life life = ios::Life::Inactive;
    std::vector<std::string> open_args;   // files that arrived before the first frame

    dil::Component& screen() const { return *owner->screen_; }
    void draw_frame();
    bool frame_due() const;
    void lifecycle();
    void tick();
    void make_screen()
    {
        owner->screen_ = create();
#if defined(DIL_INSPECT)
        dil::inspect::start(owner->screen_);   // the live inspector
#endif
    }
    bool has_screen() const { return owner->screen_ != nullptr; }
};

namespace {

AppLoop* g_loop = nullptr;

void hook_full_screen(bool on)
{
    if (g_loop)
        g_loop->dirty = true;
    ios::set_full_screen(on);
}

void hook_keep_awake(bool on) { ios::set_keep_awake(on && true); }

void apply_appearance()
{
    const ios::ViewState& s = ios::state();
    dil::desktop::set_dark(s.dark);
    dil::desktop::set_reduce_motion(s.reduce_motion);
    dil::desktop::set_font_scale(s.font_scale);
    dil::platform::set_system_24_hour(s.clock_24h ? 1 : 0);
    dil::platform::locale_changed();
    LOGI("system look: %s, text scale %.2f, %s clock, locale %s", s.dark ? "dark" : "light", (double)s.font_scale,
         s.clock_24h ? "24-hour" : "12-hour", dil::platform::system_locale().c_str());
    if (g_loop)
        g_loop->dirty = true;
}

} // namespace

//-----------------------------------------------------------------------------
// The frame
//-----------------------------------------------------------------------------

namespace {

bool write_bmp(const std::string& path, int w, int h, const std::vector<uint8_t>& rgb)
{
    // A 24-bit BMP, top row last as the format wants (the other hosts', byte for byte).
    const int stride = (w * 3 + 3) & ~3;
    std::vector<uint8_t> bmp((size_t)stride * (size_t)h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const uint8_t* s = &rgb[((size_t)y * (size_t)w + (size_t)x) * 3];
            uint8_t*       d = &bmp[(size_t)(h - 1 - y) * (size_t)stride + (size_t)x * 3];
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0];
        }
    auto le32 = [](uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); };
    auto le16 = [](uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); };
    uint8_t hdr[54] = {};
    hdr[0] = 'B'; hdr[1] = 'M';
    le32(hdr + 2, (uint32_t)(54 + bmp.size()));
    le32(hdr + 10, 54);
    le32(hdr + 14, 40);
    le32(hdr + 18, (uint32_t)w);
    le32(hdr + 22, (uint32_t)h);
    le16(hdr + 26, 1);
    le16(hdr + 28, 24);
    le32(hdr + 34, (uint32_t)bmp.size());
    FILE* out = fopen(path.c_str(), "wb");
    if (!out)
        return false;
    fwrite(hdr, 1, sizeof hdr, out);
    fwrite(bmp.data(), 1, bmp.size(), out);
    return fclose(out) == 0;
}

void clear_colour(float& r, float& g, float& b)
{
    const uint32_t bg = app_ui::Theme::window().u32();   // 0xAABBGGRR
    r = (float)(bg & 0xFF) / 255.0f;
    g = (float)((bg >> 8) & 0xFF) / 255.0f;
    b = (float)((bg >> 16) & 0xFF) / 255.0f;
}

// The area a screen is laid out into, in pixels: the display less the safe area (the status bar, the Dynamic Island,
// the home indicator, a landscape notch), and less the keyboard where that covers more -- Android's rule.
dil::Rect safe_rect(const ios::ViewState& s)
{
    const dil::Rect full{ 0.0f, 0.0f, (float)s.fb_w, (float)s.fb_h };
    const float kb = s.keyboard * s.scale;
    if (dil::platform::edge_to_edge())
    {
        const float h = full.h - kb;
        return h > 0.0f ? dil::Rect{ full.x, full.y, full.w, h } : full;
    }
    const float l = s.safe_l * s.scale, t = s.safe_t * s.scale, r = s.safe_r * s.scale;
    const float b = std::max(s.safe_b * s.scale, kb);
    const float w = full.w - l - r;
    const float h = full.h - t - b;
    if (w <= 0.0f || h <= 0.0f)
        return full;
    return dil::Rect{ full.x + l, full.y + t, w, h };
}

} // namespace

void AppLoop::draw_frame()
{
    ios::ViewState& vs = ios::state();
    if (in_frame || !owner->screen_ || !vs.configured || vs.fb_w <= 0 || vs.fb_h <= 0)
        return;
    const bool gpu = life != ios::Life::Background;
    if (!gpu)
    {
        // Nothing is drawn in the background: iOS kills an app that touches the GPU there.
        if (!backgrounded_logged)
        {
            backgrounded_logged = true;
            LOGI("in the background: no frames are drawn");
        }
        return;
    }
    backgrounded_logged = false;
    in_frame = true;
    // A touch, a key or a size sets the view's wants_frame (dirty is the other threads' wake): either makes this a
    // full frame (a fast frame reads no input).
    const bool woken = dirty || vs.wants_frame || vs.resized;
    dirty    = false;
    vs.wants_frame = false;
    vs.resized = false;

    if (!metal && (!ios::gl_make_current() || !ios::gl_bind_frame()))
    {
        in_frame = false;
        next     = true;
        return;
    }

    const int    fb_w = vs.fb_w, fb_h = vs.fb_h;
    const double now  = NowSeconds();
    // The wall clock snapped to the display's period, learned from the frames
    // themselves (dil_pacing.h, P13): a loop's own wobble is not an animation's.
    static dil::FramePacer pacer;
    const float  dt   = pacer.step(now);
    last              = now;

    owner->dt_  = dt;
    owner->now_ = now;
    ++owner->frames_;

    dil::set_frame_time(dt, now);
    // Only fast animations asked for this frame -- a spinner turning -- and nothing woke the view or came due: last
    // frame's draw list, with what they move rewritten, instead of building the screen ("Fast frames" in dil.h).
    // Not with a scripted check running. iOS had none: a spinner built the screen at the display's rate
    // (2026-12-14).
    const bool due  = at < dil::kNever && now >= at;
    const bool fast = fast_next && !woken && !due && !owner->per_frame_ && fb_w == fast_fb_w && fb_h == fast_fb_h &&
                      g_opt.clicks.empty() && g_opt.hovers.empty() && g_opt.type_ops.empty() && g_opt.shot.empty() &&
                      first_shown && dil::fast_frame(dt);
    if (!fast)
    {
        dil::run_frame_tasks();

        if (owner->per_frame_)
            owner->per_frame_(*owner, owner->per_frame_ctx_);

        // 1 dp is 1 point: the screen's scale is the density, 160 dpi a point on a 1x display.
        dil::desktop::set_density((int)lround(160.0f * vs.scale));
        dil::desktop::set_insets((int)lround(vs.safe_l * vs.scale), (int)lround(vs.safe_t * vs.scale),
                                 (int)lround(vs.safe_r * vs.scale), (int)lround(vs.safe_b * vs.scale));
        dil::desktop::set_screen(dil::Rect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h });
        dil::set_display(dil::Rect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h });
        dil::desktop::push_screen();
        dil::screen::set_keyboard(vs.keyboard);   // points are dp here

        // --click: a scripted press and release, through the same path the view's touches take, one per two frames
        // from the third.
        if (!g_opt.clicks.empty() && owner->frames_ >= 3 && owner->frames_ % 2 == 1)
        {
            const Options::Step c = g_opt.clicks.front();
            g_opt.clicks.erase(g_opt.clicks.begin());
            const float px = c.x * vs.scale, py = c.y * vs.scale;
            if (c.wheel)
                dil::input::wheel(px, py, 0.0f, c.notches, now, vs.session);
            else
            {
                dil::input::press(0, px, py, now, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f, vs.session);
                dil::input::release(0, px, py, now, dil::PointerDevice::Touch, dil::kLeftButton, vs.session);
            }
            next = true;
        }
        // "k:x,y" among the --type steps is a tap there (points), so a script can put the keyboard away and tap again.
        if (g_opt.clicks.empty() && !g_opt.type_ops.empty() && owner->frames_ >= 6 && g_opt.type_ops.front().compare(0, 2, "k:") == 0)
        {
            float kx = 0, ky = 0;
            sscanf(g_opt.type_ops.front().c_str() + 2, "%f,%f", &kx, &ky);
            g_opt.type_ops.erase(g_opt.type_ops.begin());
            LOGI("tap %.0f,%.0f", (double)kx, (double)ky);
            dil::input::press(0, kx * vs.scale, ky * vs.scale, now, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f, vs.session);
            dil::input::release(0, kx * vs.scale, ky * vs.scale, now + 0.05, dil::PointerDevice::Touch, dil::kLeftButton, vs.session);
            // The view's own touch handling is what asks for the keyboard back: mark it as a touch would.
            ios::note_touch();
            next = true;
        }
        else if (g_opt.clicks.empty() && !g_opt.type_ops.empty() && owner->frames_ >= 6 && ios::ime_target())
        {
            const std::string op = g_opt.type_ops.front();
            g_opt.type_ops.erase(g_opt.type_ops.begin());
            LOGI("keyboard: %s", op.c_str());
            ios::test_text(op);
            next = true;
        }
        if (g_opt.clicks.empty() && !g_opt.hovers.empty() && owner->frames_ >= 3)
        {
            const std::pair<float, float> h = g_opt.hovers.front();
            g_opt.hovers.erase(g_opt.hovers.begin());
            dil::input::hover(h.first * vs.scale, h.second * vs.scale, now, dil::PointerDevice::Mouse, vs.session);
            next = true;
        }
    }

    float cr, cg, cb;
    clear_colour(cr, cg, cb);
    if (metal)
    {
        dil::gpu::NativeWindow nw;
        nw.kind    = dil::gpu::NativeWindow::Kind::Metal;
        nw.surface = ios::metal_layer();
        dil::gpu::set_native_window(nw);
    }
    // P14: Metal draws only what changed, into a retained texture (DIL_NO_PARTIAL=1 turns it off).
    static const bool partial_on = [] {
        const char* v = getenv("DIL_NO_PARTIAL");
        return !(v && *v && *v != '0');
    }();
    if (metal)
        dil::gpu::set_retained(partial_on && g_opt.shot.empty());
    // GL: the viewport and the clear. Metal: the drawable, acquired and cleared; false skips the frame (no
    // drawable in time, a lost device being rebuilt) and asks again shortly.
    if (!dil::gpu::frame_begin(fb_w, fb_h, cr, cg, cb, 1.0f))
    {
        in_frame = false;
        at       = NowSeconds() + 0.03;
        return;
    }

    if (fast)
    {
        // What the fast animations asked of the next frame; `at` stays the last full frame's.
        const dil::FrameWants w = dil::take_frame_wants();
        next      = w.next;
        fast_next = w.fast_only;
        if (w.at < at)
            at = w.at;
    }
    else
    {
        dil::Frame f = dil::begin_fullscreen(dil::desktop::scale(), safe_rect(vs));
        screen().build(f.ctx);
        dil::end(f);

        const dil::FrameWants w = dil::take_frame_wants();
        next      = w.next;
        at        = w.at;
        fast_next = w.fast_only;
        fast_fb_w = fb_w;
        fast_fb_h = fb_h;
        // VoiceOver's tree (I10), and the presses it asked for, as touches on the next frame.
        ios::a11y::update(screen().root());
        for (const dil::Vec2& tp : ios::a11y::take_taps())
        {
            dil::input::press(0, tp.x, tp.y, now, dil::PointerDevice::Touch, dil::kLeftButton, 1.0f, vs.session);
            dil::input::release(0, tp.x, tp.y, now, dil::PointerDevice::Touch, dil::kLeftButton, vs.session);
            next = true;
        }
        if (!g_opt.clicks.empty() || !g_opt.hovers.empty() || !g_opt.type_ops.empty())
            next = true;

        if (dil::layout_check())
        {
            static int logged = 0;
            for (const dil::LayoutMismatch& x : dil::layout_mismatches())
                if (logged++ < 200)
                    LOGI("layout check: item %p: incremental %.1f,%.1f %.1fx%.1f  whole tree %.1f,%.1f %.1fx%.1f",
                         (const void*)x.item, (double)x.incremental.x, (double)x.incremental.y,
                         (double)x.incremental.w, (double)x.incremental.h, (double)x.full.x, (double)x.full.y,
                         (double)x.full.w, (double)x.full.h);
            dil::clear_layout_mismatches();
        }

        // The status bar follows the app's own light or dark: its window colour's luminance (the manifest may fix it).
        {
            const uint32_t bgc = app_ui::Theme::window().u32();
            const float    lum = 0.2126f * (float)(bgc & 0xFF) + 0.7152f * (float)((bgc >> 8) & 0xFF) +
                                 0.0722f * (float)((bgc >> 16) & 0xFF);
            ios::set_status_bar(lum >= 128.0f, DIL_IOS_STATUS_BAR);
        }
    }

    // Theme.desktopScale does not apply: a dp is a point here.

    // P14: what changed since the frame shown last; on Metal only that is drawn when the retained texture
    // holds the frame before.
    static dil::DamageTracker damage;
    {
        bool                all     = false;
        const uint32_t      key     = (uint32_t)(cr * 255.0f) | (uint32_t)(cg * 255.0f) << 8 | (uint32_t)(cb * 255.0f) << 16;
        // A fast frame knows what it changed; a full one hashes the list to find it.
        const dil::ClipRect changed = fast ? damage.known(dil::fast_frame_damage(), all)
                                           : damage.frame(dil::draw_list(), fb_w, fb_h, key, all);
        (void)changed;
        const int           age  = metal && partial_on ? dil::gpu::retained_age() : 0;
        const dil::ClipRect need = damage.for_age(age, all);
        dil::DrawShared&    sh   = dil::draw_shared();
        sh.partial               = metal && !all;
        sh.damage                = need;
        sh.partial_clear         = true;
        dil::gpu::render(dil::draw_list(), fb_w, fb_h);
        sh.partial = false;
    }

    if (!first_shown)
        LOGI("first frame drawn %.1f ms after the app started (%s)", NowMs() - started_ms, metal ? "Metal" : "OpenGL ES");

    if (g_opt.lose_at && owner->frames_ == g_opt.lose_at)
    {
        LOGI("simulating a lost device on frame %d", owner->frames_);
        dil::gpu::simulate_loss();
    }

    // --shot: an idle app draws nothing, so keep drawing until the settled frame that is the picture.
    if (!g_opt.shot.empty())
        next = true;
    if (!g_opt.shot.empty() && ++frames_shot >= g_opt.shot_frames && NowMs() - started_ms >= (double)g_opt.shot_delay_ms)
    {
        std::vector<uint8_t> rgb;
        bool ok = dil::gpu::frame_read_rgb(fb_h, 0, 0, fb_w, fb_h, rgb) && write_bmp(g_opt.shot, fb_w, fb_h, rgb);
        if (ok)
            LOGI("wrote %s (%d x %d px, %s)", g_opt.shot.c_str(), fb_w, fb_h, metal ? "Metal" : "OpenGL ES");
        else
            exit_code = 1;
        quit = true;
        g_opt.shot.clear();
    }

    // Present. A lost device is made again from the next frame.
    if (dil::gpu::owns_present())
    {
        if (!dil::gpu::frame_end())
            next = true;
    }
    else if (!ios::gl_present())
        next = true;
    drawn_tick = ios::loop::ticks();

    if (!first_shown)
    {
        first_shown = true;
        for (const std::string& p : open_args)
            dil::platform::deliver_open_file(p);
        open_args.clear();
    }
    in_frame = false;
}

// Something is owed a frame: input, a size, work from another thread, or the time the last frame asked for.
bool AppLoop::frame_due() const
{
    return dirty || next || ios::state().wants_frame || (at < dil::kNever && NowSeconds() >= at);
}

// The scene's life, mapped like Android's: foreground-active is active, foreground-inactive (the app switcher, a
// call, Control Centre) inactive, background suspended -- the settings flushed on the way out, and one frame built
// (no GPU) so `onSuspended` runs before the process may be killed.
void AppLoop::lifecycle()
{
    if (!owner->screen_)
        return;
    dil::app::State st = dil::app::State::Active;
    if (life == ios::Life::Background)
        st = dil::app::State::Suspended;
    else if (life == ios::Life::Inactive)
        st = dil::app::State::Inactive;
    if (st == dil::app::state())
        return;
    dil::desktop::set_lifecycle(st);
    dirty = true;
    if (st == dil::app::State::Suspended)
    {
        // Settings are on disk (set_lifecycle flushed them); the screen hears it with one frame built, never drawn.
        in_frame = true;
        dil::Frame f = dil::begin_fullscreen(dil::desktop::scale(), safe_rect(ios::state()));
        screen().build(f.ctx);
        dil::end(f);
        in_frame = false;
        LOGI("suspended: settings flushed");
    }
}

// The run loop is about to sleep: draw if a frame is due, then say when to wake.
void AppLoop::tick()
{
    ios::ViewState& vs = ios::state();
    if (g_woken.exchange(false, std::memory_order_acq_rel))
        dirty = true;
    life = vs.life;
    if (vs.resized)
        dirty = true;
    lifecycle();
    // While an animation outruns the display (no display-link tick since the last frame) the frame waits for one;
    // an event's frame is drawn at once.
    const bool paced = next && ios::loop::ticks() == drawn_tick && !dirty && !vs.wants_frame;
    if (frame_due() && !paced)
        draw_frame();
    if (quit)
    {
        // A --shot run is over: leave as the process does when its work is done.
        dil::settings::flush();
        exit(exit_code);
    }
    // An animation: the display link ticks and each tick wakes the loop. A time: a timer. A frame still owed --
    // input that came while the last one waited for a tick -- keeps the link going, or it would wait for good.
    const bool due_again = next || dirty || vs.wants_frame;
    ios::loop::animate(due_again);
    if (life == ios::Life::Background)
    {
        ios::loop::animate(false);
        ios::loop::wake_at(dil::kNever);
    }
    else if (due_again)
        ios::loop::request();
    else
        ios::loop::wake_at(at);
}

//-----------------------------------------------------------------------------
// Application
//-----------------------------------------------------------------------------

Application::~Application() {}

float Application::scale() const { return dil::desktop::scale(); }

Rect Application::safe_area() const { return dil::desktop::safe_area(); }

void Application::request_frame() { wake_loop(); }

// An iOS app may not end itself: Back never closes it and quit() does nothing (decision 6).
void Application::quit() {}

namespace {

// The scene connected: the graphics backend, the fonts and the screen (decision 6).
bool scene_ready()
{
    AppLoop& loop = *g_loop;
    ios::ViewState& vs = ios::state();

    // Metal when the scene found a device (and nothing asked for GL), else OpenGL ES 3.
    {
        const char* env = getenv("DIL_RENDERER");
        const bool want_gl = g_opt.gl || (env && !strcmp(env, "gl"));
        loop.metal = ios::surface() == ios::Surface::Metal && !want_gl;
    }
#ifdef DIL_HAVE_METAL
    if (loop.metal)
    {
        dil::gpu::NativeWindow nw;
        nw.kind    = dil::gpu::NativeWindow::Kind::Metal;
        nw.surface = ios::metal_layer();
        dil::gpu::set_native_window(nw);
        dil::gpu::select(dil::gpu::Api::Metal);
        if (!ios::metal_device() || !dil::gpu::init())
        {
            LOGI("Metal could not be set up (%s): OpenGL ES instead",
                 ios::metal_device() ? "the backend did not start" : "no Metal device");
            loop.metal = false;
        }
    }
#else
    loop.metal = false;
#endif
    if (!loop.metal)
    {
        if (ios::surface() == ios::Surface::Metal && !ios::switch_to_gl())
            return false;
        dil::gpu::select(dil::gpu::Api::OpenGL);
        dil::gpu::set_gl_loader(+[](const char* n) -> void* { return ios::gl_proc(n); });
        if (!ios::gl_make_current() || !ios::gl_bind_frame())
        {
            LOGE("the OpenGL ES context could not be set up");
            return false;
        }
        dil::draw_shared().gl_keep_host_state = false;   // this context is ours alone
        if (!dil::gpu::init())
        {
            LOGE("the graphics context could not be set up");
            return false;
        }
    }
    LOGI("renderer: %s", loop.metal ? "Metal" : "OpenGL ES 3");

    apply_appearance();
    dil::desktop::use_system_fonts(16.0f * vs.scale);
    dil::load_bundled_fonts();

    ios::a11y::attach(ios::root_view());

    // The app's screen, built now: building it is when its `persist property`s are read back, and the settings
    // store is open by here. Never destroyed.
    loop.make_screen();
    loop.dirty = true;
    // DIL_NO_FAST=1: every frame built in full ("Fast frames" in dil.h).
    if (getenv("DIL_NO_FAST"))
        dil::set_fast_frames(false);
    if (!g_opt.orientation.empty())
        ios::request_orientation(g_opt.orientation.c_str());
    return true;
}

} // namespace

int Application::run_(Factory create, FrameFn per_frame, void* per_frame_ctx)
{
    AppLoop& loop = *g_loop;
    loop_          = &loop;
    per_frame_     = per_frame;
    per_frame_ctx_ = per_frame_ctx;
    loop.create    = create;

    ios::Callbacks cb;
    cb.scene_ready = &scene_ready;
    cb.life = [](ios::Life l) {
        if (g_loop)
            g_loop->life = l;
        ios::state().life = l;
#if DIL_INBOUND
        // What the share extension left while the app was away.
        if (l == ios::Life::Active && g_loop && g_loop->first_shown)
            dil::platform::inbound_resume();
#endif
        wake_loop();
    };
#if DIL_INBOUND
    // dil_app(... LINKS / SHARE_IN): a link, or the share extension's hand-off. Before the first frame it is
    // what started the app.
    cb.open_url = [](const std::string& url) {
        if (!dil::platform::inbound_open_url(url))
            dil::platform::deliver_link(url, !(g_loop && g_loop->first_shown));
        wake_loop();
    };
#endif
    cb.appearance = &apply_appearance;
    cb.low_memory = []() {
        LOGI("memory warning: caches trimmed");
        dil::app::low_memory();
    };
    cb.open_files = [](const std::vector<std::string>& paths) {
        // Before the first frame they wait for it; after it they go to the app at once.
        if (g_loop && g_loop->first_shown)
            for (const std::string& p : paths)
                dil::platform::deliver_open_file(p);
        else if (g_loop)
            for (const std::string& p : paths)
                g_loop->open_args.push_back(p);
        wake_loop();
    };

    ios::loop::init(+[]() {
        if (g_loop && g_loop->has_screen())
            g_loop->tick();
    });

    // UIKit takes the thread and does not give it back.
    const bool prefer_metal = !(g_opt.gl);
    extern int g_dil_argc;
    extern char** g_dil_argv;
    return ios::run(g_dil_argc, g_dil_argv, cb, prefer_metal ? ios::Surface::Metal : ios::Surface::GL);
}

//-----------------------------------------------------------------------------
// The entry
//-----------------------------------------------------------------------------

int g_dil_argc = 0;
char** g_dil_argv = nullptr;

struct AppHost
{
    static int enter()
    {
        static AppLoop loop;
        g_loop = &loop;

        // Writing to a vanished socket is an error to handle, not a signal that ends the process.
        signal(SIGPIPE, SIG_IGN);

        // The identity, before anything asks for a directory.
        dil::platform::set_app_id(DIL_IOS_APP_ID);

        static Application self;
        self.started_ms_ = NowMs();
        loop.owner       = &self;
        loop.started_ms  = self.started_ms_;

        dil::set_wake_hook(&wake_loop);
        g_os_log = os_log_create(DIL_IOS_APP_ID, "dil");
#ifndef NDEBUG
        g_opt.log_file = true;
#endif
        if (g_opt.log_file)
            open_log_file();
        dil::set_log_hook(&log_hook);

        // The data directory and the settings store `persist property` keeps its values in.
        const std::string files = dil::platform::files_dir();
        dil::desktop::open_settings(files + "/dil.settings");

        // The assets: dil.assets at the bundle's root, memory-mapped whole (the Linux and Mac map_asset path).
        {
            std::string pak;
            if (NSString* res = NSBundle.mainBundle.resourcePath)
                pak = std::string(res.fileSystemRepresentation) + "/dil.assets";
            int fd = pak.empty() ? -1 : open(pak.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd >= 0)
            {
                struct stat st;
                if (fstat(fd, &st) == 0 && st.st_size > 0)
                {
                    void* m = mmap(nullptr, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
                    if (m != MAP_FAILED)
                        dil::desktop::set_embedded_assets(m, (size_t)st.st_size);
                }
                close(fd);
            }
        }

        dil::desktop::install_platform_hooks();
        dil::platform::set_hooks(&hook_full_screen, &hook_keep_awake);
        dil::platform::ios::install();
        ios::install_ime_hooks();

        // The system's language, followed unless the app chooses one.

        dil::i18n::host_start();
#if DIL_INBOUND
        // LINKS / SHARE_IN: the schemes the command line is checked against.
        dil::platform::inbound_host_start();
#endif

#if DIL_FEATURE_WORK
        // BGTaskScheduler takes its handlers only before the launch ends (D92 stage 4): dil::work's
        // two, which run what the app scheduled when the system starts it in the background.
        dil::work::ios::register_handlers();
#endif

        const int rc = dil_main(self);

        // run() does not come back on iOS; if it did, the settings are on disk.
        dil::settings::flush();
        return rc;
    }
};

} // namespace dil

//-----------------------------------------------------------------------------
// main
//-----------------------------------------------------------------------------

namespace {

void parse_command_line(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--log")                    dil::g_opt.log_file = true;
        else if (a == "--renderer" && i + 1 < argc)
            dil::g_opt.gl = std::string(argv[++i]) == "gl";
        else if (a == "--shot" && i + 1 < argc)
            dil::g_opt.shot = argv[++i];
        else if (a == "--shot-frames" && i + 1 < argc)
            dil::g_opt.shot_frames = atoi(argv[++i]);
        else if (a == "--lose-device" && i + 1 < argc)
            dil::g_opt.lose_at = atoi(argv[++i]);
        else if (a == "--shot-delay" && i + 1 < argc)
            dil::g_opt.shot_delay_ms = atoi(argv[++i]);
        else if (a == "--click" && i + 1 < argc)
        {
            float cx = 0, cy = 0;
            if (sscanf(argv[++i], "%f,%f", &cx, &cy) == 2)
                dil::g_opt.clicks.push_back({ false, cx, cy, 0.0f });
        }
        else if (a == "--wheel" && i + 1 < argc)
        {
            float wx = 0, wy = 0, wn = 0;
            if (sscanf(argv[++i], "%f,%f,%f", &wx, &wy, &wn) == 3)
                dil::g_opt.clicks.push_back({ true, wx, wy, wn });
        }
        else if (a == "--hover" && i + 1 < argc)
        {
            float hx = 0, hy = 0;
            if (sscanf(argv[++i], "%f,%f", &hx, &hy) == 2)
                dil::g_opt.hovers.push_back({ hx, hy });
        }
        else if (a == "--type" && i + 1 < argc)
            dil::g_opt.type_ops.push_back(argv[++i]);
        else if (a == "--orientation" && i + 1 < argc)
            dil::g_opt.orientation = argv[++i];
        else if (a == "--log-input")
        {
            dil::g_opt.log_input = true;
            dil::g_opt.log_file  = true;
        }
        else if (a == "--no-incremental-layout") dil::set_incremental_layout(false);
        else if (a == "--check-layout")          dil::set_layout_check(true);
    }
}

} // namespace

int main(int argc, char** argv)
{
    @autoreleasepool
    {
        parse_command_line(argc, argv);
        dil::g_dil_argc = argc;
        dil::g_dil_argv = argv;
        return dil::AppHost::enter();
    }
}
