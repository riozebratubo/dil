// dil::Application -- the Mac host, as dil_app_linux.cpp is
// Linux's and dil_app_win32.cpp Windows'.
//
//   main -> NSApplication -> an NSWindow with DIL's view -> Metal (CAMetalLayer) or OpenGL 4.1 core -> DIL
//
// The same model as the other hosts: it draws only when something asks. [NSApp run] owns the thread; just before
// the run loop would sleep the Cocoa layer calls frame(), which draws if a frame is due -- an event changed
// something (input, a size, a focus change), work on another thread woke the loop (request_frame(), a
// CFRunLoopSource), or the last frame asked for one (`next`, which runs the display link, or a time `at`, which
// sets a timer). Otherwise the process does nothing at all.
//
// The window and its input are the Cocoa layer's (dil/support/macos/dil_desktop_cocoa.mm): this file is the
// app's -- the loop's decisions, the identity from MacManifest.json (the generated dil_macos_app.h), the data
// directory, the remembered geometry, full screen, the lifecycle and the log.

#include "dil/runtime/dil_pacing.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/debug/dil_inspect.h"
#include "dil/app/dil_app.h"

#include "dil/platform/dil_platform.h"
#include "dil/render/dil_draw.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_settings.h"
#include "dil/runtime/dil_app_window.h"
#include "dil/runtime/dil_window.h"
#include "dil/runtime/dil_windows.h"
#include "dil/support/dil_desktop.h"
#include "dil/support/macos/dil_a11y_cocoa.h"
#include "dil/support/macos/dil_desktop_cocoa.h"
#include "dil/platform/dil_platform_macos.h"
#if DIL_INBOUND
#include "dil/platform/dil_inbound.h"
#endif
#if DIL_FEATURE_WORK || DIL_FEATURE_ALARMS
#include "dil/support/macos/dil_launch_agents.h"
#endif
#if DIL_FEATURE_WORK
#include "dil/work/dil_work_macos.h"
#endif
#if DIL_FEATURE_ALARMS
#include "dil/alarm/dil_alarm_macos.h"
#endif

#import <AppKit/AppKit.h>
#include <os/log.h>

#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#include <stdio.h>
#include <stdlib.h>

// The controls' Theme: the colour behind the window, generated into the app's own namespace.
#ifndef DIL_UI_NS
#define DIL_UI_NS ui
#endif
#include "theme.dil.h"
namespace app_ui = DIL_UI_NS;

// The app's identity, written by dil_app() from MacManifest.json.
#include "dil_macos_app.h"
#ifndef DIL_MACOS_AGENT
#define DIL_MACOS_AGENT 0   // a header generated before the manifest's "agent"
#endif

#define LOGE(...) dil::log_error("dilapp", __VA_ARGS__)
#define LOGI(...) dil::log_info("dilapp", __VA_ARGS__)

namespace mac = dil::desktop::mac;
namespace dhost = dil::desktop::host;

