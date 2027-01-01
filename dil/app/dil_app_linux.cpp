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
#include "dil/runtime/dil_host_loop.h"
#include "dil/support/dil_egl_damage.h"
#include <malloc.h>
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
#include "dil/support/linux/dil_a11y_atspi.h"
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
// The main window's title as it was last set: what a screen reader calls the window (dil_a11y_atspi.h).
std::string                       g_window_title = DIL_LINUX_APP_NAME;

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

// When a frame is due -- dirty, next, at, the hold after a frame that was not shown, fast_next -- is
// FrameSchedule's, as every host's (dil_host_loop.h); what is Linux's own is below.
struct AppLoop : dil::host::FrameSchedule
{
    Application*                 owner   = nullptr;
    std::unique_ptr<lx::Display> display;
    lx::Window*                  win     = nullptr;

    bool   others_drew = false;   // a window of a Window element or a popup was drawn since the main one's last frame
    double last  = 0.0;
    bool   in_frame = false;
    // While a frame is owed and cannot be drawn -- a hidden or minimised
    // Wayland window gets no frame callbacks, a window may have no size yet --
    // the frame tasks still run (dil::after timers, dil::net completions, a
    // Player's end of track, a server's sockets): this is when the soonest of
    // their timers is due. kNever otherwise.
    double task_at = dil::kNever;

    // What changed since the frame shown last (P14), the frames' dt, and how long a present or a
    // bind that failed waits before the next try.
    dil::DamageTracker      damage;
    dil::FramePacer         pacer;
    dil::host::PresentRetry present_retry, bind_retry;
    dil::host::PaceTrace    pace_trace;
    bool                    partial_on = true;   // the `partial` switch
    double period() const { return pacer.period() > 0.0 ? pacer.period() : 1.0 / 60.0; }

    // Frames that cannot keep up with every refresh are shown every second one, or third, evenly
    // (dil_pacing.h, FrameDivisor), as the Android and Windows hosts show theirs: only where the
    // window system says what a refresh is (Display::refresh_period()) -- a period learned from the
    // frames would follow the divisor it was to judge. `refresh` is that period; `in_run`: this
    // frame follows the one before it closely (an animation, a drag).
    dil::FrameDivisor divisor;
    double            refresh    = 0.0;
    double            prev_start = 0.0;
    bool              in_run     = false;
    // When the frame after a divided one was to start: frames `divisor` refreshes apart from
    // start to start, counted from the frame that began the run and not from each frame's own
    // start -- which the loop's wake-up moves about, and frames at uneven starts go up at uneven
    // vsyncs. 0: no such frame.
    double            pace_next  = 0.0;
    // What of this frame was waiting for the display and not work: a swapchain image to be had,
    // a buffer to come back. Not part of what the frame cost (note_frame_cost()).
    double            waited     = 0.0;
    bool              divisor_on = true;   // the `divisor` switch
    int               frame_every() const { return divisor_on && refresh > 0.0 ? divisor.divisor() : 1; }

    double started_ms  = 0.0;
    bool   first_shown = false;
    int    frames_shot = 0;

    bool   keep_awake = false;
    bool   quit       = false;
    // SIGTERM and SIGINT (a `kill`, a logout, Ctrl+C in a terminal): how many came, counted by the
    // handler and taken by the loop, whether the Windows were asked to close for one already, and
    // until when they are waited for.
    volatile sig_atomic_t term       = 0;
    bool                  term_asked = false;
    double                term_until = 0.0;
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
    bool drawable() const;
    void context_lost();
    void retry_at(double wait);
    void retry_whole(double wait);
    void save_geometry();
};

