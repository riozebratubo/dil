// dil::Application -- the Linux host, as dil_app_win32.cpp is
// Windows' and dil_app_android.cpp the phone's.
//
//   main -> a Wayland (or X11) window -> EGL -> desktop GL 3.3 / GLES 3 -> DIL
//
// The same model as the other hosts: it draws only when something asks. A frame is due when an event
// changed something (input, a size, a focus change), when work finished on another thread woke the loop
// (an eventfd), or when the last frame asked for one (`next`, or a time `at`); otherwise one poll() waits on
// the display's fd, the wake fd and the key-repeat timer, and the process does nothing at all.
//
// The window and its input are the display backend's (dil/support/linux/dil_desktop_wayland.cpp, and
// the X11 one): this file is the app's -- the loop, the identity from LinuxManifest.json (the generated
// dil_linux_app.h), the data directory, the remembered geometry, full screen and the log.

#include "dil/runtime/dil_pacing.h"
#include "dil/runtime/dil_local_path.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/debug/dil_inspect.h"
#include "dil/app/dil_app.h"

#include "dil/platform/dil_platform.h"
#include "dil/platform/dil_platform_linux.h"
#if DIL_FEATURE_WORK
#include "dil/work/dil_work_linux.h"
#endif
#if DIL_FEATURE_ALARMS
#include "dil/alarm/dil_alarm_linux.h"
#endif
#if DIL_FEATURE_NOTIFICATIONS
#include "dil/notify/dil_notify_linux.h"
#endif
#if DIL_INBOUND
#include "dil/platform/dil_inbound.h"
#endif
#include "dil/render/dil_draw.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_app_window.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_settings.h"
#include "dil/runtime/dil_window.h"
#include "dil/runtime/dil_windows.h"
#include "dil/support/dil_desktop.h"
#include "dil/support/linux/dil_desktop_linux.h"
#include "dil/support/linux/dil_egl.h"
#include "dil/support/linux/dil_windows_linux.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <string>
#include <vector>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

// The controls' Theme: the colour behind the window, generated into the app's own namespace.
#ifndef DIL_UI_NS
#define DIL_UI_NS ui
#endif
#include "theme.dil.h"
namespace app_ui = DIL_UI_NS;

// The app's identity, written by dil_app() from LinuxManifest.json.
#include "dil_linux_app.h"

#define LOGE(...) dil::log_error("dilapp", __VA_ARGS__)
#define LOGI(...) dil::log_info("dilapp", __VA_ARGS__)

namespace lx = dil::desktop::lx;