namespace dil {

namespace {

double NowSeconds() { return mac::now_seconds(); }
double NowMs() { return NowSeconds() * 1000.0; }

std::atomic<bool> g_woken{ false };

void wake_loop()
{
    g_woken.store(true, std::memory_order_release);
    mac::loop::request();
}

// Command line, set once by main.
struct Options
{
    bool log_file = false;    // --log: also write ~/Library/Logs/<id>/<id>.log
    bool gl       = false;    // --renderer gl (or DIL_RENDERER=gl): Metal is the default (decision 7)
    bool hidden   = false;    // --hidden: never show the window (tests)
    std::string shot;         // --shot <file.bmp>: write the first settled frame and exit
    int  shot_frames = 6;
    int  lose_at = 0;         // --lose-device <n>: the graphics device fails on frame n (tests recovery)
    int  shot_delay_ms = 0;   // --shot-delay <ms>
    // --click x,y and --wheel x,y,notches (window px), in the order given, one every other frame (tests).
    struct Step { bool wheel; float x, y, notches; };
    std::vector<Step> clicks;
    std::vector<std::pair<float, float>> hovers;   // --hover x,y
    std::vector<std::string> open_args;            // files named on the command line (open-with)
    std::vector<std::string> menus;                // --menu "File/Open": the menu bar's item performed (tests)
    bool log_input = false;   // --log-input
    int  size_w = 0, size_h = 0;   // --size WxH: the window's content in points, nothing remembered (shots)
    // A LaunchAgent's launch (D92 stage 4: dil_launch_agents): dil::work's task, an alarm.
    std::string task, task_data, task_tag;   // --dil-task <name> --dil-task-data <b64> --dil-task-tag <tag>
    bool task_once = false, task_net = false, task_ac = false;   // --dil-task-once / -net / -ac
    int  alarm_id = 0;                       // --dil-alarm <id>
} g_opt;

} // namespace

//-----------------------------------------------------------------------------
// The log (Q5): os_log always, a file for --log or a debug build
//-----------------------------------------------------------------------------

namespace {

FILE*  g_log_file = nullptr;
os_log_t g_os_log = nullptr;

bool log_hook(LogLevel level, const char* tag, const char* text)
{
    static const char* const kNames[] = { "D", "I", "W", "E" };
    static const os_log_type_t kTypes[] = { OS_LOG_TYPE_DEBUG, OS_LOG_TYPE_INFO, OS_LOG_TYPE_DEFAULT, OS_LOG_TYPE_ERROR };
    char line[1200];
    snprintf(line, sizeof line, "%s/%s: %s\n", kNames[(int)level], tag, text);
    // A terminal (or Xcode) sees stderr; Console.app sees the unified log.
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

// ~/Library/Logs/<id>/<id>.log, rolled once it passes a megabyte: the previous run's lines survive as <id>.1.log.
void open_log_file()
{
    const char* home = getenv("HOME");
    const std::string dir = std::string(home ? home : "/tmp") + "/Library/Logs/" DIL_MACOS_APP_ID;
    make_dirs(dir);
    const std::string path = dir + "/" DIL_MACOS_APP_ID ".log";
    const std::string old  = dir + "/" DIL_MACOS_APP_ID ".1.log";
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
    Application*                  owner   = nullptr;
    std::unique_ptr<mac::Display> display;
    mac::Window*                  win     = nullptr;

    bool   dirty = true;
    bool   next  = false;
    double at    = dil::kNever;
    double last  = 0.0;
    bool   in_frame = false;

    // Only fast animations asked for the next frame (dil.h, "Fast frames"), and the size the last full frame
    // was built for.
    bool   fast_next = false;
    int    fast_fb_w = 0, fast_fb_h = 0;

    double started_ms  = 0.0;
    bool   first_shown = false;
    int    frames_shot = 0;

    bool   keep_awake = false;
    bool   quit       = false;
    bool   ended      = false;
    // The system's quit, held while the app's windows are asked to close (cb.quit_asks): until when, in
    // NowSeconds(); 0 when none is.
    double quit_asked_until = 0.0;
    int    exit_code  = 0;
    bool   metal      = false;

    bool   app_active = false;
    bool   app_hidden = false;
    bool   shown      = false;   // the app's window, as dil::app_window last left it

    dil::Component& screen() const { return *owner->screen_; }
    void draw_frame();
    void draw_windows(double now);
    void other_windows(double now);
    bool frame_due() const;
    void save_geometry();
    void lifecycle();
    void tick();
};

namespace {

AppLoop* g_loop = nullptr;

// The settings keys; the store is the one `persist property` uses. Points, the content's top-left from the
// main screen's.
const char* const kGeoX   = "dil.window.x";
const char* const kGeoY   = "dil.window.y";
const char* const kGeoW   = "dil.window.w";
const char* const kGeoH   = "dil.window.h";
const char* const kGeoMax = "dil.window.max";

} // namespace

void AppLoop::save_geometry()
{
    if (!display || !win || !win->configured)
        return;
    int x, y, w, h;
    if (!display->content_frame(x, y, w, h))
        return;   // full screen: the size before it stays
    settings::set_autoflush(false);
    if (!win->maximised)
    {
        settings::set_int(kGeoX, x);
        settings::set_int(kGeoY, y);
        settings::set_int(kGeoW, w);
        settings::set_int(kGeoH, h);
    }
    settings::set_bool(kGeoMax, win->maximised);
    settings::flush();
    settings::set_autoflush(true);
}

// Key window -> active; resigned -> inactive; minimised or hidden -> suspended.
void AppLoop::lifecycle()
{
    if (!win)
        return;
    dil::app::State st = dil::app::State::Active;
    if (app_hidden || win->suspended)
        st = dil::app::State::Suspended;
    else if (!app_active || !win->active)
        st = dil::app::State::Inactive;
    if (st != dil::app::state())
    {
        dil::desktop::set_lifecycle(st);
        if (keep_awake)
            display->set_keep_awake(st == dil::app::State::Active);
        dirty = true;
    }
}

namespace {

void hook_full_screen(bool on)
{
    if (!g_loop || !g_loop->display)
        return;
    g_loop->dirty = true;
    g_loop->display->set_fullscreen(on);
}

void hook_keep_awake(bool on)
{
    if (!g_loop || !g_loop->display)
        return;
    g_loop->keep_awake = on;
    // Held only while both asked for and in the foreground, the rule the other hosts apply.
    g_loop->display->set_keep_awake(on && dil::app::state() == dil::app::State::Active);
}

// F11 is native full screen, as ⌃⌘F is (decision 15).
bool key_filter(int key, int, bool down, bool repeat)
{
    if (key != dil::keys::Key_F11)
        return false;
    if (down && !repeat && g_loop && g_loop->display)
        g_loop->display->set_fullscreen(!g_loop->display->fullscreen());
    return true;
}

// The accent's seven shades (what dil_win32_theme.cpp reads from Windows), by mixing with white and black.
void accent_shades(unsigned accent, unsigned out[7])
{
    const float r = (float)(accent & 0xFF), g = (float)((accent >> 8) & 0xFF), b = (float)((accent >> 16) & 0xFF);
    static const float kMix[7] = { 0.6f, 0.4f, 0.2f, 0.0f, -0.2f, -0.4f, -0.6f };
    for (int i = 0; i < 7; ++i)
    {
        const float k = kMix[i];
        auto ch = [k](float c) -> unsigned {
            const float v = k >= 0.0f ? c + (255.0f - c) * k : c * (1.0f + k);
            return (unsigned)(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v + 0.5f);
        };
        out[i] = 0xFF000000u | (ch(b) << 16) | (ch(g) << 8) | ch(r);
    }
}

void apply_appearance()
{
    const mac::Appearance a = mac::appearance();
    dil::desktop::set_dark(a.dark);
    dil::desktop::set_reduce_motion(a.reduce_motion);
    if (a.accent)
    {
        unsigned shades[7];
        accent_shades(a.accent, shades);
        dil::desktop::set_accent(a.accent);
        dil::desktop::set_accent_palette(shades);
    }
    dil::platform::set_system_24_hour(a.clock_24h ? 1 : 0);
    dil::platform::locale_changed();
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
    // A 24-bit BMP, top row last as the format wants (the Windows host's, byte for byte).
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

} // namespace

void AppLoop::draw_frame()
{
    if (in_frame || !win || win->fb_w <= 0 || win->fb_h <= 0)
        return;
    // Input waiting is drawn now even while a spinner's frame waits for the display link (can_draw_for_input).
    if (!(win->wants_frame ? display->can_draw_for_input() : display->can_draw()))
        return;
    in_frame = true;
    // An event -- a press, a key, a scroll, a resize -- sets the window's wants_frame (dirty is the other threads'
    // wake): either makes this a full frame, as on Linux (a fast frame reads no input).
    bool backend = win->wants_frame;
    for (const dhost::NativeWin* nw : dhost::native_windows())
        backend = backend || (nw->win && nw->win->wants_frame);
    const bool woken = dirty || backend;
    dirty    = false;
    win->wants_frame = false;

    if (!metal && !display->make_current())
    {
        in_frame = false;
        next     = true;
        return;
    }

    const int    fb_w = win->fb_w, fb_h = win->fb_h;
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
    // Only fast animations asked for this frame -- a spinner turning -- and nothing woke the window or came due:
    // last frame's draw list, with what they move rewritten, instead of building the screen ("Fast frames" in
    // dil.h). Not with a scripted check running. The Mac had none: a spinner built the screen at the display's
    // rate (2026-12-14).
    const bool due  = at < dil::kNever && now >= at;
    const bool fast = fast_next && !woken && !due && !owner->per_frame_ && fb_w == fast_fb_w && fb_h == fast_fb_h &&
                      g_opt.clicks.empty() && g_opt.hovers.empty() && g_opt.menus.empty() && g_opt.shot.empty() &&
                      first_shown && dil::fast_frame(dt);
    if (!fast)
    {
        dil::run_frame_tasks();

        if (owner->per_frame_)
            owner->per_frame_(*owner, owner->per_frame_ctx_);

        // 1 dp is 1 point (Q6): the backing scale is the density, 160 dpi a point on a 1x display.
        dil::desktop::set_real_display((int)(96.0f * win->scale + 0.5f));
        dil::desktop::set_screen(dil::Rect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h });
        dil::set_display(dil::Rect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h });
        dil::desktop::push_screen();

        // --menu: the menu bar's item performed, as a click on it, one per frame from the fourth.
        if (!g_opt.menus.empty() && owner->frames_ >= 4)
        {
            const std::string m = g_opt.menus.front();
            g_opt.menus.erase(g_opt.menus.begin());
            LOGI("menu %s: %s", m.c_str(), mac::perform_menu(m) ? "performed" : "not there, or disabled");
            next = true;
        }

        // --click: a scripted press and release, through the same path the view's own events take, one per two
        // frames from the third.
        if (!g_opt.clicks.empty() && owner->frames_ >= 3 && owner->frames_ % 2 == 1)
        {
            const Options::Step c = g_opt.clicks.front();
            g_opt.clicks.erase(g_opt.clicks.begin());
            if (c.wheel)
                win->in.wheel_y += c.notches;
            else
            {
                win->in.changes.push_back({ true, c.x, c.y });
                win->in.changes.push_back({ false, c.x, c.y });
            }
            win->in.x = c.x;
            win->in.y = c.y;
            win->in.valid = true;
            next = true;
        }
        if (g_opt.clicks.empty() && !g_opt.hovers.empty() && owner->frames_ >= 3)
        {
            const std::pair<float, float> h = g_opt.hovers.front();
            g_opt.hovers.erase(g_opt.hovers.begin());
            win->in.x = h.first;
            win->in.y = h.second;
            win->in.valid = true;
            next = true;
        }

        // Which window has the keyboard, for dil::windows (Windows.active()).
        dhost::sync_active(*win);
        // A modal Window that blocks the main window: its pointer is not heard until the Window is gone.
        if (dhost::any_modal_open())
        {
            win->in.changes.clear();
            // What is held when one opens -- a press that opened it, from onPressed or a long
            // press -- would never see its release, cleared with the rest: cancelled instead,
            // as Windows does when EnableWindow(FALSE) takes the capture.
            if (win->held)
                win->in.cancel = true;
        }
        mac::feed_pointer(win->in, win->held, win->at, win->hovering, now);
        if (win->pointer_left)
        {
            win->pointer_left = false;
            if (win->hovering)
            {
                dil::input::leave(now);
                win->hovering = false;
            }
        }
    }

    float cr, cg, cb;
    clear_colour(cr, cg, cb);
    if (metal)
    {
        dil::gpu::NativeWindow nw;
        nw.kind    = dil::gpu::NativeWindow::Kind::Metal;
        nw.surface = display->metal_layer();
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
        dil::Frame f = dil::begin_fullscreen(dil::desktop::scale(), dil::desktop::safe_area());
        screen().build(f.ctx);
        dil::end(f);
        // The shape this frame's hover pass found (MouseArea.cursorShape), while the pointer is over it.
        if (win->pointer_inside)
            mac::show_cursor(dil::input::cursor_shape());

        const dil::FrameWants w = dil::take_frame_wants();
        next      = w.next;
        at        = w.at;
        fast_next = w.fast_only;
        fast_fb_w = fb_w;
        fast_fb_h = fb_h;
        // A declared MenuBar, in the screen's menu bar (decision 10): built again when it reads differently.
        dil::platform::macos::sync_menus();
        // VoiceOver's tree (M9), and the presses it asked for, as clicks on the next frame.
        mac::ax::update(screen().root());
        for (const dil::Vec2& tp : mac::ax::take_taps())
        {
            win->in.changes.push_back({ true, tp.x, tp.y });
            win->in.changes.push_back({ false, tp.x, tp.y });
            next = true;
        }
        if (!g_opt.clicks.empty() || !g_opt.hovers.empty() || !g_opt.menus.empty())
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

        // The title bar follows the app's own light or dark (M7): its window colour's luminance.
        {
            static int was_dark = -1;
            const uint32_t bgc  = app_ui::Theme::window().u32();
            const float    lum  = 0.2126f * (float)(bgc & 0xFF) + 0.7152f * (float)((bgc >> 8) & 0xFF) +
                                  0.0722f * (float)((bgc >> 16) & 0xFF);
            const int dark = lum < 128.0f ? 1 : 0;
            if (dark != was_dark)
            {
                was_dark = dark;
                display->set_dark_titlebar(dark != 0);
            }
        }

        // Theme.desktopScale: how large a dp is against the backing scale (see the Windows host).
        static float asked_factor = -1.0f;
        const float  factor       = (float)app_ui::Theme::desktopScale();
        if (factor != asked_factor)
        {
            asked_factor = factor;
            dil::desktop::set_desktop_factor(factor);
            next = true;
        }

        // ApplicationWindow's minimumWidth and the rest (the UI's dp, points times Theme.desktopScale), on top
        // of the manifest's min_size, as the Windows host's WM_GETMINMAXINFO takes them: told to the window when
        // they or the factor move. (Not yet compiled or run on macOS.)
        {
            static int seen_limits[4] = { -1, -1, -1, -1 };
            const dil::WindowState& mw = dil::main_window();
            const float f = dil::desktop::desktop_factor();
            const int limits[4] = {
                std::max((int)DIL_MACOS_MIN_W, (int)((float)mw.min_width * f + 0.5f)),
                std::max((int)DIL_MACOS_MIN_H, (int)((float)mw.min_height * f + 0.5f)),
                mw.max_width > 0 ? (int)((float)mw.max_width * f + 0.5f) : 0,
                mw.max_height > 0 ? (int)((float)mw.max_height * f + 0.5f) : 0,
            };
            if (!std::equal(limits, limits + 4, seen_limits))
            {
                std::copy(limits, limits + 4, seen_limits);
                display->set_size_limits(limits[0], limits[1], limits[2], limits[3]);
            }

            // ApplicationWindow's title; "" is the manifest's name again (review 2026-11-22c #4).
            static std::string seen_title;
            if (mw.title != seen_title)
            {
                seen_title = mw.title;
                display->set_title(mw.title.empty() ? std::string(DIL_MACOS_APP_NAME) : mw.title);
            }
        }
    }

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
        LOGI("first frame drawn %.1f ms after the app started (%s)", NowMs() - started_ms, metal ? "Metal" : "OpenGL");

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
            LOGI("wrote %s (%d x %d px, %s)", g_opt.shot.c_str(), fb_w, fb_h, metal ? "Metal" : "OpenGL");
        else
            exit_code = 1;
        quit = true;
    }