namespace {

AppLoop* g_loop = nullptr;

// The frame log and the debug switches, every host's (dil_host_loop.h): here from the environment, read
// once as the loop starts -- DIL_FRAMES=1, DIL_FORCE=1|2|3, DIL_PACE=1, DIL_PARTIAL=0, DIL_FAST=0,
// DIL_CACHE=0, DIL_DYNCACHE=0, DIL_LAYOUT=0, DIL_FLICK=1, DIL_THEME=dark|light, DIL_MEM=1. The names
// this host had before still work: DIL_NO_PARTIAL, DIL_NO_FAST.
dil::host::FrameLog g_frame_log;
dil::PhaseSteps     g_steps;   // the builds' steps (dil::phase_mark), while the log is on
dil::host::Switches g_switches;

void switch_from_env(const char* name, char* out)
{
    char   var[64] = "DIL_";
    size_t n       = 4;
    for (const char* p = name; *p && n + 1 < sizeof var; ++p)
        var[n++] = (char)(*p >= 'a' && *p <= 'z' ? *p - 'a' + 'A' : *p);
    var[n] = 0;
    const char* v = getenv(var);
    // The older names: one that turned something off reads as "0" here.
    if (!v)
    {
        const char* old = strcmp(name, "partial") == 0 ? getenv("DIL_NO_PARTIAL")
                          : strcmp(name, "fast") == 0  ? getenv("DIL_NO_FAST")
                                                       : nullptr;
        if (old && !(strcmp(name, "partial") == 0 && (!*old || *old == '0')))   // DIL_NO_PARTIAL=0 was "on"
            v = "0";
    }
    if (v && !v[0] && strcmp(name, "frames") == 0)
        v = "1";
    if (v)
        snprintf(out, dil::host::Switches::kValue, "%s", v);
}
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
    // (dil_host_loop.h: a task asking for "the next frame" is looked at again a period later.)
    task_at  = dil::host::tasks_due_at(dil::host::run_tasks_only(now), now, period());
    in_frame = false;
}

// Whether the main window can take a frame now. Input waiting is drawn even while a spinner's frame
// waits for the compositor (can_draw_for_input). Not while the app has its window off the screen (a tray
// app that starts hidden, or X11's hide(): Display::shows()): nobody sees the frame, and nothing there
// holds one back -- a hidden Wayland window is given no buffer and so no frame callback, and an
// animation in it was built and drawn thousands of times a second. --hidden and --shot are tests that
// draw without a window on purpose.
bool AppLoop::drawable() const
{
    if (!win || win->fb_w <= 0 || win->fb_h <= 0)
        return false;
    if (first_shown && !display->shows() && !g_opt.hidden && g_opt.shot.empty())
        return false;
    return win->wants_frame ? display->can_draw_for_input() : display->can_draw();
}

// A present or a bind failed: tried again after `wait` seconds, by a whole frame.
void AppLoop::retry_at(double wait)
{
    const double t = NowSeconds() + wait;
    if (t < at)
        at = t;
}

// The main window's frame failed -- no context, no device, no present: tried again `wait` from now,
// by a whole build, and by nothing sooner. What the last frame asked of the next is dropped: left
// set, `next` had the loop come straight back for as long as the failure lasted (an animation
// running as the device went), and a fast frame would draw the old list's textures, which a
// device made again no longer has. The frame built then asks again.
void AppLoop::retry_whole(double wait)
{
    next      = false;
    fast_next = false;
    // The time is set, not the sooner of it and what stood: a time already past (the first try's,
    // which is at once) left standing when the failure came before the build -- which is what
    // takes a new one -- had the loop come back at once for as long as the device could not be
    // made (review of rdil's port, 2026-12-24).
    at = NowSeconds() + wait;
}

// The GL context is gone (EGL_CONTEXT_LOST), and every texture with it: a new one, the renderer
// started again in it, and everything drawn whole. Before, the host only asked for the next frame, and
// drew into the lost context back to back for good.
void AppLoop::context_lost()
{
    LOGE("the graphics context was lost; starting a new one");
    dil::graphics_lost();
    if (!display->renew_context())
        LOGE("no new graphics context could be made");
    else if (!dil::gpu::init())
        LOGE("the renderer could not start again");
    damage.reset();
    for (lx::NativeWin* nw : lx::native_windows())
        nw->stale = true;
}