namespace dil {

namespace {

double NowSeconds() { return lx::now_seconds(); }
double NowMs() { return NowSeconds() * 1000.0; }

// The wake fd: signalled by request_frame() from any thread (the counterpart of the Windows event and
// of ALooper_wake).
int               g_wake_fd = -1;
std::atomic<bool> g_woken{ false };

void wake_loop()
{
    g_woken.store(true, std::memory_order_release);
    if (g_wake_fd >= 0)
    {
        const uint64_t one = 1;
        ssize_t        r   = write(g_wake_fd, &one, sizeof one);
        (void)r;
    }
}

// The desktop's services over D-Bus: portals, secrets, single instance.
dil::platform::linuxsvc::Services g_svc;
bool                              g_svc_running = false;

// Command line, set once by main.
struct Options
{
    bool log_file = false;    // --log: also write $XDG_STATE_HOME/<id>/logs
    bool vulkan   = false;    // --renderer vulkan (or DIL_RENDERER=vulkan): GL stays the default
    bool hidden   = false;    // --hidden: never show the window (tests)
    std::string shot;         // --shot <file.bmp>: write the first settled frame and exit
    int  shot_frames = 6;
    int  lose_at = 0;         // --lose-device <n>: the graphics device fails on frame n (tests recovery)
    int  shot_delay_ms = 0;   // --shot-delay <ms>: not before this long after the app started (tests that type first)
    std::vector<std::pair<float, float>> clicks;   // --click x,y: client px, one every few frames (tests)
    std::vector<std::pair<float, float>> hovers;   // --hover x,y: the pointer moved there, no button (tests)
    std::string open_arg;     // a file passed on the command line (open-with)
    std::string backend;      // --backend wayland|x11
    bool log_input = false;   // --log-input
    int  desktop_entry = 0;   // --install-desktop (1) / --uninstall-desktop (-1): the launcher entry, then exit
    // A systemd user timer's launch (D92 stage 4: dil_user_timers): dil::work's task, a scheduled
    // notification, an alarm.
    std::string task, task_data, task_tag;   // --dil-task <name> --dil-task-data <b64> --dil-task-tag <tag>
    bool task_once = false;                  // --dil-task-once
    bool task_net  = false;                  // --dil-task-net
    int  notify_due = 0;                     // --dil-notify-due <id>
    int  alarm_id   = 0;                     // --dil-alarm <id>
} g_opt;

} // namespace

//-----------------------------------------------------------------------------
// The log
//-----------------------------------------------------------------------------

namespace {

FILE* g_log_file = nullptr;

bool log_hook(LogLevel level, const char* tag, const char* text)
{
    static const char* const kNames[] = { "D", "I", "W", "E" };
    char line[1200];
    snprintf(line, sizeof line, "%s/%s: %s\n", kNames[(int)level], tag, text);
    fputs(line, stderr);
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

// $XDG_STATE_HOME/<id>/logs/<id>.log (default ~/.local/state), rolled once it passes a megabyte: the previous
// run's lines survive as <id>.1.log.
void open_log_file()
{
    const char* state = getenv("XDG_STATE_HOME");
    const char* home  = getenv("HOME");
    std::string base  = state && *state ? state : (std::string(home ? home : "/tmp") + "/.local/state");
    const std::string dir = base + "/" + DIL_LINUX_APP_ID + "/logs";
    make_dirs(dir);
    const std::string path = dir + "/" DIL_LINUX_APP_ID ".log";
    const std::string old  = dir + "/" DIL_LINUX_APP_ID ".1.log";
    struct stat st;
    if (stat(path.c_str(), &st) == 0 && st.st_size > (1 << 20))
        rename(path.c_str(), old.c_str());
    g_log_file = fopen(path.c_str(), "ab");
}

} // namespace


//-----------------------------------------------------------------------------
// The launcher entry: only on request
//-----------------------------------------------------------------------------

namespace {

bool copy_file(const std::string& from, const std::string& to)
{
    FILE* in = fopen(from.c_str(), "rb");
    if (!in)
        return false;
    FILE* out = fopen(to.c_str(), "wb");
    if (!out)
    {
        fclose(in);
        return false;
    }
    char   buf[65536];
    size_t n;
    bool   ok = true;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
        ok = ok && fwrite(buf, 1, n, out) == n;
    fclose(in);
    return fclose(out) == 0 && ok;
}

std::string exe_dir()
{
    char    exe[4096] = {};
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    std::string dir = n > 0 ? std::string(exe, (size_t)n) : std::string(".");
    const size_t cut = dir.find_last_of('/');
    return cut == std::string::npos ? std::string(".") : dir.substr(0, cut);
}

// --install-desktop writes <id>.desktop under $XDG_DATA_HOME/applications, Exec pointing at the AppImage
// ($APPIMAGE, which the runtime sets) or at this binary, and the hicolor icons beside it; --uninstall-desktop
// takes them away. An app never does this on its own.
int desktop_entry(bool install)
{
    const char* dh   = getenv("XDG_DATA_HOME");
    const char* home = getenv("HOME");
    const std::string data = dh && *dh ? dh : std::string(home ? home : "/tmp") + "/.local/share";
    const std::string id   = DIL_LINUX_APP_ID;
    const std::string entry = data + "/applications/" + id + ".desktop";
    static const int kSizes[] = { 16, 22, 24, 32, 48, 64, 96, 128, 192, 256, 384, 512 };
    if (!install)
    {
        unlink(entry.c_str());
        for (int n : kSizes)
        {
            char p[64];
            snprintf(p, sizeof p, "%dx%d", n, n);
            unlink((data + "/icons/hicolor/" + p + "/apps/" + id + ".png").c_str());
        }
        printf("removed %s\n", entry.c_str());
        return 0;
    }
    const std::string dir = exe_dir();
    // The .desktop file: beside the binary (the folder) or under usr/share (the AppImage).
    std::string src = dir + "/" + id + ".desktop";
    struct stat st;
    if (stat(src.c_str(), &st) != 0)
        src = dir + "/../share/applications/" + id + ".desktop";
    FILE* f = fopen(src.c_str(), "rb");
    if (!f)
    {
        fprintf(stderr, "no %s.desktop beside the program\n", id.c_str());
        return 1;
    }
    std::string text;
    char        buf[4096];
    size_t      n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        text.append(buf, n);
    fclose(f);
    const char* appimage = getenv("APPIMAGE");
    char        self[4096] = {};
    ssize_t     sl = readlink("/proc/self/exe", self, sizeof self - 1);
    const std::string target = appimage && *appimage ? appimage : std::string(self, sl > 0 ? (size_t)sl : 0);
    // Exec=<id> [%F] -> Exec="<path>" [%F]
    std::string out;
    size_t      pos = 0;
    while (pos < text.size())
    {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos)
            eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        if (line.compare(0, 5, "Exec=") == 0)
        {
            const size_t sp = line.find(' ');
            line = "Exec=\"" + target + "\"" + (sp == std::string::npos ? std::string() : line.substr(sp));
        }
        else if (line.compare(0, 8, "TryExec=") == 0)
            line = "TryExec=" + target;
        out += line + "\n";
        pos = eol + 1;
    }
    make_dirs(data + "/applications");
    if (FILE* o = fopen(entry.c_str(), "wb"))
    {
        fwrite(out.data(), 1, out.size(), o);
        fclose(o);
    }
    else
    {
        fprintf(stderr, "cannot write %s\n", entry.c_str());
        return 1;
    }
    int icons = 0;
    for (int sz : kSizes)
    {
        char p[64];
        snprintf(p, sizeof p, "%dx%d", sz, sz);
        const std::string a = dir + "/icons/hicolor/" + p + "/apps/" + id + ".png";
        const std::string b = dir + "/../share/icons/hicolor/" + p + "/apps/" + id + ".png";
        const std::string from = stat(a.c_str(), &st) == 0 ? a : b;
        if (stat(from.c_str(), &st) != 0)
            continue;
        const std::string to_dir = data + "/icons/hicolor/" + p + "/apps";
        make_dirs(to_dir);
        icons += copy_file(from, to_dir + "/" + id + ".png") ? 1 : 0;
    }
    printf("installed %s (%d icon sizes); Exec=%s\n", entry.c_str(), icons, target.c_str());
    return 0;
}

} // namespace

//-----------------------------------------------------------------------------
// The loop's state
//-----------------------------------------------------------------------------

struct AppLoop
{
    Application*                 owner   = nullptr;
    std::unique_ptr<lx::Display> display;
    lx::Window*                  win     = nullptr;

    bool   dirty = true;
    bool   others_drew = false;   // a window of a Window element or a popup was drawn since the main one's last frame
    bool   next  = false;
    double at    = dil::kNever;
    double last  = 0.0;
    bool   in_frame = false;
    // While a frame is owed and cannot be drawn -- a hidden or minimised
    // Wayland window gets no frame callbacks, a window may have no size yet --
    // the frame tasks still run (dil::after timers, dil::net completions, a
    // Player's end of track, a server's sockets): this is when the soonest of
    // their timers is due. kNever otherwise.
    double task_at = dil::kNever;
    // A frame that changed nothing on screen is not swapped, and the swap (its
    // frame callback) is what held the loop to the display: an animation nobody
    // can see then rebuilt the screen back to back. So a skipped frame that
    // wants the next holds it for a refresh period (see the Android host).
    double hold_until = 0.0;
    bool   held() const { return hold_until > 0.0 && NowSeconds() < hold_until; }
    // Only fast animations asked for the next frame (dil.h, "Fast frames"),
    // and the size the last full frame was built for.
    bool   fast_next = false;
    int    fast_fb_w = 0, fast_fb_h = 0;

    double started_ms  = 0.0;
    bool   first_shown = false;
    int    frames_shot = 0;

    bool   keep_awake = false;
    bool   quit       = false;
    int    exit_code  = 0;

    // Full screen: the window's own state is the compositor's; this is what was asked.
    bool   full = false;