    // Present. A lost device is made again from the next frame.
    if (dil::gpu::owns_present())
    {
        if (!dil::gpu::frame_end())
            next = true;
    }
    else if (!display->swap())
        next = true;
    display->drawn();

    // The windows of Window elements and popups, each in a frame of its own after the main one: not in a fast
    // frame, which changed nothing in them.
    if (!fast)
        other_windows(now);

    if (!first_shown)
    {
        first_shown = true;
        for (const std::string& p : g_opt.open_args)
        {
            char full[PATH_MAX];
            dil::platform::deliver_open_file(realpath(p.c_str(), full) ? std::string(full) : p);
        }
        g_opt.open_args.clear();
        if (!g_opt.hidden && !dil::app_window::start_hidden())
        {
            display->show();
            shown = true;
        }
        // The app's window for a tray icon or a bar (dil_app_window.h).
        dil::app_window::Hooks hk;
        hk.show = [] {
            if (!g_loop || !g_loop->display)
                return;
            g_loop->display->show();
            g_loop->shown = true;
            g_loop->dirty = true;
            wake_loop();
        };
        hk.hide = [] {
            if (g_loop && g_loop->display)
                g_loop->display->close();
            if (g_loop)
                g_loop->shown = false;
        };
        hk.shown = [] { return g_loop && g_loop->shown; };
        hk.quit  = [] {
            if (g_loop)
            {
                g_loop->quit = true;
                wake_loop();
            }
        };
        dil::app_window::install(hk);
    }
    in_frame = false;
}

// dil::set_window_layout_hook: every other window's tree laid out from inside the screen's build, as
// draw_windows() will lay it out (its scale, its size, its session), so the build's geometry re-sync settles what
// bindings read of it -- in the frame, not a frame after. Laid out in its own frame only, a page just shown in a
// Window drew its buttons' labels above the buttons for a frame (Maczee's settings, Backup and Reset,
// 2026-12-04; dil_app_win32.cpp's, Files, 2026-11-17). draw_windows() lays them out again and paints; that pass
// finds nothing left.
void lay_out_other_windows(const dil::Ctx& c)
{
    if (dhost::native_windows().empty())
        return;
    for (size_t i = 0; i < dhost::native_windows().size(); ++i)
    {
        dhost::NativeWin* nw = dhost::native_windows()[i];
        if (nw->dead || !nw->child || !nw->win || nw->win->fb_w <= 0 || nw->win->fb_h <= 0 || nw->win->suspended)
            continue;
        const dil::Rect r{ 0.0f, 0.0f, (float)nw->win->fb_w, (float)nw->win->fb_h };
        dil::Ctx        wc = c;
        wc.scale   = dhost::native_scale(*nw);
        wc.px      = 1.0f;
        wc.bounds  = r;
        wc.session = nw->session;
        dil::set_display(r);
        dil::overlay::layout(wc);
    }
    dil::set_display(c.bounds);
}

// The other windows, with the screen's draw list kept aside: each one's frame begins the list again, and the
// next fast frame rewrites the screen's (as dil_app_linux.cpp's).
void AppLoop::other_windows(double now)
{
    if (dhost::native_windows().empty())
    {
        draw_windows(now);
        return;
    }
    static dil::DrawList kept;
    std::swap(kept, dil::draw_list());
    draw_windows(now);
    std::swap(kept, dil::draw_list());
}

// Every Window element's and popup's window, each in a frame of its own: its own input session, scale and
// region. Walked by index: a frame may open another.
void AppLoop::draw_windows(double now)
{
    float cr, cg, cb;
    clear_colour(cr, cg, cb);
    for (size_t i = 0; i < dhost::native_windows().size(); ++i)
    {
        dhost::NativeWin* nw = dhost::native_windows()[i];
        dhost::prepare_native_window(*nw);
        // Where it moved to, or how big it is now, is read by the windows already drawn (the main one's x and
        // y): the frame that asks begins here, and begin_region() would take that ask as answered.
        const dil::FrameWants pw = dil::take_frame_wants();
        next = next || pw.next;
        if (pw.next)
            fast_next = false;   // what moves in it is drawn by full frames
        if (pw.at < at)
            at = pw.at;
        if (nw->dead || !nw->child || !nw->win || nw->win->fb_w <= 0 || nw->win->fb_h <= 0 || !nw->child->can_draw())
            continue;
        const bool popup = nw->kind == dhost::NativeWin::Kind::Popup;
        nw->win->wants_frame = false;
        nw->win->resized     = false;
        if (!metal && !nw->child->make_current())
            continue;
        const int fw = nw->win->fb_w, fh = nw->win->fb_h;
        const dil::Rect r{ 0.0f, 0.0f, (float)fw, (float)fh };
        dil::set_display(r);
        dhost::feed_native_window(*nw, now);
        if (metal)
        {
            dil::gpu::NativeWindow gw;
            gw.kind    = dil::gpu::NativeWindow::Kind::Metal;
            gw.surface = display->metal_layer_of(*nw->child);
            dil::gpu::set_native_window(gw);
        }
        // A popup's window is see-through round its content: cleared to nothing.
        if (!dil::gpu::frame_begin(fw, fh, popup ? 0.0f : cr, popup ? 0.0f : cg, popup ? 0.0f : cb, popup ? 0.0f : 1.0f))
            continue;
        dil::Frame wf = dil::begin_region(r, dhost::native_scale(*nw), nw->session);
        wf.ctx.px     = 1.0f;
        wf.app_screen = false;   // a window of its own: no toast drawn here too
        dil::route_input(wf.ctx, *nw->root);
        dil::overlay::layout(wf.ctx);
        dil::end(wf);
        if (!nw->dead && nw->win && nw->win->pointer_inside)
            mac::show_cursor(dil::input::cursor_shape(nw->session));
        // Its frame changed the size it declares (worked out only now -- a width bound to something that
        // changed while it was hidden): applied before the next frame, which nothing else might ask for (as
        // dil_app_win32.cpp's; an app's apps menu kept the old layout's width until the pointer moved).
        if (dhost::native_window_size_pending(*nw))
            next = true;
        const dil::FrameWants fw2 = dil::take_frame_wants();
        next = next || fw2.next;
        if (fw2.next)
            fast_next = false;   // what moves in it is drawn by full frames
        if (fw2.at < at)
            at = fw2.at;
        if (nw->dead || !nw->child)
        {
            if (metal)
                dil::gpu::frame_end();
            continue;
        }
        if (!metal && !dhost::native_window_changed(*nw, dil::draw_list()))
        {
            dhost::native_window_presented(*nw);
            continue;
        }
        dil::gpu::render(dil::draw_list(), fw, fh);
        // --shot: each other window's picture beside the main one's (<shot>.w<n>.bmp), the last frame it drew.
        if (!g_opt.shot.empty())
        {
            std::vector<uint8_t> rgb;
            if (dil::gpu::frame_read_rgb(fh, 0, 0, fw, fh, rgb))
                write_bmp(g_opt.shot + ".w" + std::to_string(i) + ".bmp", fw, fh, rgb);
        }
        if (metal)
            dil::gpu::frame_end();
        // With Metal there is nothing to flush, but a popup's window recasts its shadow here (CocoaChild::swap).
        nw->child->swap();
        dhost::native_window_presented(*nw);
    }
    dhost::reap_native_windows();
    dil::set_display(dil::Rect{ 0.0f, 0.0f, (float)win->fb_w, (float)win->fb_h });
    if (metal)
    {
        dil::gpu::NativeWindow gw;
        gw.kind    = dil::gpu::NativeWindow::Kind::Metal;
        gw.surface = display->metal_layer();
        dil::gpu::set_native_window(gw);
    }
    else
        display->make_current();
}

// Something is owed a frame: input, a size, work from another thread, or the time the last frame asked for.
bool AppLoop::frame_due() const
{
    for (const dhost::NativeWin* nw : dhost::native_windows())
        if (nw->win && nw->win->wants_frame)
            return true;
    return dirty || next || (win && win->wants_frame) || (at < dil::kNever && NowSeconds() >= at);
}

// The run loop is about to sleep: draw if a frame is due, then say when to wake.
void AppLoop::tick()
{
    if (ended)
        return;
    if (g_woken.exchange(false, std::memory_order_acq_rel))
        dirty = true;
    if (win && win->resized)
    {
        win->resized = false;
        dirty        = true;
        save_geometry();
    }
    lifecycle();
    // The user's close (not a quit): the window's onClosing may refuse it, to ask about
    // unsaved work first. What it changed shows next frame.
    if (win && win->close_requested && !quit && !dil::app_window::close_allowed())
    {
        win->close_requested = false;
        dirty                = true;
    }
    // Closing hides it while dil::app_window says so (a tray icon, a bar that keeps running).
    if (win && win->close_requested && !quit && dil::app_window::close_hides())
    {
        win->close_requested = false;
        dil::app_window::hide();
    }
    if (win && win->close_requested)
    {
        // The red button closes the app's one window, and with it the app (a DIL app is its window).
        win->close_requested = false;
        quit = true;
    }
    if (quit && quit_asked_until > 0.0)
    {
        // The app ended itself over the closes the system's quit asked for (its last window went): the
        // quit goes on -- through should_quit, which marks the loop ended; Cocoa ends the process.
        quit_asked_until = 0.0;
        mac::quit_answer(true);
        return;
    }
    if (quit)
    {
        ended = true;
        mac::loop::stop();
        return;
    }
    if (frame_due())
        draw_frame();
    if (quit && quit_asked_until > 0.0)
    {
        quit_asked_until = 0.0;
        mac::quit_answer(true);
        return;
    }
    if (quit)
    {
        ended = true;
        mac::loop::stop();
        return;
    }
    if (quit_asked_until > 0.0)
    {
        // Every window down: the quit goes on. One still up after its moment: it refused (a question of
        // its own is open), and the quit is off.
        if (dil::windows::count() == 0)
        {
            quit_asked_until = 0.0;
            mac::quit_answer(true);
            if (ended)
                return;
        }
        else if (NowSeconds() >= quit_asked_until)
        {
            quit_asked_until = 0.0;
            mac::quit_answer(false);
        }
        else
            dirty = true;   // (frames until then: the closes are done in them)
    }
    // An animation: the display link ticks and each tick wakes the loop. A time: a timer. A frame still owed --
    // input that came while the last one waited for a tick -- keeps the link going, or it would wait for good.
    const bool due_again = next || dirty || frame_due();
    mac::loop::animate(due_again);
    const bool drawable = win && win->wants_frame ? display->can_draw_for_input() : display->can_draw();
    if (due_again && !drawable)
        mac::loop::wake_at(dil::kNever);
    else if (due_again)
        mac::loop::request();
    else
        mac::loop::wake_at(at);
}

//-----------------------------------------------------------------------------
// Application
//-----------------------------------------------------------------------------

Application::~Application() {}

float Application::scale() const { return dil::desktop::scale(); }

Rect Application::safe_area() const { return dil::desktop::safe_area(); }

void Application::request_frame() { wake_loop(); }

void Application::quit()
{
    if (g_loop)
    {
        g_loop->quit = true;
        wake_loop();
    }
}

int Application::run_(Factory create, FrameFn per_frame, void* per_frame_ctx)
{
    AppLoop& loop = *g_loop;
    loop_          = &loop;
    per_frame_     = per_frame;
    per_frame_ctx_ = per_frame_ctx;

    // The app's screen, built now: building it is when its `persist property`s are read back, and the
    // settings store is open by here. Never destroyed.
    screen_ = create();
#if defined(DIL_INSPECT)
    dil::inspect::start(screen_);   // the live inspector
#endif

    loop.dirty = true;
    // DIL_NO_FAST=1: every frame built in full ("Fast frames" in dil.h).
    if (getenv("DIL_NO_FAST"))
        dil::set_fast_frames(false);
    mac::loop::run(+[]() {
        if (g_loop)
            g_loop->tick();
    });
    // Each Window up that is kept between runs (rememberAs), while it still is up.
    dil::windows::save_all();
    // The screen is never destroyed: its onDestruction runs now.
    screen_->dil_quit_(dil::desktop::scale());
    loop.save_geometry();
    loop_ = nullptr;
    return loop.exit_code;
}

//-----------------------------------------------------------------------------
// The entry
//-----------------------------------------------------------------------------

struct AppHost
{
    static int enter()
    {
        static AppLoop loop;
        g_loop = &loop;
        dil::set_window_layout_hook(&lay_out_other_windows);

        // Writing to a vanished socket is an error to handle, not a signal that ends the process.
        signal(SIGPIPE, SIG_IGN);

        // The identity, before anything asks for a directory.
        dil::platform::set_app_id(DIL_MACOS_APP_ID);

        Application self;
        self.started_ms_ = NowMs();
        loop.owner       = &self;
        loop.started_ms  = self.started_ms_;

        dil::set_wake_hook(&wake_loop);
        g_os_log = os_log_create(DIL_MACOS_APP_ID, "dil");
#ifndef NDEBUG
        g_opt.log_file = true;
#endif
        if (g_opt.log_file)
            open_log_file();
        dil::set_log_hook(&log_hook);

#if DIL_FEATURE_WORK
        // A LaunchAgent started the program for dil::work: no window, the task, and out.
        if (!g_opt.task.empty())
        {
            dil::desktop::install_platform_hooks();
            return dil::work::macos::run_task_command(g_opt.task, g_opt.task_data, g_opt.task_tag, g_opt.task_once,
                                                      g_opt.task_net, g_opt.task_ac);
        }
#endif
#if DIL_FEATURE_ALARMS
        // An alarm's agent: the instance running rings it (this launch goes); with none, this launch is
        // the app, its window hidden until the notification's tap asks for it. Else this one serves.
        if (g_opt.alarm_id)
        {
            if (dil::alarm::macos_alarm::launch(g_opt.alarm_id))
                return 0;
        }
        else
            dil::alarm::macos_alarm::install();
#endif

        mac::AppCallbacks cb;
        cb.open_files = [](const std::vector<std::string>& paths) {
            // Before the first frame they wait for it; after it they go to the app at once.
            if (g_loop && g_loop->first_shown)
                for (const std::string& p : paths)
                    dil::platform::deliver_open_file(p);
            else
                for (const std::string& p : paths)
                    g_opt.open_args.push_back(p);
            if (g_loop)
                g_loop->dirty = true;
            mac::activate_app();
        };
#if DIL_INBOUND
        // A link in one of the app's schemes (dil_app LINKS): before the first
        // frame it is the one that started the app.
        cb.open_url = [](const std::string& url) {
            dil::platform::deliver_link(url, !(g_loop && g_loop->first_shown));
            if (g_loop)
                g_loop->dirty = true;
            mac::activate_app();
        };
#endif
        cb.quit_asks = []() -> bool {
            // Every Window up is asked as its close button asks (onClosing may refuse, to ask about work
            // not saved); tick() answers once they are down, or says no when one stays.
            if (!g_loop || g_loop->ended || dil::windows::count() == 0)
                return false;
            dil::windows::close_all();
            g_loop->quit_asked_until = NowSeconds() + 1.0;
            g_loop->dirty            = true;
            mac::loop::request();
            return true;
        };
        cb.should_quit = []() -> bool {
            // Cocoa ends the process once this answers: run_ never returns, so its save_all() is not reached.
            dil::windows::before_quit();
            dil::windows::save_all();
            if (g_loop)
            {
                g_loop->save_geometry();
                g_loop->ended = true;
            }
            dil::desktop::set_lifecycle(dil::app::State::Suspended);
            dil::settings::flush();
            return true;
        };
        cb.active = [](bool on) {
            if (g_loop)
                g_loop->app_active = on;
        };
        cb.hidden = [](bool on) {
            if (g_loop)
                g_loop->app_hidden = on;
        };
        cb.appearance = &apply_appearance;
        cb.menu_item  = [](int id) { dil::platform::macos::menu_item_chosen(id); };
        mac::start_application(DIL_MACOS_APP_NAME, cb, !DIL_MACOS_AGENT);

        // The data directory and the settings store `persist property` keeps its values in.
        const std::string files = dil::platform::files_dir();
        dil::desktop::open_settings(files + "/dil.settings");

        // The assets: Contents/Resources/dil.assets, memory-mapped whole (the Linux map_asset path); beside the
        // executable when it is not in a bundle.
        {
            std::string pak;
            if (NSString* res = NSBundle.mainBundle.resourcePath)
                pak = std::string(res.fileSystemRepresentation) + "/dil.assets";
            int fd = pak.empty() ? -1 : open(pak.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd < 0)
            {
                NSString* exe = NSBundle.mainBundle.executablePath.stringByDeletingLastPathComponent;
                pak = std::string(exe.fileSystemRepresentation) + "/dil.assets";
                fd  = open(pak.c_str(), O_RDONLY | O_CLOEXEC);
            }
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
        dhost::set_key_filter(&key_filter);
        apply_appearance();

        // The window: the manifest's default size (points; Q7: clamped to 80 % of the visible frame), or the
        // remembered geometry when it is still on a screen.
        mac::WindowSpec spec;
        spec.title  = DIL_MACOS_APP_NAME;
        spec.min_w  = DIL_MACOS_MIN_W;
        spec.min_h  = DIL_MACOS_MIN_H;
        {
            NSRect vf = NSScreen.mainScreen ? NSScreen.mainScreen.visibleFrame : NSMakeRect(0, 0, 1280, 800);
            spec.width  = std::min(DIL_MACOS_DEFAULT_W, (int)(vf.size.width * 0.8));
            spec.height = std::min(DIL_MACOS_DEFAULT_H, (int)(vf.size.height * 0.8));
            spec.width  = std::max(spec.width, DIL_MACOS_MIN_W);
            spec.height = std::max(spec.height, DIL_MACOS_MIN_H);
        }
        spec.transparent_titlebar = DIL_MACOS_TITLEBAR_TRANSPARENT != 0;
        spec.hidden = g_opt.hidden;
        spec.maximised = settings::get_bool(kGeoMax, false);
        const int rw = settings::get_int(kGeoW, 0), rh = settings::get_int(kGeoH, 0);
        const int rx = settings::get_int(kGeoX, -100000), ry = settings::get_int(kGeoY, -100000);

        // Metal unless asked for GL (--renderer gl, DIL_RENDERER=gl), or Metal cannot start.
        {
            const char* env = getenv("DIL_RENDERER");
            loop.metal = !(g_opt.gl || (env && !strcmp(env, "gl")));
#ifndef DIL_HAVE_METAL
            loop.metal = false;
#endif
        }
        spec.surface = loop.metal ? mac::Surface::Metal : mac::Surface::GL;

        loop.display = mac::create_display();
        if (g_opt.size_w > 0 && g_opt.size_h > 0)
        {
            spec.width     = g_opt.size_w;
            spec.height    = g_opt.size_h;
            spec.maximised = false;
        }
        else if (rw >= DIL_MACOS_MIN_W && rh >= DIL_MACOS_MIN_H)
        {
            spec.width  = rw;
            spec.height = rh;
            if (loop.display->on_a_screen(rx, ry, rw, rh))
            {
                spec.placed = true;
                spec.x = rx;
                spec.y = ry;
            }
        }
        // Metal first (decision 7); OpenGL when there is no Metal device (a virtual machine), the layer cannot be
        // made, or the backend will not start.
        bool opened = loop.display->open(spec);
#ifdef DIL_HAVE_METAL
        if (opened && loop.metal)
        {
            dil::gpu::NativeWindow nw;
            nw.kind    = dil::gpu::NativeWindow::Kind::Metal;
            nw.surface = loop.display->metal_layer();
            dil::gpu::set_native_window(nw);
            dil::gpu::select(dil::gpu::Api::Metal);
            if (!loop.display->metal_device() || !dil::gpu::init())
            {
                LOGI("Metal could not be set up (%s): OpenGL instead",
                     loop.display->metal_device() ? "the backend did not start" : "no Metal device");
                opened = false;
            }
        }
#endif
        if (!opened && loop.metal)
        {
            loop.metal   = false;
            spec.surface = mac::Surface::GL;
            loop.display.reset();
            loop.display = mac::create_display();
            opened = loop.display->open(spec);
        }
        if (!opened)
        {
            LOGE("no window could be opened");
            return 1;
        }
        loop.win = &loop.display->window();
        if (!loop.metal)
        {
            dil::gpu::select(dil::gpu::Api::OpenGL);
            static mac::Display* s_d = nullptr;
            s_d = loop.display.get();
            dil::gpu::set_gl_loader(+[](const char* n) -> void* { return s_d->gl_proc(n); });
            dil::draw_shared().gl_keep_host_state = false;   // this context is ours alone
            loop.display->make_current();
            if (!dil::gpu::init())
            {
                LOGE("the graphics context could not be set up");
                return 1;
            }
        }

        dil::desktop::use_system_fonts(16.0f * dil::desktop::scale());
        dil::font::set_default_scale(dil::desktop::scale());   // ...and with the display from here on
        dil::load_bundled_fonts();

        mac::install_ime_hooks();
        mac::ax::attach(loop.display->ns_view());
        dil::platform::macos::install(loop.display.get());
        // Window elements and popups in windows of their own (child windows: the Windows model).
        dhost::install_window_elements(loop.display.get(),
                                       +[]() -> float { return g_loop && g_loop->win ? g_loop->win->scale : 1.0f; },
                                       +[]() { mac::loop::request(); });

        loop.app_active = true;
        dil::desktop::set_lifecycle(dil::app::State::Active);

        // The system's language, followed unless the app chooses one.

        dil::i18n::host_start();
#if DIL_INBOUND
        // LINKS / SHARE_IN: the schemes the command line is checked against.
        dil::platform::inbound_host_start();
#endif

        const int rc = dil_main(self);

        // Teardown: the settings are on disk, the key/pointer state is dropped.
        dil::settings::flush();
        loop.display.reset();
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
        else if (a == "--hidden")            dil::g_opt.hidden = true;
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
        else if (a == "--size" && i + 1 < argc)
            sscanf(argv[++i], "%dx%d", &dil::g_opt.size_w, &dil::g_opt.size_h);
        else if (a == "--menu" && i + 1 < argc)
            dil::g_opt.menus.push_back(argv[++i]);
        else if (a == "--hover" && i + 1 < argc)
        {
            float hx = 0, hy = 0;
            if (sscanf(argv[++i], "%f,%f", &hx, &hy) == 2)
                dil::g_opt.hovers.push_back({ hx, hy });
        }
        else if (a == "--log-input")
        {
            dil::g_opt.log_input = true;
            dil::g_opt.log_file  = true;
        }
        else if (a == "--no-incremental-layout") dil::set_incremental_layout(false);
        else if (a == "--check-layout")          dil::set_layout_check(true);
        else if (a == "--dil-task" && i + 1 < argc)       dil::g_opt.task = argv[++i];
        else if (a == "--dil-task-data" && i + 1 < argc)  dil::g_opt.task_data = argv[++i];
        else if (a == "--dil-task-tag" && i + 1 < argc)   dil::g_opt.task_tag = argv[++i];
        else if (a == "--dil-task-once")                  dil::g_opt.task_once = true;
        else if (a == "--dil-task-net")                   dil::g_opt.task_net = true;
        else if (a == "--dil-task-ac")                    dil::g_opt.task_ac = true;
        else if (a == "--dil-alarm" && i + 1 < argc)      dil::g_opt.alarm_id = atoi(argv[++i]);
        // What Xcode and LaunchServices add: -NSDocumentRevisionsDebugMode YES, -psn_0_1234 (old macOS).
        else if (a.compare(0, 2, "-N") == 0 || a.compare(0, 5, "-psn_") == 0)
        {
            if (a.compare(0, 2, "-N") == 0 && i + 1 < argc)
                ++i;
        }
        else if (!a.empty() && a[0] != '-')
            dil::g_opt.open_args.push_back(a);
    }
}

} // namespace

int main(int argc, char** argv)
{
    @autoreleasepool
    {
#if DIL_FEATURE_WORK || DIL_FEATURE_ALARMS
        // A launch by one of the app's LaunchAgents hands over to a copy of itself and ends, so that
        // the copy may unload a one-shot agent (dil_launch_agents.h).
        dil::launch_agents::leave_job(argc, argv);
#endif
        parse_command_line(argc, argv);
        return dil::AppHost::enter();
    }
}