void AppLoop::draw_frame()
{
    if (in_frame || !win)
        return;
    // The main window cannot take a frame (hidden, minimised, on another workspace, behind another
    // window: no frame callback comes) -- but a Window element's window or a popup may well be in plain
    // view, and they are drawn after the main one's frame, by the same build of the screen (their
    // bindings are the screen's). So with one up the screen is still built, the main window's frame is
    // neither drawn nor shown and stays owed, and theirs are. Before, nothing was done at all here: a
    // Window covering the main one stopped drawing and took no input (seen in rdil's host on GNOME,
    // which stops a covered window's frame callbacks and then suspends it).
    const bool unseen = !drawable();
    if (unseen && (win->fb_w <= 0 || win->fb_h <= 0 || lx::native_windows().empty() || dil::gpu::owns_present()))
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
        // Tried again by a whole frame, at once the first time and then after a wait (PresentRetry):
        // asking for the next frame here had the loop come straight back for as long as it failed.
        in_frame = false;
        retry_whole(bind_retry.failed());
        return;
    }
    // Vulkan's device, lost with the frame before (frame_end(), or frame_begin() below): made again
    // here, before the screen is built. frame_begin() makes it again too -- but by then the list is
    // built, against a device that was not there: no glyph page and no picture could be uploaded
    // for it (create_texture() answers 0), and the frame went up with its text and pictures
    // missing, to stay until something else changed (review 2026-12-24; the Windows host
    // compares the graphics generation around its begin for the same reason).
    if (dil::gpu::owns_present() && !dil::gpu::ready() && !dil::gpu::init())
    {
        in_frame = false;
        retry_whole(bind_retry.failed());
        return;
    }
    bind_retry.shown();

    const int    fb_w = win->fb_w, fb_h = win->fb_h;
    const double now  = NowSeconds();
    // The wall clock snapped to the display's period, learned from the frames
    // themselves (dil_pacing.h, P13): a loop's own wobble is not an animation's.
    // The output's own period where the window system says it, and with it the divisor.
    if (const double told = display->refresh_period(); told > 0.0)
    {
        pacer.set_period(told);
        dil::host::divisor_period(divisor, refresh, told);
    }
    else
        refresh = 0.0;
    const float  dt   = pacer.step(now);
    last              = now;
    in_run            = prev_start > 0.0 && dil::host::frame_in_run(now - prev_start, refresh, frame_every());
    waited            = 0.0;
    prev_start        = now;
    g_frame_log.paced(frame_every(), (double)dt * 1000.0);

    owner->dt_  = dt;
    owner->now_ = now;
    ++owner->frames_;

    dil::set_frame_time(dt, now);
    // Only fast animations asked for this frame -- a spinner turning -- and
    // nothing woke the window or came due: last frame's draw list, with what
    // they move rewritten, instead of building the screen ("Fast frames" in
    // dil.h). Not with a scripted check running.
    const bool due     = timed(now);
    const bool blocked = unseen || owner->per_frame_ || !g_opt.clicks.empty() || !g_opt.hovers.empty() ||
                         !g_opt.shot.empty() || g_frame_log.force > 0;
    bool       fast    = false;
    if (may_fast(woken, due, fb_w, fb_h, blocked))
    {
        const double fast0 = NowMs();
        fast               = dil::fast_frame(dt);
        g_frame_log.fast_frame(NowMs() - fast0, fast);
    }
    float  bar      = 0.0f;
    double build_ms = 0.0;
    if (!fast)
    {
        // The `force` switch at 3: every layout and recording thrown away first (dil_host_loop.h).
        if (g_frame_log.force >= 3)
        {
            dil::relayout_all();
            dil::repaint_all();
        }
        // The build's steps, only while the frame log is on (off, a mark reads no clock).
        dil::phase_steps_use(g_frame_log.on ? &g_steps : nullptr);
        dil::phase_begin();
        dil::run_frame_tasks();

        if (owner->per_frame_)
            owner->per_frame_(*owner, owner->per_frame_ctx_);

        // The style's dp (Theme.desktopScale) from the first frame on, not from the second, as the Windows
        // host has it: a Window shown by the first frame's onCompleted -- every window of a program of Window
        // elements that it opens at its start -- was made at the default factor's size (0.8) and kept it,
        // while one opened later came at the style's (a file manager's first window 880 px wide and its
        // second 1045, both asked 1100 dp; a session's windows all came back the smaller size).
        static bool factor_known = false;
        if (!factor_known)
        {
            factor_known = true;
            dil::desktop::set_desktop_factor((float)app_ui::Theme::desktopScale());
        }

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
    // P14: partial redraw unless DIL_PARTIAL=0 (or the older DIL_NO_PARTIAL=1). GL draws only what changed
    // into a buffer whose age EGL reports; Vulkan into its retained target (dil::gpu::set_retained).
    const bool vk       = dil::gpu::owns_present();
    const bool shooting = !g_opt.shot.empty();
    // Vulkan presents to the window itself, whatever Display::swap() would have held back: a window
    // that is to stay off the screen (--hidden, a tray app that starts hidden) is given no frame at all,
    // or its first present put it up. (A --shot reads the frame back, so it is drawn.)
    const bool hide_now  = first_shown ? !display->shows() : (g_opt.hidden || dil::app_window::start_hidden());
    const bool vk_unseen = vk && hide_now && !shooting;
    if (vk)
        dil::gpu::set_retained(partial_on);
    // Either backend's frame is begun after the build, once the damage is known (below). Vulkan's used
    // to be begun here: with its frame already recording, every texture the build uploaded -- a picture,
    // the glyph atlas's rows -- went the synchronous way (two waits for the queue each), and a frame
    // nothing changed in was acquired, copied and presented all the same.

    if (fast)
    {
        // What the fast animations asked of the next frame; `at` stays the
        // last full frame's.
        take_fast(dil::take_frame_wants());
    }
    else
    {
        dil::Frame f = dil::begin_fullscreen(dil::desktop::scale(), dil::desktop::safe_area());
        dil::phase_mark(dil::kPhaseHostBefore);
        const double built0 = NowMs();
        screen().build(f.ctx);
        build_ms = NowMs() - built0;
        dil::end(f);
        dil::phase_mark(dil::kPhaseEnd);
        using FL = dil::host::FrameLog;
        g_frame_log.built(build_ms, woken ? FL::Msg : due ? FL::Due : FL::Asked);
        // The shape this frame's hover pass found (MouseArea.cursorShape).
        display->show_cursor(*win, dil::input::cursor_shape());
        // The screen reader's tree (ACCESSIBILITY, AT-SPI): nothing until something reads it. X11 says where
        // the window is and counts in pixels; Wayland keeps the place to itself and counts in logical pixels.
        if (lx::atspi::fd() >= 0)
        {
            lx::atspi::WindowInfo wi;
            wi.title      = g_window_title;
            wi.active     = win->active;
            wi.width      = (float)fb_w;
            wi.height     = (float)fb_h;
            wi.has_origin = win->has_pos;
            wi.x          = win->x;
            wi.y          = win->y;
            wi.scale      = win->has_pos ? 1.0f : win->scale;
            lx::atspi::update(screen().root(), wi);
        }

        take(dil::take_frame_wants(), fb_w, fb_h);
        dil::phase_steps_use(nullptr);
        // ...and the presses it asked for, as clicks on the next frame.
        for (const dil::Vec2& tp : lx::atspi::take_taps())
        {
            win->in.changes.push_back({ true, tp.x, tp.y });
            win->in.changes.push_back({ false, tp.x, tp.y });
            next = true;
        }
        // The `force` switch: every frame built; at 2, and drawn whole (below).
        if (g_frame_log.force)
        {
            next      = true;
            fast_next = false;
        }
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
                seen_title     = mw.title;
                g_window_title = mw.title.empty() ? std::string(DIL_LINUX_APP_NAME) : mw.title;
                display->set_title(g_window_title);
            }
        }
    }

    if (!fast && bar > 0.0f)
        display->draw_titlebar(dil::draw_list(), bg);

    if (unseen)
    {
        // The other windows' frames, from this build. The main window's is still owed: `dirty` keeps
        // it (and keeps it a whole build), and it is drawn when the window can be again. Nothing here
        // waits on the display, so what asked for the next frame -- a task, an animation in a window
        // that is up -- gets it a period later, and a time asked for at that time.
        other_windows(now, false);
        task_at = at;
        if (next && now + period() < task_at)
            task_at = now + period();
        if (task_at < now + 0.004)
            task_at = now + 0.004;
        dirty    = true;
        in_frame = false;
        g_frame_log.tick(NowMs(), &g_steps);
        pace_trace.frame("dilapp", now, dt, false, "unseen", 0.0, next, false);
        return;
    }

    // P14: what changed since the frame shown last, and what the buffer about to be drawn lacks (the
    // sequence is every host's: dil_host_loop.h, FrameDamage).
    if (win->uncovered)
    {
        // What is on the screen is not the frame shown last.
        win->uncovered = false;
        damage.reset();
    }
    dil::host::FrameDamage dmg;
    const double           dmg0 = NowMs();
    dmg.begin(damage, fast, dil::draw_list(), fb_w, fb_h, bg);
    g_frame_log.damage(NowMs() - dmg0);
    // This frame is drawn whole, and shown, however little changed, when another window's surface was drawn or
    // destroyed since this one was last drawn (a Window element's, a popup's). Both leave what the main surface's
    // buffer holds, and what the compositor shows, other than what the damage and the buffer age say: measured on X11,
    // regions that changed stayed as they were -- and on XWayland an unchanged frame that is not shown leaves the last
    // one behind. (And with the `force` switch at 2 or more.)
    const bool whole = others_drew || g_frame_log.force >= 2;
    others_drew      = false;
    const bool losing = g_opt.lose_at && owner->frames_ == g_opt.lose_at;
    if (partial_on && dmg.unchanged() && !whole && !shooting && !vk_unseen && !losing)
    {
        // The screen already shows this frame: nothing to draw, nothing to swap.
        dmg.skipped(damage);
        // What waits for the moment no frame is open (a grab put off: dil_grab.cpp) is run from
        // gpu::frame_begin(), which a frame that is not drawn never reaches -- so here, where none
        // is open either. (Vulkan's; GL has nothing put off.)
        if (vk)
            dil::run_gpu_frame_begin_hook();
        dil::note_frame_shown();   // the window shows this frame already (dil.h, "Frames on screen")
        g_frame_log.skipped();
        other_windows(now, fast);
        release();
        // (As long as a shown frame would have stayed up.)
        if (next)
            hold(now + period() * frame_every());
        in_frame = false;
        g_frame_log.tick(NowMs(), &g_steps);
        pace_trace.frame("dilapp", now, dt, false, "skipped", 0.0, next, held(now));
        return;
    }
    release();
    const double gpu0 = NowMs();
    if (vk_unseen)
    {
        // Built and not drawn: no buffer holds this frame, so the first one shown is whole.
        damage.reset();
    }
    else
    {
        const float clear[4] = { (float)(bg & 0xFF) / 255.0f, (float)((bg >> 8) & 0xFF) / 255.0f,
                                 (float)((bg >> 16) & 0xFF) / 255.0f, 1.0f };
        // Vulkan: the swapchain image, acquired; what the build uploaded is recorded at the head of
        // the frame. False skips the frame (a swapchain being remade, a lost device being rebuilt)
        // and asks again shortly: the list was built for nothing, so no buffer holds it -- the next
        // frame is a whole one, and built again (a fast frame would draw this list's textures, which
        // a device made again no longer has).
        // (Where a frame waits for the display when it is ahead of it -- an image to acquire, the
        // frame in flight -- as GL's does asking for its buffer's age: `waited`, not work.)
        const double wait0 = NowSeconds();
        const bool   begun = !vk || dil::gpu::frame_begin(fb_w, fb_h, clear[0], clear[1], clear[2], 1.0f);
        if (!begun)
        {
            damage.reset();
            in_frame  = false;
            next      = false;   // not back to back: by the time below, which makes it a full build
            fast_next = false;
            retry_at(0.03);
            g_frame_log.tick(NowMs(), &g_steps);
            return;
        }
        // (After the frame is begun: a swapchain made again there has no retained target yet.)
        const int age = !partial_on || shooting || whole ? 0 : vk ? dil::gpu::retained_age() : display->buffer_age();
        waited = NowSeconds() - wait0;
        dmg.age(damage, age);
        if (!vk)
        {
            if (dmg.all)
                dil::gpu::frame_begin(fb_w, fb_h, clear[0], clear[1], clear[2], 1.0f);
            else
            {
                // GL's rows count from the bottom (dil_egl_damage.h).
                int gl_need[4];
                dil::egl_damage::rect(dmg.need, fb_h, gl_need);
                display->set_damage(gl_need);   // before anything is drawn
                dil::gpu::gl_begin_partial(fb_w, fb_h, clear[0], clear[1], clear[2], 1.0f, gl_need[0], gl_need[1],
                                           gl_need[2], gl_need[3]);
            }
        }
        // GL cleared the damage above; Vulkan clears it in its pass.
        dmg.draw_begin(vk ? clear : nullptr);
        dil::gpu::render(dil::draw_list(), fb_w, fb_h);
        dmg.draw_end();
    }
    const double gpu_ms = NowMs() - gpu0;

    if (!first_shown)
        LOGI("first frame drawn %.1f ms after the app started (%s, %s)", NowMs() - started_ms, display->name(),
             dil::gpu::owns_present() ? "Vulkan" : "EGL");

    // --lose-device: Vulkan's backend fails its next present; GL's context is taken as lost by this
    // frame's swap (below).
    if (losing)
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
        bool ok = !vk_unseen && dil::gpu::frame_read_rgb(fb_h, 0, 0, fb_w, fb_h, rgb);
        if (ok)
        {
            // A 24-bit BMP, the same bytes on every host (dil_host_loop.h).
            if (FILE* out = fopen(g_opt.shot.c_str(), "wb"))
            {
                ok = dil::host::write_bmp(out, rgb.data(), fb_w, fb_h);
                fclose(out);
                if (ok)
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
        else
            display->stay_hidden();
    }

    // Present.
    const double swap0 = NowMs();
    bool         shown = true;
    if (vk_unseen)
        ;
    else if (vk)
        shown = dil::gpu::frame_end();
    else if (!dmg.all)
    {
        int gl_changed[4];
        dil::egl_damage::rect(dmg.changed, fb_h, gl_changed);
        shown = display->swap_damage(gl_changed);
    }
    else
        shown = display->swap();
    if (!vk && losing)
        shown = false;
    const double present_ms = NowMs() - swap0;
    if (!shown)
    {
        // Vulkan makes its device again from the next frame by itself; GL's context is made again
        // here. Either way no buffer holds this frame: the next is whole, at once the first time and
        // then after a wait -- never back to back, which spent a core for as long as it went on.
        if (!vk)
            context_lost();
        damage.reset();
        retry_whole(present_retry.failed());
    }
    else
    {
        present_retry.shown();
        // On screen, for whoever waits to hear so (dil.h, "Frames on screen"): said as it is
        // presented, as the Android and Windows hosts say it -- not taken as shown by the start of
        // the next frame, which a present that failed was too.
        // (Not a window kept off the screen: its swap put nothing up, GL's as Vulkan's.)
        if (!hide_now || shooting)
            dil::note_frame_shown();
        g_frame_log.shown(build_ms, gpu_ms, present_ms, !dmg.all, dmg.share(fb_w, fb_h));
        // What the frame cost this thread -- all of it but the present and the waits for the
        // display before it (`waited`), which are the display's pace and not the frame's work: with
        // them counted, a cheap animation that only ever waited for its swapchain image read as a
        // refresh of cost, and was shown at half rate -- and the divisor judged by it.
        if (divisor_on && refresh > 0.0 && !vk_unseen)
        {
            dil::host::note_frame_cost(divisor, in_run, refresh, swap0 / 1000.0 - now - waited, -1.0, "dilapp");
            const int k = frame_every();
            if (next && k > 1)
            {
                // The next frame `k` refreshes after this one was to start (pace_next, when this
                // is the frame it named; this frame's own start otherwise).
                const double base = in_run && pace_next > 0.0 && fabs(now - pace_next) < 0.5 * refresh ? pace_next : now;
                pace_next         = base + (double)k * refresh;
                hold(pace_next);
            }
            else
                pace_next = 0.0;
        }
        else
            pace_next = 0.0;
    }
    // Nothing went to the screen to wait on (a window not shown takes no buffer, and so no frame
    // callback): the next frame is held a refresh period, as after a frame that changed nothing.
    if (next && (vk_unseen || !display->shows()))
        hold(now + period());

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
    if (g_switches.mem_changed)
    {
        // DIL_MEM=1: what the app holds, once its first frame is up.
        g_switches.mem_changed = false;
        dil::host::log_memory(screen().root(), (long long)(unsigned)mallinfo().uordblks);
    }
    g_frame_log.tick(NowMs(), &g_steps);
    pace_trace.frame("dilapp", now, dt, false, !shown ? "failed" : fast ? "fast" : "shown", present_ms, next, held(now));
}