    dil::Component& screen() const { return *owner->screen_; }
    void draw_frame();
    void tasks_only();
    void draw_windows(double now);
    void other_windows(double now, bool fast);
    int  sleep_ms(int repeat_ms) const;
    bool frame_due() const;
    void save_geometry();
};

namespace {

AppLoop* g_loop = nullptr;
bool     g_shown = false;   // the app's window, as dil::app_window last left it

// The settings keys; the store is the one `persist property` uses.
const char* const kGeoW   = "dil.window.w";
const char* const kGeoH   = "dil.window.h";
const char* const kGeoMax = "dil.window.max";

} // namespace

// Wayland tells a client neither where its window is nor lets it set that, so only the size (logical px)
// and the maximised state are remembered; X11 would remember the position too (decision, "Data").
void AppLoop::save_geometry()
{
    if (!win || !win->configured || win->fullscreen)
        return;
    settings::set_autoflush(false);
    if (!win->maximised)
    {
        settings::set_int(kGeoW, win->logical_w);
        settings::set_int(kGeoH, win->logical_h);
    }
    settings::set_bool(kGeoMax, win->maximised);
    settings::flush();
    settings::set_autoflush(true);
}

namespace {

void hook_full_screen(bool on)
{
    if (!g_loop || !g_loop->display)
        return;
    g_loop->full  = on;
    g_loop->dirty = true;
    g_loop->display->set_fullscreen(on);
}

void hook_keep_awake(bool on)
{
    if (!g_loop || !g_loop->display)
        return;
    g_loop->keep_awake = on;
    // Held only while both asked for and in the foreground, the rule the other hosts apply.
    const bool hold = on && dil::app::state() == dil::app::State::Active;
    if (g_svc_running)
        g_svc.set_keep_awake(hold, "DIL app");
    g_loop->display->set_keep_awake(hold);
}

// F11 is the host's own: full screen (decision on Back and full screen).
bool key_filter(int key, int, bool down, bool repeat)
{
    if (key != dil::keys::Key_F11)
        return false;
    if (down && !repeat)
        dil::platform::set_full_screen(!dil::platform::full_screen());
    return true;
}

} // namespace

//-----------------------------------------------------------------------------
// The frame
//-----------------------------------------------------------------------------

// A frame is owed but cannot be drawn: what arrived off the frame thread runs
// anyway, and the frame stays owed for when the window can draw again. Before,
// a Wayland window that was hidden or minimised ran none of it until it was
// shown -- timers, network replies and a Player's next track all waited
// (review 2026-11-04; the Windows host spun a core in the same state).
void AppLoop::tasks_only()
{
    in_frame = true;
    const double now = NowSeconds();
    dil::set_frame_time(0.0f, now);
    dil::run_frame_tasks();
    const dil::FrameWants w = dil::take_frame_wants();
    task_at = w.at;
    // A task asking for "the next frame" is looked at again a period later.
    if (w.next && now + 1.0 / 60.0 < task_at)
        task_at = now + 1.0 / 60.0;
    in_frame = false;
}

void AppLoop::draw_frame()
{
    if (in_frame || !win)
        return;
    // Input waiting is drawn now even while a spinner's frame waits for the compositor (can_draw_for_input).
    if (win->fb_w <= 0 || win->fb_h <= 0 || !(win->wants_frame ? display->can_draw_for_input() : display->can_draw()))
    {
        tasks_only();
        return;
    }
    task_at  = dil::kNever;   // a full frame runs the tasks itself
    in_frame = true;
    // The backend's own wants_frame wakes it too: on Linux an event -- a press, a key, a scroll, a resize --
    // only sets it (dirty is the other threads' wake), and a fast frame reads no input and draws no other
    // window. Left out, a spinner turning (an app's toolbar, for as long as it scans) made every frame
    // fast, and the window took no input at all until it stopped (2026-12-13, Wayland).
    bool backend = win->wants_frame;
    for (const lx::NativeWin* nw : lx::native_windows())
        backend = backend || (nw->win && nw->win->wants_frame);
    const bool woken = dirty || backend;
    dirty            = false;
    win->wants_frame = false;

    if (!dil::gpu::owns_present() && !display->make_current())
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
    // Only fast animations asked for this frame -- a spinner turning -- and
    // nothing woke the window or came due: last frame's draw list, with what
    // they move rewritten, instead of building the screen ("Fast frames" in
    // dil.h). Not with a scripted check running.
    const bool due  = at < dil::kNever && now >= at;
    const bool fast = fast_next && !woken && !due && !owner->per_frame_ && fb_w == fast_fb_w &&
                      fb_h == fast_fb_h && g_opt.clicks.empty() &&
                      g_opt.hovers.empty() && g_opt.shot.empty() && dil::fast_frame(dt);
    float bar = 0.0f;
    if (!fast)
    {
        dil::run_frame_tasks();

        if (owner->per_frame_)
            owner->per_frame_(*owner, owner->per_frame_ctx_);

        // The output's scale is the density: 96 dpi at 100 %, 120 at 125 %, 192 at 200 %.
        const int dpi = (int)(96.0f * win->scale + 0.5f);
        dil::desktop::set_real_display(dpi);
        // DIL's own title bar, when the window has no frame from elsewhere, takes the top of the window.
        bar = (float)display->titlebar_height();
        dil::desktop::set_screen(dil::Rect{ 0.0f, bar, (float)fb_w, (float)fb_h - bar });
        dil::set_display(dil::Rect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h });
        dil::desktop::push_screen();

        // --click: a scripted press and release, through the same path the window's own pointer events take,
        // one per two frames from the third.
        if (!g_opt.clicks.empty() && owner->frames_ >= 3 && owner->frames_ % 2 == 1)
        {
            const std::pair<float, float> c = g_opt.clicks.front();
            g_opt.clicks.erase(g_opt.clicks.begin());
            win->in.changes.push_back({ true, c.first, c.second });
            win->in.changes.push_back({ false, c.first, c.second });
            win->in.x = c.first;
            win->in.y = c.second;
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

        if (win->pointer_left)
        {
            win->pointer_left = false;
            if (win->hovering)
            {
                dil::input::leave(now);
                win->hovering = false;
            }
        }
        // Which window has the keyboard, for dil::windows (Windows.active()).
        lx::sync_active(*win);
        // A modal Window that blocks the main window: its pointer is not heard until the Window is gone.
        if (lx::any_modal_open())
        {
            win->in.changes.clear();
            // What is held when one opens -- a press that opened it, from onPressed or a long
            // press -- would never see its release, cleared with the rest: cancelled instead,
            // as Windows does when EnableWindow(FALSE) takes the capture.
            if (win->held)
                win->in.cancel = true;
        }
        lx::feed_pointer(win->in, win->held, win->at, win->hovering, now);
    }

    const uint32_t bg = app_ui::Theme::window().u32();   // 0xAABBGGRR
    // P14: partial redraw unless DIL_NO_PARTIAL=1. GL draws only what changed into
    // a buffer whose age EGL reports; Vulkan into its retained target (dil::gpu::set_retained).
    static const bool partial_on = [] {
        const char* v = getenv("DIL_NO_PARTIAL");
        return !(v && *v && *v != '0');
    }();
    const bool vk = dil::gpu::owns_present();
    if (vk)
        dil::gpu::set_retained(partial_on);
    // Vulkan: the swapchain image, acquired and cleared; false skips the frame (a swapchain being remade, a lost
    // device being rebuilt) and asks again shortly. GL: after the build, once the damage is known.
    if (vk && !dil::gpu::frame_begin(fb_w, fb_h, (float)(bg & 0xFF) / 255.0f, (float)((bg >> 8) & 0xFF) / 255.0f,
                                     (float)((bg >> 16) & 0xFF) / 255.0f, 1.0f))
    {
        in_frame = false;
        at       = NowSeconds() + 0.03;
        return;
    }

    if (fast)
    {
        // What the fast animations asked of the next frame; `at` stays the
        // last full frame's.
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
        // The shape this frame's hover pass found (MouseArea.cursorShape).
        display->show_cursor(*win, dil::input::cursor_shape());

        const dil::FrameWants w = dil::take_frame_wants();
        next      = w.next;
        at        = w.at;
        fast_next = w.fast_only;
        fast_fb_w = fb_w;
        fast_fb_h = fb_h;
        // Scripted input (--click, --hover) waits for frames that an idle app would not draw.
        if (!g_opt.clicks.empty() || !g_opt.hovers.empty())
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

        // Theme.desktopScale: how large a dp is against the output's scale (see the Windows host).
        static float asked_factor = -1.0f;
        const float  factor       = (float)app_ui::Theme::desktopScale();
        if (factor != asked_factor)
        {
            asked_factor = factor;
            dil::desktop::set_desktop_factor(factor);
            next = true;
        }

        // ApplicationWindow's minimumWidth and the rest (the UI's dp, logical px times Theme.desktopScale),
        // on top of the manifest's min_size, as the Windows host's WM_GETMINMAXINFO takes them: told to the
        // backend when they or the factor move. (Not yet compiled or run on Linux.)
        {
            static int seen_limits[4] = { -1, -1, -1, -1 };
            const dil::WindowState& mw = dil::main_window();
            const float f = dil::desktop::desktop_factor();
            const int limits[4] = {
                std::max((int)DIL_LINUX_MIN_W, (int)((float)mw.min_width * f + 0.5f)),
                std::max((int)DIL_LINUX_MIN_H, (int)((float)mw.min_height * f + 0.5f)),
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
                display->set_title(mw.title.empty() ? std::string(DIL_LINUX_APP_NAME) : mw.title);
            }
        }
    }

    if (!fast && bar > 0.0f)
        display->draw_titlebar(dil::draw_list(), bg);

    // P14: what changed since the frame shown last, and what the buffer about to be drawn lacks.
    static dil::DamageTracker damage;
    if (win->uncovered)
    {
        // What is on the screen is not the frame shown last.
        win->uncovered = false;
        damage.reset();
    }
    bool                      all     = false;
    const dil::ClipRect       changed = fast ? damage.known(dil::fast_frame_damage(), all)
                                             : damage.frame(dil::draw_list(), fb_w, fb_h, bg, all);
    const bool                shooting = !g_opt.shot.empty();
    // This frame is drawn whole, and shown, however little changed, when another window's surface was drawn or
    // destroyed since this one was last drawn (a Window element's, a popup's). Both leave what the main surface's
    // buffer holds, and what the compositor shows, other than what the damage and the buffer age say: measured on X11,
    // regions that changed stayed as they were -- and on XWayland an unchanged frame that is not shown leaves the last
    // one behind.
    const bool whole = others_drew;
    others_drew      = false;
    if (!vk && partial_on && !all && !whole && changed.empty() && !shooting)
    {
        // The screen already shows this frame: nothing to draw, nothing to swap.
        damage.not_shown();
        other_windows(now, fast);
        if (next)
        {
            const double p = pacer.period() > 0.0 ? pacer.period() : 1.0 / 60.0;
            hold_until     = now + p;
        }
        in_frame = false;
        return;
    }
    hold_until = 0.0;
    const int age = !partial_on || shooting || whole ? 0 : vk ? dil::gpu::retained_age() : display->buffer_age();
    const dil::ClipRect need = damage.for_age(age, all);
    // GL's rows count from the bottom.
    int gl_need[4] = { 0, 0, fb_w, fb_h };
    if (!all)
    {
        gl_need[0] = (int)floorf(need.x0);
        gl_need[1] = fb_h - (int)ceilf(need.y1);
        gl_need[2] = (int)ceilf(need.x1) - gl_need[0];
        gl_need[3] = (int)ceilf(need.y1) - (int)floorf(need.y0);
    }
    if (!vk)
    {
        if (!all)
            display->set_damage(gl_need);   // before anything is drawn
        const float cr = (float)(bg & 0xFF) / 255.0f, cg = (float)((bg >> 8) & 0xFF) / 255.0f,
                    cb = (float)((bg >> 16) & 0xFF) / 255.0f;
        if (all)
            dil::gpu::frame_begin(fb_w, fb_h, cr, cg, cb, 1.0f);
        else
            dil::gpu::gl_begin_partial(fb_w, fb_h, cr, cg, cb, 1.0f, gl_need[0], gl_need[1], gl_need[2], gl_need[3]);
    }
    dil::DrawShared& shared = dil::draw_shared();
    shared.partial       = !all;
    shared.damage        = need;
    shared.partial_clear = vk;   // GL cleared it above; Vulkan clears it in its pass
    dil::gpu::render(dil::draw_list(), fb_w, fb_h);
    shared.partial       = false;
    shared.partial_clear = true;

    if (!first_shown)
        LOGI("first frame drawn %.1f ms after the app started (%s, %s)", NowMs() - started_ms, display->name(),
             dil::gpu::owns_present() ? "Vulkan" : "EGL");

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
        bool ok = dil::gpu::frame_read_rgb(fb_h, 0, 0, fb_w, fb_h, rgb);
        if (ok)
        {
            // A 24-bit BMP, top row last as the format wants (the Windows host's, byte for byte).
            const int stride = (fb_w * 3 + 3) & ~3;
            std::vector<uint8_t> bmp((size_t)stride * (size_t)fb_h, 0);
            for (int y = 0; y < fb_h; ++y)
                for (int x = 0; x < fb_w; ++x)
                {
                    const uint8_t* s = &rgb[((size_t)y * (size_t)fb_w + (size_t)x) * 3];
                    uint8_t*       d = &bmp[(size_t)(fb_h - 1 - y) * (size_t)stride + (size_t)x * 3];
                    d[0] = s[2]; d[1] = s[1]; d[2] = s[0];
                }
            auto le32 = [](uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); };
            auto le16 = [](uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); };
            uint8_t hdr[54] = {};
            hdr[0] = 'B'; hdr[1] = 'M';
            le32(hdr + 2, (uint32_t)(54 + bmp.size()));
            le32(hdr + 10, 54);
            le32(hdr + 14, 40);
            le32(hdr + 18, (uint32_t)fb_w);
            le32(hdr + 22, (uint32_t)fb_h);
            le16(hdr + 26, 1);
            le16(hdr + 28, 24);
            le32(hdr + 34, (uint32_t)bmp.size());
            if (FILE* out = fopen(g_opt.shot.c_str(), "wb"))
            {
                fwrite(hdr, 1, sizeof hdr, out);
                fwrite(bmp.data(), 1, bmp.size(), out);
                fclose(out);
                LOGI("wrote %s (%d x %d px, %s)", g_opt.shot.c_str(), fb_w, fb_h, display->name());
            }
            else
                ok = false;
        }
        if (!ok)
            exit_code = 1;
        quit = true;
    }

    // The window is shown by the first frame it draws: dil_main has run by now, and said where
    // (start_on_screen) and whether (a tray app that starts hidden).
    if (!first_shown)
    {
        dil::platform::ScreenRect start;
        if (dil::platform::linuxsvc::start_screen(start))
            display->place(start.x + start.w / 4, start.y + start.h / 4);
        if (!g_opt.hidden && !dil::app_window::start_hidden())
        {
            display->show();
            g_shown = true;
        }
    }

    // Present. A lost context is made again from the next frame.
    if (dil::gpu::owns_present())
    {
        if (!dil::gpu::frame_end())
            next = true;
    }
    else if (!all)
    {
        int gl_changed[4] = { (int)floorf(changed.x0), fb_h - (int)ceilf(changed.y1),
                              (int)ceilf(changed.x1) - (int)floorf(changed.x0),
                              (int)ceilf(changed.y1) - (int)floorf(changed.y0) };
        if (!display->swap_damage(gl_changed))
            next = true;
    }
    else if (!display->swap())
        next = true;

    // The windows of Window elements, each in a frame of its own after the main one.
    other_windows(now, fast);

    if (!first_shown)
    {
        first_shown = true;
#if DIL_INBOUND
        if (dil::platform::is_link(g_opt.open_arg))
            g_opt.open_arg.clear();   // delivered as the launch link, not a file
#endif
        if (!g_opt.open_arg.empty())
        {
            std::string abs = g_opt.open_arg;
            char        full[4096];
            if (realpath(abs.c_str(), full))
                abs = full;
            dil::platform::deliver_open_file(abs);
            g_opt.open_arg.clear();
        }
        // The app's window for a tray icon (dil_app_window.h).
        dil::app_window::Hooks hk;
        hk.show = [] {
            if (!g_loop || !g_loop->display)
                return;
            g_loop->display->show();
            g_loop->display->raise(std::string());
            g_shown       = true;
            g_loop->dirty = true;
            wake_loop();
        };
        hk.hide = [] {
            if (g_loop && g_loop->display)
                g_loop->display->hide();
            g_shown = false;
        };
        hk.shown = [] { return g_shown; };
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

// Something is owed a frame: input, a size, work from another thread, or the time the last frame asked for.
bool AppLoop::frame_due() const
{
    for (const lx::NativeWin* nw : lx::native_windows())
        if (nw->win && nw->win->wants_frame)
            return true;
    return dirty || (next && !held()) || (win && win->wants_frame) || (at < dil::kNever && NowSeconds() >= at);
}

// How long poll() may sleep. A frame that is due but must wait for the compositor's frame callback sleeps
// until that arrives (it is an event on the display's fd); otherwise until the timer, or the key repeat's.
// A Window element's windows -- and popups' -- after the screen's frame: not in a fast frame,
// which changed nothing in them, and with the screen's draw list kept aside,
// since each one's frame begins the list again (see the Windows host).
void AppLoop::other_windows(double now, bool fast)
{
    if (fast)
        return;
    if (lx::native_windows().empty())
    {
        draw_windows(now);
        return;
    }
    static dil::DrawList kept;
    std::swap(kept, dil::draw_list());
    draw_windows(now);
    std::swap(kept, dil::draw_list());
}

// Every Window element's window, each in a frame of its own: its own input session, scale and region.
// Walked by index: a frame may open another.
void AppLoop::draw_windows(double now)
{
    const uint32_t bg = app_ui::Theme::window().u32();   // 0xAABBGGRR
    const float    cr = (float)(bg & 0xFF) / 255.0f, cg = (float)((bg >> 8) & 0xFF) / 255.0f,
                   cb = (float)((bg >> 16) & 0xFF) / 255.0f;
    for (size_t i = 0; i < lx::native_windows().size(); ++i)
    {
        lx::NativeWin* nw = lx::native_windows()[i];
        lx::prepare_native_window(*nw);
        if (nw->dead || !nw->child || !nw->win || nw->win->fb_w <= 0 || nw->win->fb_h <= 0 || !nw->child->can_draw())
            continue;
        nw->win->wants_frame = false;
        nw->win->resized     = false;
        if (!nw->child->make_current())
            continue;
        others_drew = true;
        const int fw = nw->win->fb_w, fh = nw->win->fb_h;
        const dil::Rect r{ 0.0f, 0.0f, (float)fw, (float)fh };
        dil::set_display(r);
        lx::feed_native_window(*nw, now);
        // A popup's window (Wayland's) is see-through round its content: cleared to nothing.
        const bool clear = nw->kind == lx::NativeWin::Kind::Popup && lx::popups_see_through();
        dil::gpu::gl_begin(fw, fh, clear ? 0.0f : cr, clear ? 0.0f : cg, clear ? 0.0f : cb, clear ? 0.0f : 1.0f);
        dil::Frame wf = dil::begin_region(r, lx::native_scale(*nw), nw->session);
        wf.ctx.px     = 1.0f;
        wf.app_screen = false;   // a window of its own: no toast drawn here too
        dil::route_input(wf.ctx, *nw->root);
        dil::overlay::layout(wf.ctx);
        dil::end(wf);
        // Not if the frame closed it: a menu item's onTriggered calling close() on its own popup
        // takes the window (pop_close() nulls `win`) before this line (the profile editor's Tools
        // menu, opened and closed a few times: SIGSEGV in show_cursor).
        if (!nw->dead && nw->win)
            display->show_cursor(*nw->win, dil::input::cursor_shape(nw->session));
        // Its frame changed the size it declares: applied before the next frame (as dil_app_win32.cpp's).
        if (lx::native_window_size_pending(*nw))
            next = true;
        const dil::FrameWants fw2 = dil::take_frame_wants();
        next = next || fw2.next;
        if (fw2.next)
            fast_next = false;   // what moves in it is drawn by full frames
        if (fw2.at < at)
            at = fw2.at;
        if (nw->dead || !nw->child)
            continue;
        if (!lx::native_window_changed(*nw, dil::draw_list()))
        {
            lx::native_window_presented(*nw);
            continue;
        }
        dil::gpu::render(dil::draw_list(), fw, fh);
        if (!nw->child->swap())
            next = true;
        lx::native_window_presented(*nw);
    }
    // A window's surface that went unbinds the context (eglDestroySurface): the main surface is bound again below, and
    // what its back buffer holds is no longer what its age says.
    {
        const size_t before = lx::native_windows().size();
        lx::reap_native_windows();
        if (lx::native_windows().size() != before)
            others_drew = true;
    }
    dil::set_display(dil::Rect{ 0.0f, 0.0f, (float)win->fb_w, (float)win->fb_h });
    display->make_current();
}

int AppLoop::sleep_ms(int repeat_ms) const
{
    int ms = -1;
    if (frame_due())
    {
        if (win && win->fb_w > 0 && win->fb_h > 0 && (win->wants_frame ? display->can_draw_for_input() : display->can_draw()))
            return 0;
        // Owed but not drawable: only the frame tasks' own timers wake it
        // (the compositor's frame callback is an event on the display's fd).
        if (task_at < dil::kNever)
        {
            const double d = (task_at - NowSeconds()) * 1000.0;
            ms = d <= 0.0 ? 0 : (d > 3600000.0 ? 3600000 : (int)ceil(d));
        }
    }
    else if (at < dil::kNever || (next && held()))
    {
        // Held after a skipped frame: until the period runs out, never past `at`.
        const double until = next && held() && hold_until < at ? hold_until : at;
        const double d     = (until - NowSeconds()) * 1000.0;
        ms = d <= 0.0 ? 0 : (d > 3600000.0 ? 3600000 : (int)ceil(d));
    }
    if (task_at < dil::kNever)
    {
        const double d  = (task_at - NowSeconds()) * 1000.0;
        const int    tm = d <= 0.0 ? 0 : (d > 3600000.0 ? 3600000 : (int)ceil(d));
        if (ms < 0 || tm < ms)
            ms = tm;
    }
    if (repeat_ms >= 0 && (ms < 0 || repeat_ms < ms))
        ms = repeat_ms;
    return ms;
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
    lx::Display& d = *loop.display;

    for (;;)
    {
        // prepare() flushes our requests and takes the read intent; false means it found events already
        // queued and handled them, so look at the result before sleeping.
        const bool need_poll = d.prepare();
        const int  timeout   = need_poll ? loop.sleep_ms(d.repeat_timeout_ms()) : 0;

        struct pollfd fds[3];
        int           nfds = 0;
        fds[nfds++] = { d.fd(), POLLIN, 0 };
        fds[nfds++] = { g_wake_fd, POLLIN, 0 };
        const int bus_slot = g_svc_running ? nfds : -1;
        if (g_svc_running)
            fds[nfds++] = { g_svc.fd(), POLLIN, 0 };
        int wait = timeout;
        if (g_svc_running)
        {
            const int bt = g_svc.next_timeout_ms();   // a D-Bus call's own timeout
            if (bt >= 0 && (wait < 0 || bt < wait))
                wait = bt;
        }
        const int  pr       = poll(fds, (nfds_t)nfds, wait);
        const bool readable = pr > 0 && (fds[0].revents & POLLIN);
        if (pr > 0 && (fds[1].revents & POLLIN))
        {
            uint64_t n;
            ssize_t  r = read(g_wake_fd, &n, sizeof n);
            (void)r;
        }
        if (g_svc_running && ((bus_slot >= 0 && pr > 0 && (fds[bus_slot].revents & (POLLIN | POLLHUP))) || pr == 0))
            g_svc.dispatch();
        d.dispatch(readable);
        d.repeat_tick();
        if (g_woken.exchange(false, std::memory_order_acq_rel))
            loop.dirty = true;
        if (loop.win->resized)
        {
            loop.win->resized = false;
            loop.dirty        = true;
            loop.save_geometry();
        }
        // The user's close (not a quit): the window's onClosing may refuse it, to ask about
        // unsaved work first. What it changed shows next frame.
        if (loop.win->close_requested && !loop.quit && !dil::app_window::close_allowed())
        {
            loop.win->close_requested = false;
            loop.dirty                = true;
        }
        // A tray icon is up and asked for it (dil_app_window.h): the user's close hides the window.
        if (loop.win->close_requested && !loop.quit && dil::app_window::close_hides())
        {
            loop.win->close_requested = false;
            dil::app_window::hide();
        }
        if (loop.win->close_requested || loop.quit)
            break;
        if (loop.frame_due() || NowSeconds() >= loop.task_at)
            loop.draw_frame();
        if (loop.quit)
            break;
    }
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

        // Writing to a vanished socket is an error to handle, not a signal that ends the process.
        signal(SIGPIPE, SIG_IGN);
        // Ctrl+C in a terminal and `kill` close the window the way its close button does: the settings
        // are saved and the compositor is told.
        {
            struct sigaction sa;
            memset(&sa, 0, sizeof sa);
            sa.sa_handler = [](int) {
                if (g_loop)
                    g_loop->quit = true;
                wake_loop();
            };
            sigaction(SIGINT, &sa, nullptr);
            sigaction(SIGTERM, &sa, nullptr);
        }

        // The identity, before anything asks for a directory.
        dil::platform::set_app_id(DIL_LINUX_APP_ID);
        // ...and the .desktop file it is known by (the manifest's desktop_id).
#ifdef DIL_LINUX_DESKTOP_ID
        dil::platform::linuxsvc::set_desktop_id(DIL_LINUX_DESKTOP_ID);
#endif

        Application self;
        self.started_ms_ = NowMs();
        loop.owner       = &self;
        loop.started_ms  = self.started_ms_;

        g_wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        dil::set_wake_hook(&wake_loop);

        if (g_opt.log_file)
            open_log_file();
        dil::set_log_hook(&log_hook);

#if DIL_FEATURE_WORK
        // A timer started the program for dil::work: no window, no single-instance check (the app
        // itself may well be open), the task, and out.
        if (!g_opt.task.empty())
        {
            dil::desktop::install_platform_hooks();
            const int rc = dil::work::linux_work::run_task_command(g_opt.task, g_opt.task_data, g_opt.task_tag,
                                                                   g_opt.task_once, g_opt.task_net);
            if (g_log_file)
                fflush(g_log_file);
            return rc;
        }
#endif
#if DIL_FEATURE_ALARMS
        // An alarm's timer: the instance running rings it (this launch goes); with none, this launch
        // is the app, its window hidden until the notification's tap asks for it.
        dil::alarm::linux_alarm::install();
        if (g_opt.alarm_id && dil::alarm::linux_alarm::launch(g_opt.alarm_id))
            return 0;
#endif
#if DIL_FEATURE_NOTIFICATIONS
        // A scheduled notification's timer: the same, and the launch goes when it is closed.
        if (g_opt.notify_due && dil::notify::linux_notify::launch_due(g_opt.notify_due))
            return 0;
        // The instance's name, owned from the start, so a launch finds this one -- asked only after
        // the launches above, which ask that name first.
        dil::notify::linux_notify::start();
#endif

        // The data directory and the settings store `persist property` keeps its values in.
        const std::string files = dil::platform::files_dir();
        dil::desktop::open_settings(files + "/dil.settings");

        // The assets: dil.assets, beside the executable (inside the AppImage, beside its AppRun target).
        {
            char    exe[4096] = {};
            ssize_t n         = readlink("/proc/self/exe", exe, sizeof exe - 1);
            std::string dir   = n > 0 ? std::string(exe, (size_t)n) : std::string();
            const size_t cut  = dir.find_last_of('/');
            dir               = cut == std::string::npos ? std::string(".") : dir.substr(0, cut);
            const std::string pak = dir + "/dil.assets";
            int fd = open(pak.c_str(), O_RDONLY | O_CLOEXEC);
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
        lx::set_key_filter(&key_filter);

#if DIL_INBOUND
        // LINKS: the schemes, so a "myapp:..." argument is told from a file -- before the bus, which hands a
        // link to the instance already running -- and a link here is what started the app.
        dil::platform::inbound_host_start();
        // Kept in open_arg until the first frame: the bus below may hand it to a running instance instead.
        if (dil::platform::is_link(g_opt.open_arg))
            dil::platform::deliver_link(g_opt.open_arg, true);
#endif
        // The session bus: the portals (settings, file dialogs, keep-awake, open-uri), the keyring and, for an
        // app that asks for it, one instance (a second launch hands its arguments over and goes).
        {
            std::string err;
            if (g_svc.start(DIL_LINUX_APP_ID, err))
            {
                g_svc_running = true;
                g_svc.set_theme_callback([](const dil::platform::linuxsvc::Theme& t) {
                    dil::desktop::set_dark(t.dark);
                    dil::desktop::set_accent(t.accent);
                    dil::desktop::set_accent_palette(t.accent_palette);
                    dil::desktop::set_font_scale(t.text_scale);
                    LOGI("system theme: %s, text %.2f, accent #%06x", t.dark ? "dark" : "light", (double)t.text_scale,
                         (unsigned)(t.accent & 0xFFFFFFu));
                    if (g_loop)
                        g_loop->dirty = true;
                    wake_loop();
                });
                g_svc.set_open_callback([](const std::vector<std::string>&, const std::string& token) {
                    if (g_loop && g_loop->display)
                        g_loop->display->raise(token);
                    if (g_loop)
                        g_loop->dirty = true;
                    wake_loop();
                });
                g_svc.install();
                const dil::platform::linuxsvc::Theme& t = g_svc.theme();
                dil::desktop::set_dark(t.dark);
                dil::desktop::set_accent(t.accent);
                dil::desktop::set_accent_palette(t.accent_palette);
                dil::desktop::set_font_scale(t.text_scale);
#if DIL_LINUX_SINGLE_INSTANCE
                std::vector<std::string> args;
                if (!g_opt.open_arg.empty())
                {
                    char full[4096];
                    args.push_back(realpath(g_opt.open_arg.c_str(), full) ? std::string(full) : g_opt.open_arg);
                }
                if (!g_svc.acquire_single_instance(args))
                    return 0;
#elif DIL_INBOUND
                // Not single-instance, but a link means the app that is already running: the first
                // instance owns the name, and a launch with a link hands it over and goes.
                {
                    const bool link = dil::platform::is_link(g_opt.open_arg);
                    if (!g_svc.acquire_single_instance(link ? std::vector<std::string>{ g_opt.open_arg }
                                                            : std::vector<std::string>{},
                                                       link))
                        return 0;
                }
#endif
            }
            else
                LOGI("no D-Bus session bus (%s): no portals; dark mode, file dialogs and keep-awake are the app's own", err.c_str());
        }

        dil::platform::linuxsvc::install_camera();

        // The window: the manifest's default size (dp, taken as logical px as the Windows host takes it at
        // 100 %), or the remembered size.
        lx::WindowSpec spec;
        spec.title  = DIL_LINUX_APP_NAME;
        spec.app_id = DIL_LINUX_APP_ID;
        spec.min_w  = DIL_LINUX_MIN_W;
        spec.min_h  = DIL_LINUX_MIN_H;
        const int rw = settings::get_int(kGeoW, 0), rh = settings::get_int(kGeoH, 0);
        spec.width     = rw >= DIL_LINUX_MIN_W && rh >= DIL_LINUX_MIN_H ? rw : DIL_LINUX_DEFAULT_W;
        spec.height    = rw >= DIL_LINUX_MIN_W && rh >= DIL_LINUX_MIN_H ? rh : DIL_LINUX_DEFAULT_H;
        spec.maximised = settings::get_bool(kGeoMax, false);
        spec.hidden    = true;   // until the first frame shows it (draw_frame)
        if (!g_opt.backend.empty())
            setenv("DIL_BACKEND", g_opt.backend.c_str(), 1);

        loop.display = lx::create_display(spec);
        if (!loop.display)
        {
            LOGE("no window could be opened: neither a Wayland nor an X11 display is usable "
                 "(WAYLAND_DISPLAY=%s DISPLAY=%s)",
                 getenv("WAYLAND_DISPLAY") ? getenv("WAYLAND_DISPLAY") : "",
                 getenv("DISPLAY") ? getenv("DISPLAY") : "");
            return 1;
        }
        loop.win = &loop.display->window();
        if (g_svc_running)
        {
            g_svc.set_parent_window(loop.display->portal_parent());
            dil::dbus::Value theme, size;
            g_svc.read_setting("org.gnome.desktop.interface", "cursor-theme", theme);
            g_svc.read_setting("org.gnome.desktop.interface", "cursor-size", size);
            loop.display->set_cursor_theme(theme.str(), (int)size.sint());
        }

        // Vulkan, when asked for (--renderer vulkan / DIL_RENDERER=vulkan) and it works; else GL through EGL.
        {
            const char* env     = getenv("DIL_RENDERER");
            const bool  want_vk = g_opt.vulkan || (env && !strcmp(env, "vulkan"));
            bool        vk_ok   = false;
            lx::Display::NativeHandles nh;
            if (want_vk && loop.display->native_handles(nh))
            {
                dil::gpu::NativeWindow w;
                w.kind    = nh.kind == 1 ? dil::gpu::NativeWindow::Kind::Wayland : dil::gpu::NativeWindow::Kind::Xlib;
                w.display = nh.display;
                w.surface = nh.surface;
                w.window  = nh.window;
                dil::gpu::set_native_window(w);
                dil::gpu::select(dil::gpu::Api::Vulkan);
                dil::gpu::set_before_present_hook([] {
                    if (g_loop && g_loop->display)
                        g_loop->display->begin_present();
                });
                vk_ok = dil::gpu::init();
                if (!vk_ok)
                {
                    LOGI("Vulkan could not be set up: staying on OpenGL");
                    dil::gpu::select(dil::gpu::Api::OpenGL);
                }
            }
            if (!vk_ok)
            {
                // OpenGL entry points come from EGL; the context is current for the first frame's init.
                dil::gpu::set_gl_loader(&lx::egl::get_proc);
                loop.display->make_current();
                dil::draw_shared().gl_keep_host_state = false;   // this context is ours alone
                if (!dil::gpu::init())
                {
                    LOGE("the graphics context could not be set up");
                    return 1;
                }
            }
        }

        dil::desktop::use_system_fonts(16.0f * dil::desktop::scale());
        dil::font::set_default_scale(dil::desktop::scale());   // ...and with the output from here on
        dil::load_bundled_fonts();

        // Window elements in windows of their own: on GL only for now -- with Vulkan presenting the main window
        // they are drawn over it, as on a phone (each extra window would need a swapchain of its own).
        if (!dil::gpu::owns_present())
            lx::install_window_elements(
                loop.display.get(), +[]() -> float { return g_loop && g_loop->win ? g_loop->win->scale : 1.0f; },
                +[]() {
                    if (g_loop)
                        g_loop->dirty = true;
                    wake_loop();
                });

        dil::desktop::set_lifecycle(dil::app::State::Active);

        // The system's language, followed unless the app chooses one.

        dil::i18n::host_start();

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
            dil::g_opt.vulkan = std::string(argv[++i]) == "vulkan";
        else if (a == "--backend" && i + 1 < argc)
            dil::g_opt.backend = argv[++i];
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
                dil::g_opt.clicks.push_back({ cx, cy });
        }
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
        else if (a == "--install-desktop")   dil::g_opt.desktop_entry = 1;
        else if (a == "--uninstall-desktop") dil::g_opt.desktop_entry = -1;
        else if (a == "--no-incremental-layout") dil::set_incremental_layout(false);
        else if (a == "--check-layout")          dil::set_layout_check(true);
        else if (a == "--dil-task" && i + 1 < argc)        dil::g_opt.task = argv[++i];
        else if (a == "--dil-task-data" && i + 1 < argc)   dil::g_opt.task_data = argv[++i];
        else if (a == "--dil-task-tag" && i + 1 < argc)    dil::g_opt.task_tag = argv[++i];
        else if (a == "--dil-task-once")                   dil::g_opt.task_once = true;
        else if (a == "--dil-task-net")                    dil::g_opt.task_net = true;
        else if (a == "--dil-notify-due" && i + 1 < argc)  dil::g_opt.notify_due = atoi(argv[++i]);
        else if (a == "--dil-alarm" && i + 1 < argc)       dil::g_opt.alarm_id = atoi(argv[++i]);
        else if (!a.empty() && a[0] != '-')
            dil::g_opt.open_arg = a;
    }
    // Exec=... %U (an app with LINKS) hands files over as file:// URIs.
    std::string& o = dil::g_opt.open_arg;
    if (o.compare(0, 7, "file://") == 0)
    {
        std::string p;
        p += dil::percent_decoded(o, 7);   // checked escapes (review 2026-11-08)
        // file://host/path: the host part goes.
        const size_t slash = p.find('/');
        o = slash == std::string::npos ? p : p.substr(slash);
    }
}

} // namespace

int main(int argc, char** argv)
{
    parse_command_line(argc, argv);
    if (dil::g_opt.desktop_entry)
        return dil::desktop_entry(dil::g_opt.desktop_entry > 0);
    return dil::AppHost::enter();
}