// Something is owed a frame: input, a size, work from another thread, or the time the last frame asked for.
bool AppLoop::frame_due() const
{
    for (const lx::NativeWin* nw : lx::native_windows())
        if (nw->win && nw->win->wants_frame)
            return true;
    return due(NowSeconds()) || (win && win->wants_frame);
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
    bool           bound = false;   // a window's surface other than the main one's was bound
    for (size_t i = 0; i < lx::native_windows().size(); ++i)
    {
        lx::NativeWin* nw = lx::native_windows()[i];
        lx::prepare_native_window(*nw);
        if (nw->dead || !nw->child || !nw->win || nw->win->fb_w <= 0 || nw->win->fb_h <= 0 || !nw->child->can_draw())
            continue;
        nw->win->wants_frame = false;
        nw->win->resized     = false;
        // Built first, with whatever surface is bound (a build needs the context, for a glyph or a picture
        // it uploads, and no surface): its own is bound only once the frame is known to have changed. Bound
        // before, every Window on screen had the main window drawn whole and shown each frame (others_drew),
        // changed or not -- no partial redraw and no unchanged frame skipped for as long as one was up.
        const int fw = nw->win->fb_w, fh = nw->win->fb_h;
        const dil::Rect r{ 0.0f, 0.0f, (float)fw, (float)fh };
        dil::set_display(r);
        lx::feed_native_window(*nw, now);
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
        if (!nw->child->make_current())
        {
            nw->stale = true;   // still owed
            retry_at(0.1);
            continue;
        }
        others_drew = bound = true;
        // A popup's window (Wayland's) is see-through round its content: cleared to nothing.
        const bool clear = nw->kind == lx::NativeWin::Kind::Popup && lx::popups_see_through();
        dil::gpu::gl_begin(fw, fh, clear ? 0.0f : cr, clear ? 0.0f : cg, clear ? 0.0f : cb, clear ? 0.0f : 1.0f);
        dil::gpu::render(dil::draw_list(), fw, fh);
        if (!nw->child->swap())
        {
            // The context is lost: made again, and every window is owed its frame.
            context_lost();
            dirty = true;
            break;
        }
        lx::native_window_presented(*nw);
    }
    // A window's surface that went unbinds the context (eglDestroySurface), and what the main surface's back buffer
    // holds is no longer what its age says.
    {
        const size_t before = lx::native_windows().size();
        lx::reap_native_windows();
        if (lx::native_windows().size() != before)
            others_drew = bound = true;
    }
    dil::set_display(dil::Rect{ 0.0f, 0.0f, (float)win->fb_w, (float)win->fb_h });
    // No window's surface is left bound (Display::release_current() says why); the main window's frame
    // binds its own.
    if (bound)
        display->release_current();
}

int AppLoop::sleep_ms(int repeat_ms) const
{
    const double now = NowSeconds();
    int          ms  = -1;
    if (frame_due())
    {
        if (drawable())
            return 0;
        // Owed but not drawable: only the frame tasks' own timers wake it, below
        // (the compositor's frame callback is an event on the display's fd).
    }
    else
        ms = FrameSchedule::sleep_ms(now);   // until `at`, or the hold after a skipped frame (dil_host_loop.h)
    if (task_at < dil::kNever)
    {
        const int tm = ms_until(task_at, now);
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
    // The debug switches (dil_host_loop.h), once: the environment does not change.
    g_switches.flick = +[](const char* line) { dil::log_info("dilflick", "%s", line); };
    g_switches.read(&switch_from_env);
    g_frame_log.on     = g_switches.frames;
    g_frame_log.force  = g_switches.force;
    loop.pace_trace.on = g_switches.pace;
    loop.partial_on    = g_switches.partial;
    loop.divisor_on    = g_switches.divisor;
    dil::host_notes_frames_shown();   // draw_frame() says so as it presents (dil.h, "Frames on screen")
    if (g_switches.theme_changed)
    {
        g_switches.theme_changed = false;
        app_ui::Theme::set_dark(g_switches.theme[0] == 'd');
    }
    lx::Display& d = *loop.display;

    for (;;)
    {
        // prepare() flushes our requests and takes the read intent; false means it found events already
        // queued and handled them, so look at the result before sleeping.
        const bool need_poll = d.prepare();
        const int  timeout   = need_poll ? loop.sleep_ms(d.repeat_timeout_ms()) : 0;

        struct pollfd fds[4];
        int           nfds = 0;
        fds[nfds++] = { d.fd(), POLLIN, 0 };
        fds[nfds++] = { g_wake_fd, POLLIN, 0 };
        const int bus_slot = g_svc_running ? nfds : -1;
        if (g_svc_running)
            fds[nfds++] = { g_svc.fd(), POLLIN, 0 };
        // The accessibility bus: a screen reader's questions (-1 without ACCESSIBILITY, or with no such bus).
        const int ax_fd   = lx::atspi::fd();
        const int ax_slot = ax_fd >= 0 ? nfds : -1;
        if (ax_fd >= 0)
            fds[nfds++] = { ax_fd, POLLIN, 0 };
        int wait = timeout;
        {
            const int at = lx::atspi::next_timeout_ms();
            if (at >= 0 && (wait < 0 || at < wait))
                wait = at;
        }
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
        // A client asked the tree something for the first time, or asked the app to do something: a frame.
        if (ax_slot >= 0 && ((pr > 0 && (fds[ax_slot].revents & (POLLIN | POLLHUP))) || pr == 0) && lx::atspi::dispatch())
            loop.dirty = true;
        d.dispatch(readable);
        d.repeat_tick();
        if (g_woken.exchange(false, std::memory_order_acq_rel))
            loop.dirty = true;
        // Something those events ran wants a frame, or one by a time (a D-Bus reply's handler, a tray
        // menu's, a handler starting a Timer): asked for outside a frame, nothing drew it until
        // something else woke the loop (dil_host_loop.h; the Windows and Android hosts ask here too).
        loop.asked_between_frames(NowSeconds());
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
        // Asked to end by a signal. An app of Window elements has its windows asked first, as their
        // close buttons ask -- it ends by itself once the last is down, having done what it does at
        // its end (a file manager writes which windows were open: a logout with it open left none
        // "closed last") -- as the Mac's Quit goes (dil_app_macos.mm). One still up a second later
        // refused (a question of its own is open: work not saved, a job running) and the app stays;
        // a second signal ends it whatever is open. With no Window up: at once, as before.
        if (loop.term)
        {
            loop.term = 0;
            if (loop.term_asked || dil::windows::count() == 0)
            {
                dil::windows::before_quit();
                loop.quit = true;
            }
            else
            {
                loop.term_asked = true;
                loop.term_until = NowSeconds() + 1.0;
                dil::windows::close_all();
                loop.dirty = true;
            }
        }
        if (loop.term_until > 0.0 && !loop.quit)
        {
            if (dil::windows::count() == 0)
            {
                dil::windows::before_quit();
                loop.quit = true;
            }
            else if (NowSeconds() >= loop.term_until)
                loop.term_until = 0.0;
            else
                loop.dirty = true;   // (frames until then: the closes are done in them)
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
        // are saved and the compositor is told. (The loop does it: run_(), where `term` is taken.)
        {
            struct sigaction sa;
            memset(&sa, 0, sizeof sa);
            sa.sa_handler = [](int) {
                if (g_loop)
                    g_loop->term = g_loop->term + 1;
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
                    dil::desktop::set_reduce_motion(t.reduce_motion);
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
                dil::desktop::set_reduce_motion(t.reduce_motion);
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

        // The accessibility bus (ACCESSIBILITY): the app's tree for a screen reader. Nothing without the word.
        lx::atspi::start(DIL_LINUX_APP_NAME);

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
